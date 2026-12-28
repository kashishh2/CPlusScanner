# CPlusScanner — CIS Ubuntu Linux 22.04 LTS Scanner

A single-executable CIS benchmark scanner with a graphical UI. Uses a **reverse connection** architecture — the agent on your VM connects *out* to the host, so no SSH server or key setup is needed on the VM.

## Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│  HOST (Windows)                                                  │
│  ┌─────────────────────────────────────────────────────────────┐│
│  │  cisscanner-scanner.exe  (single unified executable)        ││
│  │  ┌──────────┐  ┌──────────────┐  ┌───────────────────────┐ ││
│  │  │  ImGui   │  │  Assessment  │  │  TCP Listener         │ ││
│  │  │  UI      │──│  Engine      │──│  (port 9420)          │ ││
│  │  └──────────┘  └──────────────┘  └───────────┬───────────┘ ││
│  └───────────────────────────────────────────────┼─────────────┘│
└──────────────────────────────────────────────────┼───────────────┘
                                                   │
                              Agent connects OUT   │
                              (no SSH needed)      │
                                                   ▼
┌─────────────────────────────────────────────────────────────────┐
│  TARGET VM (Ubuntu 22.04)                                        │
│  ┌─────────────────────────────────────────────────────────────┐│
│  │  cisscanner-agent.sh  (bash script)                         ││
│  │  - Connects to host on port 9420                            ││
│  │  - Receives CIS check commands                              ││
│  │  - Returns JSON results                                     ││
│  └─────────────────────────────────────────────────────────────┘│
└─────────────────────────────────────────────────────────────────┘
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
scp agent/cisscanner-agent.sh user@your-vm:~/

# Make it executable
chmod +x cisscanner-agent.sh
```

**VM requirement:** Install netcat (for the TCP connection):
```bash
sudo apt install netcat-openbsd
```

### 3. Run the Scanner

**On the host:**
1. Launch `cisscanner-scanner.exe`
2. Go to the **Connection** tab
3. Click **"Start Listening"** — the UI shows your host IP (e.g., `192.168.1.100`)
4. Status shows "WAITING FOR AGENT..."

**On the VM:**
```bash
# Option 1: Pass host IP as argument
./cisscanner-agent.sh 192.168.1.100

# Option 2: Interactive (prompts for host IP)
./cisscanner-agent.sh
```

The agent connects to the host. The UI updates to **"AGENT CONNECTED"**.

**Run the scan:**
1. Go to the **CIS Assessment** tab
2. Select a profile and click **Run Assessment**
3. Results appear in the UI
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
- CMake 3.20+ and a C++17 compiler (to build)
- No SSH client needed — uses TCP listener

### Target VM
- Ubuntu 22.04 LTS
- Bash shell (default)
- `netcat-openbsd` (`sudo apt install netcat-openbsd`)
- **No SSH server needed** — agent connects outbound

## Project Structure

```
CPlusScanner/
├── cisscanner.cpp          # Unified executable (UI + engine + TCP listener)
├── assessment.cpp          # CIS rule engine + built-in rules
├── agent/
│   └── cisscanner-agent.sh # Deploy to VM (bash script, reverse connection)
├── include/
│   ├── assessment.hpp      # Assessment types and API
│   ├── input_validation.hpp
│   └── protocol.hpp
├── tests/                  # Unit tests
├── CMakeLists.txt
├── activity-logs/          # Development logs
└── examples/
    └── demo-rule-pack.tsv  # Example external rule pack
```

## Security Notes

- The agent script is **read-only** — it cannot modify the target system
- The agent connects **outbound** to the host — no inbound ports on the VM
- The scanner never executes arbitrary commands on the VM — only the predefined collectors
- Input validation prevents command injection in all collector arguments
- All communication is over a single persistent TCP connection

## Troubleshooting

**Agent can't connect:**
- Verify the host IP shown in the scanner UI
- Check firewall on host allows port 9420
- Ensure both machines are on the same network

**"netcat: command not found":**
```bash
sudo apt install netcat-openbsd
```

**Agent disconnects immediately:**
- Check that the scanner is still listening
- Verify no firewall is blocking the connection