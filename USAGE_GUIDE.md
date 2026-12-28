# CPlusScanner: How to Use the Fixed Version
**Date:** 2026-12-28  
**Status:** ✅ READY TO USE

## Quick Start

### 1. Build the Scanner (if not already built)
```bash
cd CPlusScanner
cmake -S . -B build -G Ninja
cmake --build build
```

### 2. Start the Scanner on Windows
```bash
build/cisscanner-scanner.exe
```

The scanner will start listening on port 9420 and display the host IP address.

### 3. Start the Agent on Ubuntu VM

**On the VM:**
```bash
# Make sure netcat is installed
sudo apt install netcat-openbsd

# Make the agent executable
chmod +x cisscanner-agent.sh

# Run the agent (replace 192.168.x.x with your Windows host IP)
./cisscanner-agent.sh 192.168.x.x 9420
```

**Expected output:**
```
==========================================
  CPlusScanner Agent v0.4.0
  CIS Ubuntu 22.04 LTS Scanner
==========================================

[INFO] This VM's IP address: 192.168.x.x

[INFO] Connecting to host at 192.168.x.x:9420...
[OK] Connected to host!

[INFO] Waiting for commands from host...
[INFO] Press Ctrl+C to disconnect
```

### 4. Run the Assessment

In the scanner UI:
1. Click "Run Assessment"
2. Wait for completion (should take a few seconds)
3. View results

**Expected behavior:**
- ✅ No timeout errors
- ✅ System information displayed
- ✅ Assessment completes successfully

## What Was Fixed

### The Problem
The agent script used a subshell pipe for communication, which doesn't work for bidirectional I/O. The agent could send the handshake but could never receive commands from the host.

### The Solution
Replaced the subshell pipe with FIFOs (named pipes) for proper bidirectional communication:
- Agent can now receive commands from the host
- Agent can send responses back to the host
- No more timeouts

## Troubleshooting

### Agent Can't Connect
**Symptom:** "Failed to connect" or connection refused

**Solution:**
1. Check that the scanner is running on Windows
2. Verify the IP address is correct
3. Check Windows Firewall allows port 9420:
   ```powershell
   netsh advfirewall firewall add rule name="CPlusScanner" dir=in action=allow protocol=TCP localport=9420
   ```

### Agent Connects But Times Out
**Symptom:** "Timeout waiting for response"

**Solution:**
This should NOT happen with the fixed version. If it does:
1. Make sure you're using the latest agent script (commit `43eda17` or later)
2. Check that the agent script is executable: `chmod +x cisscanner-agent.sh`
3. Verify netcat is installed: `nc -h`

### Commands Fail
**Symptom:** "Command execution failed" or similar errors

**Solution:**
1. Check agent output for error messages
2. Verify the VM has the required tools (stat, dpkg, systemctl, etc.)
3. Check that the VM is Ubuntu 22.04 LTS

## Files

### Main Executable
- `build/cisscanner-scanner.exe` - The scanner UI (Windows)

### Agent Script
- `agent/cisscanner-agent.sh` - The agent script (Ubuntu VM)

### Documentation
- `README.md` - Main documentation
- `FIX_SUMMARY.md` - Complete fix summary
- `activity-logs/` - Detailed captain's logs for each fix

## Version Information

- **Scanner Version:** 0.4.0
- **Agent Version:** 0.4.0
- **Protocol Version:** 1
- **CIS Benchmark:** v3.0.0
- **Target OS:** Ubuntu 22.04 LTS

## Support

If you encounter any issues:
1. Check the captain's logs in `activity-logs/`
2. Review `FIX_SUMMARY.md` for the complete debugging journey
3. Verify you're using the latest version (commit `3345ec3` or later)

## Known Issues

None - all previously reported issues have been resolved.

## Recent Changes

- ✅ Fixed bidirectional communication in agent (commit `43eda17`)
- ✅ Fixed handshake queue blocking (commit `561a899`)
- ✅ Added error diagnostics (commit `d683274`)
- ✅ Added agent readiness synchronization (commit `4eb983d`)
- ✅ Added request ID matching (commit `d5250fa`)
- ✅ Fixed race condition (commit `f1a076f`)

---

**Status:** ✅ READY FOR PRODUCTION USE

The system is now fully functional and ready to scan Ubuntu 22.04 LTS VMs against CIS Benchmark v3.0.0.