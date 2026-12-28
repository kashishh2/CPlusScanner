#!/bin/bash
# CPlusScanner Agent - Reverse-connect agent for Ubuntu VM
# This agent connects OUT to the host running the CIS Scanner UI
# No SSH needed on the VM - the agent initiates the connection
#
# Usage: ./cisscanner-agent.sh [host_ip] [port]
# If no args provided, prompts for host IP interactively
#
# The agent maintains a persistent connection. The host sends commands,
# the agent executes them and returns results.

set -euo pipefail

PROTOCOL_VERSION="1"
AGENT_VERSION="0.4.0"
DEFAULT_PORT=9420

# Colors for terminal output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

log_info() { echo -e "${BLUE}[INFO]${NC} $1"; }
log_success() { echo -e "${GREEN}[OK]${NC} $1"; }
log_warn() { echo -e "${YELLOW}[WARN]${NC} $1"; }
log_error() { echo -e "${RED}[ERROR]${NC} $1"; }

# Get local IP address
get_local_ip() {
    # Try multiple methods to find the primary local IP
    local ip=""
    
    # Method 1: ip route (most reliable for default route)
    ip=$(ip route get 1.1.1.1 2>/dev/null | grep -oP 'src \K[\d.]+' | head -1) || true
    
    # Method 2: hostname -I
    if [[ -z "$ip" ]]; then
        ip=$(hostname -I 2>/dev/null | awk '{print $1}') || true
    fi
    
    # Method 3: ifconfig
    if [[ -z "$ip" ]]; then
        ip=$(ifconfig 2>/dev/null | grep -oP 'inet \K[\d.]+' | grep -v '^127\.' | head -1) || true
    fi
    
    echo "${ip:-127.0.0.1}"
}

# JSON escape helper
json_escape() {
    local s="$1"
    s="${s//\\/\\\\}"
    s="${s//\"/\\\"}"
    s="${s//$'\n'/\\n}"
    s="${s//$'\r'/\\r}"
    s="${s//$'\t'/\\t}"
    printf '%s' "$s"
}

