#!/bin/bash
# CPlusScanner Agent - Simple bash script for Ubuntu VM
# Deploy this script to the target VM and ensure it's in PATH or reference it directly
# Usage: cisscanner-agent.sh <command> [args]
#
# Commands:
#   ping <request_id>           - Respond with pong for connectivity check
#   system-info <request_id>    - Return system information as JSON
#   collect <collector> <arg> [secondary] <request_id> - Run a CIS check collector
#
# Collectors supported:
#   file_exists <path>              - Check if file exists
#   file_mode <path>                - Get file permissions (octal)
#   file_content <path> <pattern>   - Read file, return line matching pattern
#   sysctl_value <param>            - Read kernel parameter from /proc/sys
#   dpkg_package <package>          - Check if package is installed
#   mount_option <mountpoint> <opt> - Check mount option presence
#   service_enabled <service> <mode> - Check systemd service (enabled/active/both)
#   kernel_module <module>          - Check if kernel module is loaded

set -euo pipefail

PROTOCOL_VERSION="1"
AGENT_VERSION="0.3.0"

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

# Validate request ID (alphanumeric + dash, max 64 chars)
valid_request_id() {
    local id="$1"
    [[ -z "$id" || ${#id} -gt 64 ]] && return 1
    [[ "$id" =~ ^[a-zA-Z0-9_-]+$ ]] || return 1
    return 0
}

# Validate collector argument (safe chars only)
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
    local name="$1"
    [[ "$name" =~ ^[a-zA-Z0-9_-]+$ ]] || return 1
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

# Collectors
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
        # Return first non-comment, non-empty line
        while IFS= read -r line; do
            [[ -z "$line" || "$line" == \#* ]] && continue
            echo "$line"
            return 0
        done < "$path"
        echo "not-found"
    else
        # Return first line matching pattern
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
        *)       echo "ERROR:Invalid mode. Use enabled, active, or both"; return 1 ;;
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

# Main command dispatcher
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
                echo "ERROR:mount_option requires a secondary argument (the mount option)"
                return 1
            fi
            safe_arg "$secondary" || { echo "ERROR:Invalid mount option"; return 1; }
            value=$(do_mount_option "$argument" "$secondary") || { status="error"; error="$value"; }
            ;;
        service_enabled)
            if [[ -z "$secondary" ]]; then
                echo "ERROR:service_enabled requires a secondary argument (enabled/active/both)"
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
    
    # Strip ERROR: prefix if present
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

# Usage
usage() {
    cat <<EOF
CPlusScanner Agent v${AGENT_VERSION} (protocol ${PROTOCOL_VERSION})
Usage: $0 <command> [args]

Commands:
  ping <request_id>
  system-info <request_id>
  collect <collector> <argument> [secondary] <request_id>

Collectors:
  file_exists <path>
  file_mode <path>
  file_content <path> [pattern]
  sysctl_value <param>
  dpkg_package <package>
  mount_option <mountpoint> <option>
  service_enabled <service> <enabled|active|both>
  kernel_module <module>
EOF
    exit 2
}

# Parse command
[[ $# -lt 1 ]] && usage

command="$1"
shift

case "$command" in
    ping)
        [[ $# -lt 1 ]] && usage
        do_ping "$1"
        ;;
    system-info)
        [[ $# -lt 1 ]] && usage
        do_system_info "$1"
        ;;
    collect)
        [[ $# -lt 3 ]] && usage
        do_collect "$1" "$2" "${3:-}" "${4:?request_id required}"
        ;;
    --help|-h)
        usage
        ;;
    *)
        echo "ERROR:Unknown command: $command"
        usage
        ;;
esac