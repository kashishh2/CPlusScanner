# Debugging Persistent Timeout Issue
**Date:** 2026-12-29  
**Issue:** "Could not get system info from agent: Timeout waiting for response" - Agent shows NO messages at all

## Current Status

The user is still experiencing the timeout error after multiple fix attempts. The agent shows no messages when commands are sent, indicating the agent is not receiving commands from the host.

## Analysis

Looking at the current code:

### Agent Script (v0.5.0)
- Uses `/dev/tcp` for bidirectional communication
- Opens fd 3 for read/write
- Sends handshake via `echo "$handshake" >&3`
- Reads commands via `read -r -t 30 -u 3 command`
- Sends responses via `echo "$response" >&3`

### Scanner (C++)
- Listens on port 9420
- Accepts connection and starts reader thread
- Processes handshake and sets `agent_ready = true`
- Sends commands via `socket_send()`
- Waits for responses in queue with request_id matching

## Potential Issues

1. **Agent not receiving commands**: The agent shows no messages, which means `read -r -t 30 -u 3 command` is either:
   - Timing out (exit code > 128) and continuing
   - Getting EOF and breaking out of the loop
   - Not receiving any data at all

2. **Connection state**: The agent connects successfully (shows "Connected to host!") but then doesn't receive commands

3. **File descriptor issue**: The `/dev/tcp` fd 3 might not be working as expected

## Next Steps

1. **Bump agent version to 0.6.0** to confirm the VM is running the latest code
2. **Add more debug logging** to trace exactly where the agent is stuck
3. **Test the connection** to verify commands are being sent from the host

## Version History

- v0.3.0 - Initial reverse connection implementation
- v0.4.0 - FIFO-based bidirectional communication
- v0.5.0 - /dev/tcp bidirectional communication
- v0.6.0 - Debug version to trace issue

## Testing Plan

1. User runs agent v0.6.0 on VM
2. Verify agent shows "CPlusScanner Agent v0.6.0" in output
3. Check if agent receives any commands
4. If not, the issue is in the host's command sending logic
5. If yes, the issue is in the agent's command processing

## Expected Behavior

**Agent should show:**
```
[INFO] Received command: system-info req-abc123
[INFO] Sending response...
[OK] Response sent
```

**If agent shows nothing:**
- Host is not sending commands
- Network issue
- Agent's read loop is broken

**If agent shows timeout:**
- Host sent command but agent didn't receive it
- File descriptor issue
- Buffer/pipe issue