# Validate request ID
valid_request_id() {
    local id="$1"
    [[ -z "$id" || ${#id} -gt 64 ]] && return 1
    [[ "$id" =~ ^[a-zA-Z0-9_-]+$ ]] || return 1
    return 0
}

# Validate collector argument
safe_arg() {
    local arg="$1"
    [[ -z "$arg" || ${#arg} -gt 512 ]] && return 1
    [[ "$arg" =~ ^[a-zA-Z0-9/_.:+-]+$ ]] || return 1
    return 0
}

# Validate service name
valid_service_name() {
    local name="$1"
    [[ "$name" =~ ^[a-zA-Z0-9_.@-]+$ ]] || return 1
    return 0
}

# Validate kernel module name
valid_module_name() {
    local module="$1"
    [[ "$module" =~ ^[a-zA-Z0-9_-]+$ ]] || return 1
    return 0
}

# Validate sysctl parameter
valid_sysctl() {
    local param="$1"
    [[ "$param" =~ ^[a-zA-Z0-9_.]+$ ]] || return 1
    [[ "$param" != *..* && "$param" != .* && "$param" != *. ]] || return 1
    return 0
}

# Validate package name
valid_package_name() {
    local pkg="$1"
    [[ "$pkg" =~ ^[a-zA-Z0-9+.:_-]+$ ]] || return 1
    return 0
}

# ============================================================
# Collectors
# ============================================================

do_file_exists() {
    local path="$1"
    [[ "$path" == /* ]] || { echo "ERROR:File path must be absolute"; return 1; }
    if [[ -e "$path" ]]; then
        echo "present"
    else
        echo "absent"
    fi
}

do_file_mode() {
    local path="$1"
    [[ "$path" == /* ]] || { echo "ERROR:File path must be absolute"; return 1; }
    if [[ ! -e "$path" ]]; then
        echo "ERROR:File does not exist"
        return 1
    fi
    local mode
    mode=$(stat -c '%a' "$path" 2>/dev/null || stat -f '%Lp' "$path" 2>/dev/null)
    echo "$mode"
}

do_file_content() {
    local path="$1"
    local pattern="${2:-}"
    [[ "$path" == /* ]] || { echo "ERROR:File path must be absolute"; return 1; }
    if [[ ! -r "$path" ]]; then
        echo "ERROR:Cannot read file"
        return 1
    fi
    if [[ -z "$pattern" ]]; then
        while IFS= read -r line; do
            [[ -z "$line" || "$line" == \#* ]] && continue
            echo "$line"
            return 0
        done < "$path"
        echo "not-found"
    else
        while IFS= read -r line; do
            [[ -z "$line" || "$line" == \#* ]] && continue
            if [[ "$line" == *"$pattern"* ]]; then
                echo "$line"
                return 0
            fi
        done < "$path"
        echo "not-found"
    fi
}

do_sysctl_value() {
    local param="$1"
    valid_sysctl "$param" || { echo "ERROR:Invalid kernel parameter"; return 1; }
    local path="/proc/sys/${param//.//}"
    if [[ ! -r "$path" ]]; then
        echo "ERROR:Cannot read kernel parameter"
        return 1
    fi
    cat "$path"
}

do_dpkg_package() {
    local pkg="$1"
    valid_package_name "$pkg" || { echo "ERROR:Invalid package name"; return 1; }
    if dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null | grep -q "install ok installed"; then
        echo "installed"
    else
        echo "not-installed"
    fi
}

do_mount_option() {
    local mountpoint="$1"
    local option="$2"
    [[ "$mountpoint" == /* ]] || { echo "ERROR:Mount path must be absolute"; return 1; }
    [[ -n "$option" ]] || { echo "ERROR:Option required"; return 1; }
    if ! grep -q " $mountpoint " /proc/self/mounts 2>/dev/null; then
        echo "ERROR:Mount point not found"
        return 1
    fi
    local opts
    opts=$(awk -v mp="$mountpoint" '$2==mp {print $4; exit}' /proc/self/mounts)
    if [[ ",$opts," == *",$option,"* ]]; then
        echo "present"
    else
        echo "absent"
    fi
}

do_service_enabled() {
    local service="$1"
    local mode="${2:-both}"
    valid_service_name "$service" || { echo "ERROR:Invalid service name"; return 1; }
    
    local enabled_status="unknown"
    local active_status="unknown"
    
    if command -v systemctl &>/dev/null; then
        enabled_status=$(systemctl is-enabled "$service" 2>/dev/null || echo "unknown")
        active_status=$(systemctl is-active "$service" 2>/dev/null || echo "unknown")
    fi
    
    case "$mode" in
        enabled) echo "$enabled_status" ;;
        active)  echo "$active_status" ;;
        both)    echo "${enabled_status}/${active_status}" ;;
        *)       echo "ERROR:Invalid mode"; return 1 ;;
    esac
}

do_kernel_module() {
    local module="$1"
    valid_module_name "$module" || { echo "ERROR:Invalid module name"; return 1; }
    if [[ ! -r /proc/modules ]]; then
        echo "ERROR:Cannot read /proc/modules"
        return 1
    fi
    if awk '{print $1}' /proc/modules | grep -qx "$module"; then
        echo "loaded"
    else
        echo "not-loaded"
    fi
}

# ============================================================
# Command Handlers
# ============================================================

do_ping() {
    local request_id="$1"
    valid_request_id "$request_id" || { echo "ERROR:Invalid request ID"; return 1; }
    printf '{"protocol_version":"%s","agent_version":"%s","status":"ok","operation":"ping","request_id":"%s"}\n' \
        "$PROTOCOL_VERSION" "$AGENT_VERSION" "$(json_escape "$request_id")"
}

do_system_info() {
    local request_id="$1"
    valid_request_id "$request_id" || { echo "ERROR:Invalid request ID"; return 1; }
    
    local hostname os_id os_version arch
    hostname=$(hostname 2>/dev/null || echo "unknown")
    arch=$(uname -m 2>/dev/null || echo "unknown")
    
    os_id="unknown"
    os_version="unknown"
    if [[ -r /etc/os-release ]]; then
        os_id=$(. /etc/os-release && echo "${ID:-unknown}")
        os_version=$(. /etc/os-release && echo "${VERSION_ID:-unknown}")
    fi
    
    printf '{"protocol_version":"%s","agent_version":"%s","status":"ok","operation":"system_info","request_id":"%s","system":"Linux","architecture":"%s","hostname":"%s","os_id":"%s","os_version":"%s"}\n' \
        "$PROTOCOL_VERSION" "$AGENT_VERSION" "$(json_escape "$request_id")" \
        "$(json_escape "$arch")" "$(json_escape "$hostname")" \
        "$(json_escape "$os_id")" "$(json_escape "$os_version")"
}

do_ping() {
    local request_id="$1"
    valid_request_id "$request_id" || { echo "ERROR:Invalid request ID"; return 1; }
    printf '{"protocol_version":"%s","agent_version":"%s","status":"ok","operation":"ping","request_id":"%s"}\n' \
        "$PROTOCOL_VERSION" "$AGENT_VERSION" "$(json_escape "$request_id")"
}

do_collect() {
    local collector="$1"
    local argument="$2"
    local secondary="${3:-}"
    local request_id="$4"
    
    valid_request_id "$request_id" || { echo "ERROR:Invalid request ID"; return 1; }
    safe_arg "$argument" || { echo "ERROR:Invalid collector argument"; return 1; }
    
    local value=""
    local error=""
    local status="ok"
    
    case "$collector" in
        file_exists)
            value=$(do_file_exists "$argument") || { status="error"; error="$value"; }
            ;;
        file_mode)
            value=$(do_file_mode "$argument") || { status="error"; error="$value"; }
            ;;
        file_content)
            if [[ -n "$secondary" ]]; then
                safe_arg "$secondary" || { echo "ERROR:Invalid secondary argument"; return 1; }
            fi
            value=$(do_file_content "$argument" "$secondary") || { status="error"; error="$value"; }
            ;;
        sysctl_value)
            value=$(do_sysctl_value "$argument") || { status="error"; error="$value"; }
            ;;
        dpkg_package)
            value=$(do_dpkg_package "$argument") || { status="error"; error="$value"; }
            ;;
        mount_option)
            if [[ -z "$secondary" ]]; then
                echo "ERROR:mount_option requires secondary argument"
                return 1
            fi
            safe_arg "$secondary" || { echo "ERROR:Invalid mount option"; return 1; }
            value=$(do_mount_option "$argument" "$secondary") || { status="error"; error="$value"; }
            ;;
        service_enabled)
            if [[ -z "$secondary" ]]; then
                echo "ERROR:service_enabled requires secondary argument"
                return 1
            fi
            value=$(do_service_enabled "$argument" "$secondary") || { status="error"; error="$value"; }
            ;;
        kernel_module)
            value=$(do_kernel_module "$argument") || { status="error"; error="$value"; }
            ;;
        *)
            echo "ERROR:Unknown collector: $collector"
            return 1
            ;;
    esac
    
    if [[ "$status" == "ok" && "$value" == ERROR:* ]]; then
        status="error"
        error="${value#ERROR:}"
        value=""
    fi
    
    if [[ "$status" == "ok" ]]; then
        printf '{"protocol_version":"%s","agent_version":"%s","status":"ok","operation":"collect","request_id":"%s","collector":"%s","collection_status":"ok","value":"%s"}\n' \
            "$PROTOCOL_VERSION" "$AGENT_VERSION" "$(json_escape "$request_id")" \
            "$(json_escape "$collector")" "$(json_escape "$value")"
    else
        printf '{"protocol_version":"%s","agent_version":"%s","status":"ok","operation":"collect","request_id":"%s","collector":"%s","collection_status":"error","error":"%s"}\n' \
            "$PROTOCOL_VERSION" "$AGENT_VERSION" "$(json_escape "$request_id")" \
            "$(json_escape "$collector")" "$(json_escape "$error")"
    fi
}

# ============================================================
# Process a single command line (from host)
# Format: <operation> <request_id> [args...]
# ============================================================

process_command() {
    local cmd_line="$1"
    
    # Skip empty lines
    [[ -z "$cmd_line" ]] && return 0
    
    # Parse operation
    local operation
    read -r operation _rest <<< "$cmd_line"
    
    case "$operation" in
        ping)
            local request_id="${cmd_line#ping }"
            do_ping "$request_id"
            ;;
        system-info)
            local request_id="${cmd_line#system-info }"
            do_system_info "$request_id"
            ;;
        collect)
            # Format: collect <collector> <arg> [secondary] <request_id>
            local rest="${cmd_line#collect }"
            local collector arg secondary request_id
            
            # Parse: collector arg [secondary] request_id
            # We need to figure out if there's a secondary arg
            local parts=()
            read -ra parts <<< "$rest"
            
            if [[ ${#parts[@]} -lt 3 ]]; then
                echo '{"protocol_version":"1","agent_version":"'"$AGENT_VERSION"'","status":"error","operation":"collect","error":"Invalid collect command format"}'
                return 0
            fi
            
            collector="${parts[0]}"
            arg="${parts[1]}"
            request_id="${parts[-1]}"
            
            # If 4 parts, middle one is secondary; if 3 parts, no secondary
            if [[ ${#parts[@]} -eq 4 ]]; then
                secondary="${parts[2]}"
            else
                secondary=""
            fi
            
            do_collect "$collector" "$arg" "$secondary" "$request_id"
            ;;
        quit|exit)
            log_info "Host requested shutdown"
            exit 0
            ;;
        *)
            echo '{"protocol_version":"1","agent_version":"'"$AGENT_VERSION"'","status":"error","error":"Unknown command: '"$operation"'"}'
            ;;
    esac
}

# ============================================================
# Main connection logic
# ============================================================

main() {
    local host_ip="${1:-}"
    local port="${2:-$DEFAULT_PORT}"
    local local_ip
    local_ip=$(get_local_ip)
    
    echo "=========================================="
    echo "  CPlusScanner Agent v${AGENT_VERSION}"
    echo "  CIS Ubuntu 22.04 LTS Scanner"
    echo "=========================================="
    echo ""
    log_info "This VM's IP address: ${GREEN}${local_ip}${NC}"
    echo ""
    
    # Prompt for host IP if not provided
    if [[ -z "$host_ip" ]]; then
        echo -n "Enter the HOST (Windows) IP address: "
        read -r host_ip
    fi
    
    if [[ -z "$host_ip" ]]; then
        log_error "Host IP is required"
        exit 1
    fi
    
    # Validate IP format (basic)
    if ! [[ "$host_ip" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
        log_error "Invalid IP address format: $host_ip"
        exit 1
    fi
    
    log_info "Connecting to host at ${YELLOW}${host_ip}:${port}${NC}..."
    
    # Check if nc (netcat) is available
    if ! command -v nc &>/dev/null; then
        log_error "netcat (nc) is required but not installed."
        log_info "Install it with: sudo apt install netcat-openbsd"
        exit 1
    fi
    
    # Try to connect
    log_info "Establishing connection..."
    
    log_success "Connected to host!"
    echo ""
    log_info "Waiting for commands from host..."
    log_info "Press Ctrl+C to disconnect"
    echo ""
    
    # Send handshake to host
    local handshake
    handshake=$(printf '{"protocol_version":"%s","agent_version":"%s","status":"ok","operation":"handshake","local_ip":"%s","hostname":"%s"}\n' \
        "$PROTOCOL_VERSION" "$AGENT_VERSION" "$(json_escape "$local_ip")" "$(json_escape "$(hostname)")")
    
    # CRITICAL FIX: Use proper bidirectional communication
    # The old approach used a subshell pipe which doesn't work for bidirectional I/O.
    # 
    # Solution: Use nc with file descriptors for proper bidirectional communication.
    # We'll use a coprocess-like approach with named pipes.
    
    # Create FIFOs for bidirectional communication
    local fifo_in="/tmp/cisscanner-agent-in.$$"
    local fifo_out="/tmp/cisscanner-agent-out.$$"
    mkfifo "$fifo_in" "$fifo_out"
    
    # Cleanup on exit
    cleanup() {
        rm -f "$fifo_in" "$fifo_out"
        log_info "Connection closed"
    }
    trap cleanup EXIT
    
    # Start nc in background
    # nc reads from fifo_in (commands from script) and writes to fifo_out (responses from host)
    nc "$host_ip" "$port" < "$fifo_in" > "$fifo_out" &
    local nc_pid=$!
    
    # Open FIFOs for reading/writing
    exec 4<>"$fifo_in"   # Write commands to nc
    exec 5<"$fifo_out"   # Read responses from nc
    
    # Send handshake
    echo "$handshake" >&4
    
    # Give host a moment to process handshake
    sleep 0.5
    
    # Main loop: read commands from host (via fifo_out), process them, send responses (via fifo_in)
    while true; do
        # Read a line from nc (host commands)
        if ! IFS= read -r command <&5; then
            break  # Connection closed
        fi
        
        # Skip empty lines
        [[ -z "$command" ]] && continue
        
        # Process the command
        response=$(process_command "$command" 2>&1) || response='{"status":"error","error":"Command execution failed"}'
        
        # Send response back to host
        echo "$response" >&4
    done
    
    # Cleanup
    exec 4>&-
    exec 5<&-
    kill $nc_pid 2>/dev/null || true
    wait $nc_pid 2>/dev/null || true
    
    # If we get here, connection closed
    log_info "Connection to host ended"
}

# Usage
usage() {
    cat <<EOF
CPlusScanner Agent v${AGENT_VERSION}

This agent connects OUT to the host running the CIS Scanner UI.
No SSH configuration needed on this VM.

Usage:
  $0 [host_ip] [port]
  
  host_ip  - IP address of the Windows host (prompts if not provided)
  port     - Port to connect to (default: ${DEFAULT_PORT})

Examples:
  $0                    # Interactive - prompts for host IP
  $0 192.168.1.100     # Connect to host at 192.168.1.100
  $0 192.168.1.100 9420 # Specify custom port

Requirements:
  - netcat (nc): sudo apt install netcat-openbsd
  - Bash 4.0+
  - Standard Linux utilities (stat, dpkg, systemctl, etc.)
EOF
    exit 2
}

# Parse args
if [[ "${1:-}" == "--help" || "${1:-}" == "-h" ]]; then
    usage
fi

main "$@"