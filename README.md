# CPlusScanner — CIS Ubuntu Linux 22.04 LTS Scanner

A single-executable CIS benchmark scanner with a graphical UI that connects to your Ubuntu VM via SSH and runs CIS controls remotely.

## Architecture

```
┌─────────────────────────────────────────────────────────┐
│  HOST (Windows/Linux)                                    │
│                                                          │
│  cisscanner-scanner.exe  (single unified executable)     │
│  ┌──────────┐  ┌──────────────┐  ┌───────────────────┐ │
│  │  ImGui   │  │  Assessment  │  │  SSH Controller   │ │
│  │  UI      │──│  Engine      │──│  (built-in)       │ │
│  └──────────┘  └──────────────┘  └────────┬──────────┘ │
└────────────────────────────────────────────┼────────────┘
                                             │ SSH
┌────────────────────────────────────────────┼────────────┐
│  TARGET VM (Ubuntu 22.04)                  │             │
│                                            ▼             │
│  ┌─────────────────────────────────────────────────────┐ │
│  │  cisscanner-agent.sh  (bash script, no deps needed) │ │
│  │  - ping        → connectivity check                 │ │
│  │  - system-info → OS/version/hostname               │ │
│  │  - collect     → run CIS check collectors           │ │
│  └─────────────────────────────────────────────────────┘ │
└──────────────────────────────────────────────────────────┘
```

## Quick Start

### 1. Build the Scanner (on your host machine)

```bash
cmake -S . -B build -G Ninja
cmake --build build
```

The executable will be at `build/cisscanner-scanner.exe` (Windows) or `build/cisscanner-scanner` (Linux).

### 2. Deploy the Agent to your Ubuntu VM

```bash
# Copy the agent script to your VM
scp agent/cisscanner-agent.sh user@your-vm:/usr/local/bin/

# Make it executable
ssh user@your-vm "chmod +x /usr/local/bin/cisscanner-agent.sh"
```

That's it! No compilation, no dependencies — just bash.

### 3. Run the Scanner

```bash
./build/cisscanner-scanner
```

1. **Connection tab**: Enter your VM's IP, SSH username, and private key path
2. Click **Connect to VM**
3. **CIS Assessment tab**: Select a profile and click **Run Assessment**
4. **Report tab**: Export results as HTML

## CIS Benchmark Coverage

Built-in rules target **CIS Ubuntu Linux 22.04 LTS Benchmark v3.0.0**:

| Section | Coverage |
|---------|----------|
| 1.1.x  | Filesystem configuration (mount options, partitions) |
| 1.5.x  | Kernel parameters (ASLR, core dumps, network) |
| 1.6.x  | Mandatory Access Control (AppArmor) |
| 2.x    | Services (disable unnecessary) |
| 3.x    | Network configuration (firewall, TCP, routing) |
| 4.x    | Logging (auditd, rsyslog) |
| 5.x    | SSH and access control |
| 6.1.x  | System maintenance (updates, AIDE) |

**Profiles supported:**
- Level 1 - Server
- Level 2 - Server
- Level 1 - Workstation
- Level 2 - Workstation

## Agent Script Collectors

The bash agent supports these read-only collectors:

| Collector | Arguments | Description |
|-----------|-----------|-------------|
| `file_exists` | `<path>` | Check file existence |
| `file_mode` | `<path>` | Get file permissions (octal) |
| `file_content` | `<path> [pattern]` | Read config file line |
| `sysctl_value` | `<param>` | Read kernel parameter |
| `dpkg_package` | `<package>` | Check package installed |
| `mount_option` | `<mountpoint> <option>` | Check mount option |
| `service_enabled` | `<service> <mode>` | Check systemd service |
| `kernel_module` | `<module>` | Check if module loaded |

## Requirements

### Host (scanner machine)
- Windows 10/11 or Linux
- SSH client (`ssh` in PATH)
- CMake 3.20+ and a C++17 compiler (to build)

### Target VM
- Ubuntu 22.04 LTS
- SSH server running
- Bash shell (default)
- No additional packages needed for the agent

## Project Structure

```
CPlusScanner/
├── cisscanner.cpp          # Unified executable (UI + engine + SSH)
├── assessment.cpp          # CIS rule engine + built-in rules
├── agent/
│   └── cisscanner-agent.sh # Deploy to VM (bash script)
├── include/
│   ├── assessment.hpp      # Assessment types and API
│   ├── input_validation.hpp
│   └── protocol.hpp
├── tests/                  # Unit tests
├── CMakeLists.txt
└── examples/
    └── demo-rule-pack.tsv  # Example external rule pack
```

## Security Notes

- The agent script is **read-only** — it cannot modify the target system
- All SSH connections use key-based authentication only (no passwords)
- The scanner never executes arbitrary commands on the VM — only the predefined collectors
- Input validation prevents command injection in all collector arguments