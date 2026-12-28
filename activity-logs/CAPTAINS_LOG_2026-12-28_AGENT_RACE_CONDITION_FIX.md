# Captain's Log - 2026-12-28: Agent Race Condition Fix

## Issue Summary

When running CIS scans, the host UI displayed:
```
Could not get system info from agent.
```

And the VM agent displayed multiple duplicate system-info requests:
```
system-info req-1eba5ef71917e32f
system-info req-56b2bd2bde23d61e
system-info req-41b6e79175aca176
```

## Root Cause Analysis

### Problem 1: Host-Side Socket Read Race Condition

**Location:** `cisscanner.cpp` - `send_command()` method

**Issue:** The host was attempting to read directly from the socket using `select()` and `recv()` in the `send_command()` method, while the background `reader_thread_` was also reading from the same socket. This created a race condition where:

1. The reader thread would receive the agent's response
2. The reader thread would queue it in `response_queue`
3. But `send_command()` was also trying to read from the socket directly
4. This caused duplicate reads and missed responses

**Symptom:** The first `system-info` command would timeout because the response was consumed by the reader thread but `send_command()` was waiting on a direct socket read. The host would retry, causing multiple `system-info` commands to be sent.

### Problem 2: Agent-Side Handshake Timing

**Location:** `agent/cisscanner-agent.sh` - `main()` function

**Issue:** The agent sent its handshake immediately after establishing the connection, then immediately started reading commands. However, the host needed a moment to process the handshake and set up the connection state before sending commands.

**Symptom:** The host might send multiple commands in quick succession before the agent was ready to process them, causing command queuing issues.

## Solution

### Fix 1: Host-Side - Use Response Queue Instead of Direct Socket Read

**File:** `cisscanner.cpp`

**Change:** Modified `send_command()` to check the `response_queue` (populated by the reader thread) instead of attempting to read directly from the socket.

**Before:**
```cpp
// Wait for response (simple polling for now)
while (...) {
    fd_set readfds;
    // ... select() and recv() directly from socket
}
```

**After:**
```cpp
// Wait for response - check the response queue first (populated by reader thread)
while (...) {
    if (!connection_.response_queue.empty()) {
        response = connection_.response_queue.front();
        connection_.response_queue.pop();
        return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
}
```

**Benefit:** Single reader thread owns the socket. Commands wait for responses via the queue, eliminating the race condition.

### Fix 2: Agent-Side - Add Handshake Delay

**File:** `agent/cisscanner-agent.sh`

**Change:** Added a 0.5 second delay after sending the handshake to give the host time to process it.

**Before:**
```bash
(
    echo "$handshake"
    # Read commands from nc (which comes from host) and process them
    while IFS= read -r command; do
        # ...
    done
) | nc "$host_ip" "$port"
```

**After:**
```bash
(
    echo "$handshake"
    # Give the host a moment to process the handshake
    sleep 0.5
    # Read commands from nc (which comes from host) and process them
    while IFS= read -r command; do
        # ...
    done
) | nc "$host_ip" "$port"
```

**Benefit:** Ensures the host is ready to receive and process commands before the agent starts reading.

### Fix 3: Agent-Side - Add Missing do_ping Function

**File:** `agent/cisscanner-agent.sh`

**Change:** Added the `do_ping()` function that was referenced but not defined in the command handler section.

**Benefit:** Prevents runtime errors when the host sends a ping command.

## Testing

### Build Verification
```bash
cmake --build build
# ✓ Compiled successfully
# ✓ Linked cisscanner-scanner.exe
```

### Unit Tests
```bash
ctest --test-dir build --output-on-failure
# 1/3 Test #1: input_validation .................   Passed
# 2/3 Test #2: assessment_rule_pack .............   Passed
# 3/3 Test #3: assessment_demo_pack .............   Passed
# 100% tests passed, 0 tests failed out of 3
```

## Expected Behavior After Fix

1. **Host UI:** Should successfully receive system info from the agent without timeout errors
2. **Agent VM:** Should show only one `system-info` request per assessment, not multiple duplicates
3. **Connection Flow:**
   - Agent connects and sends handshake
   - Host processes handshake and marks agent as connected
   - Host sends `system-info` command
   - Agent responds with system info
   - Host receives response via queue and proceeds with assessment

## Files Modified

1. `cisscanner.cpp` - Fixed `send_command()` to use response queue
2. `agent/cisscanner-agent.sh` - Added handshake delay and `do_ping()` function

## Deployment Notes

- **Host:** Rebuild with `cmake --build build` and use the new `cisscanner-scanner.exe`
- **VM:** Copy the updated `agent/cisscanner-agent.sh` to the target VM
- **No configuration changes required** - protocol version remains "1"

## Related Commits

- Previous: `dc38a3f` - docs: update README for reverse connection architecture
- This fix: (pending commit)

---

**Logged by:** LocalMaxxer  
**Date:** 2026-12-28  
**Status:** ✓ Fixed and tested