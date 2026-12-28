# Captain's Log — 2026-12-28: Reverse Connection Architecture

## Objective
Redesign the agent/scanner communication from SSH-based (host connects to VM) to reverse-connection (agent connects to host), eliminating the need for SSH key configuration and manual IP entry on the host side.

## Problem
The previous architecture required:
- SSH key-based authentication setup on the VM
- Manual IP/port entry in the host UI
- SSH server running on the VM
- Complex SSH argument handling

This was overly complex for a local network scanning scenario.

## Solution: Bluetooth-style Pairing

### New Architecture
```
┌─────────────────────────────────────────────────────────────────┐
│  HOST (Windows)                                                  │
│  ┌─────────────────────────────────────────────────────────────┐│
│  │  CIS Scanner UI                                              ││
│  │  - Shows host IP address                                     ││
│  │  - Listens on port 9420                                      ││
│  │  - Accepts incoming agent connection                          ││
│  │  - Sends CIS check commands over the connection               ││
│  └─────────────────────────────────────────────────────────────┘│
└─────────────────────────────────────────────────────────────────┘
                              ▲
                              │ Agent connects OUT
                              │
┌─────────────────────────────────────────────────────────────────┐
│  VM (Ubuntu)                                                     │
│  ┌─────────────────────────────────────────────────────────────┐│
│  │  cisscanner-agent.sh                                         ││
│  │  - Shows VM IP address                                       ││
│  │  - Prompts for host IP (or accepts as argument)              ││
│  │  - Connects to host:9420                                     ││
│  │  - Executes commands, returns JSON results                    ││
│  └─────────────────────────────────────────────────────────────┘│
└─────────────────────────────────────────────────────────────────┘
```

### Changes Made

#### 1. Agent Script (`agent/cisscanner-agent.sh`)
- **Version**: 0.3.0 → 0.4.0
- **New behavior**: Connects OUT to host instead of waiting for SSH
- **Features**:
  - Auto-detects local IP address
  - Prompts for host IP if not provided as argument
  - Uses `nc` (netcat) for persistent TCP connection
  - Sends handshake on connection
  - Processes commands line-by-line from host
  - Same collectors as before (file_exists, file_mode, sysctl_value, etc.)

#### 2. Scanner (`cisscanner.cpp`)
- **Removed**: All SSH-related code (run_ssh, build_ssh_arguments, etc.)
- **Added**: AgentListener class with:
  - TCP server that listens on configurable port (default 9420)
  - Accept loop for incoming agent connections
  - Reader thread for processing agent responses
  - send_command() method for sending CIS check commands
- **UI Changes**:
  - Connection tab now shows "Start Listening" button
  - Displays host IP address
  - Shows "WAITING FOR AGENT..." / "AGENT CONNECTED" status
  - Instructions for agent setup

#### 3. CMakeLists.txt
- Added `ws2_32` and `iphlpapi` libraries for Windows socket support

### Usage Flow

1. **Host**: Run `cisscanner-scanner.exe`
   - Click "Start Listening"
   - Note the displayed IP address (e.g., 192.168.1.100)

2. **VM**: Run the agent
   ```bash
   ./cisscanner-agent.sh 192.168.1.100
   ```
   Or interactively:
   ```bash
   ./cisscanner-agent.sh
   # Shows VM IP, prompts for host IP
   ```

3. **Pairing**: UI shows "AGENT CONNECTED" when agent connects

4. **Scan**: Click "Run Assessment" on the CIS Assessment tab

### Requirements
- **Host**: Windows with the scanner executable
- **VM**: Ubuntu with `netcat-openbsd` installed (`sudo apt install netcat-openbsd`)
- **Network**: Both machines on same local network

### Files Changed
| File | Change |
|------|--------|
| `agent/cisscanner-agent.sh` | Complete rewrite - reverse connection mode |
| `cisscanner.cpp` | Complete rewrite - TCP listener instead of SSH |
| `CMakeLists.txt` | Added Windows socket libraries |

### Build & Test
- Build: `cmake -S . -B build -G Ninja && cmake --build build`
- Tests: All 3 tests pass (input_validation, assessment_rule_pack, assessment_demo_pack)
- Executable: `build/cisscanner-scanner.exe` (5.3 MB)