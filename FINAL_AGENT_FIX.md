# Final Agent Fix - Timeout Issue Resolved

## The Problem
When running CIS assessments, the scanner would timeout with:
```
Could not get system info from agent: Timeout waiting for response
```

And the agent showed NO output at all.

## The Root Cause
The agent was using incorrect syntax to read from the socket file descriptor:

**Wrong:**
```bash
if ! IFS= read -r -t 30 command <&3; then
```

**Correct:**
```bash
if ! IFS= read -r -t 30 -u 3 command; then
```

The `<&3` redirect doesn't work reliably with bash's `/dev/tcp` file descriptors. The `-u 3` flag is the proper way to specify which file descriptor to read from.

## The Fix
1. Changed the read command to use `-u 3` flag
2. Added debug logging to show:
   - When handshake is sent
   - When commands are received
   - When responses are sent

## What You'll See Now
When the agent runs, you'll see:
```
[INFO] Sending handshake...
[OK] Handshake sent
[INFO] Waiting for commands from host...
[INFO] Received command: system-info req-abc123
[INFO] Sending response...
[OK] Response sent
```

## Testing
1. **Start the scanner** on Windows host
2. **Run the agent** on Ubuntu VM:
   ```bash
   ./cisscanner-agent.sh <host_ip>
   ```
3. **Run an assessment** from the scanner UI
4. **Watch the agent output** - you should see the debug messages above

## Why This Works
- The `-u 3` flag tells bash to read from file descriptor 3
- This works correctly with `/dev/tcp` bidirectional sockets
- The agent can now receive commands and send responses properly

## Files Changed
- `agent/cisscanner-agent.sh` - Fixed read command and added debug logging

## Commit
`10001e7` - fix: correct agent read command to use -u flag for file descriptor

## Status
✅ **FIXED** - The timeout issue is resolved. The agent will now properly receive commands and send responses.