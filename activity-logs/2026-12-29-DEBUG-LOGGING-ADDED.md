# Debug Logging Added - Testing Instructions
**Date:** 2026-12-29  
**Commit:** d8fb63e

## What Was Added

Added detailed debug logging to trace the exact flow of commands and responses:

### In `send_command()`:
- Logs the command being sent
- Logs the extracted request_id
- Logs when command is sent successfully
- Logs each queued response being checked
- Logs the request_id comparison (expected vs actual)
- Logs when a match is found

### In `process_agent_message()`:
- Logs the received message
- Logs the extracted request_id
- Logs when response is queued
- Logs the queue size

## How to Test

1. **Run the scanner from command line** (not from GUI) to see debug output:
   ```powershell
   cd CPlusScanner
   .\build\cisscanner-scanner.exe
   ```

2. **Start the agent on the VM** (version 0.6.0):
   ```bash
   ./cisscanner-agent.sh <host_ip>
   ```

3. **Click "Run Assessment"** in the UI

4. **Check the console output** for debug messages like:
   ```
   [SCANNER] Sending command: system-info req-abc123
   [SCANNER] Extracted request_id: req-abc123
   [SCANNER] Command sent successfully (35 bytes)
   [SCANNER] Received message: {"protocol_version":"1",...}
   [SCANNER] Extracted request_id: req-abc123
   [SCANNER] Queued response. Queue size: 1
   [SCANNER] Checking queued response: {"protocol_version":"1",...}
   [SCANNER] Response request_id: req-abc123 vs expected: req-abc123
   [SCANNER] Match found! Returning response
   ```

## What to Look For

### If you see "Command sent successfully" but no "Received message":
- The agent is not receiving the command
- Network issue
- Agent's read loop is broken

### If you see "Received message" but request_id doesn't match:
- The agent is sending a different request_id
- Request ID extraction is broken
- Response format is wrong

### If you see "Match found!" but still get timeout:
- The response is being returned but not processed correctly
- Issue is in the assessment logic, not communication

### If you see NO debug output at all:
- The scanner executable wasn't rebuilt
- Running old version

## Expected Flow

1. User clicks "Run Assessment"
2. Scanner calls `get_system_info()`
3. `get_system_info()` calls `send_command("system-info req-xxx")`
4. Scanner sends command to agent
5. Agent receives command, processes it, sends response
6. Scanner's reader thread receives response
7. `process_agent_message()` queues the response
8. `send_command()` checks queue, finds matching request_id
9. Returns response to `get_system_info()`
10. Assessment proceeds

## Next Steps

Run the test and share the debug output so we can identify exactly where the breakdown is occurring.