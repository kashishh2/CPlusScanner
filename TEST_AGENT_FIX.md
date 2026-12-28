# Agent Fix - Read from File Descriptor

## Problem
The agent was timing out because it wasn't receiving commands from the host. The issue was with how the agent was reading from the socket file descriptor.

## Root Cause
The agent was using:
```bash
if ! IFS= read -r -t 30 command <&3; then
```

This syntax doesn't work correctly with bash's `/dev/tcp` file descriptors in all contexts.

## Solution
Changed to use the `-u` flag to specify the file descriptor:
```bash
if ! IFS= read -r -t 30 -u 3 command; then
```

This is the correct way to read from a specific file descriptor in bash.

## Additional Debugging
Added debug logging to the agent to show:
- When handshake is sent
- When commands are received
- When responses are sent

This will help diagnose any future connection issues.

## Testing
1. Start the scanner on Windows host
2. Run the agent on Ubuntu VM: `./cisscanner-agent.sh <host_ip>`
3. You should now see debug output showing:
   - "Sending handshake..."
   - "Handshake sent"
   - "Received command: system-info ..."
   - "Sending response..."
   - "Response sent"

## Files Changed
- `agent/cisscanner-agent.sh` - Fixed read command and added debug logging