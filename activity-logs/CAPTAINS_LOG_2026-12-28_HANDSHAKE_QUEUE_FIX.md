# Captain's Log - 2026-12-28: Critical Fix - Handshake Queue Blocking

## Issue Summary

The user reported the error:
```
Could not get system info from agent: Timeout waiting for response (request_id: req-34890384903)
```

This indicated that the `system-info` command was timing out - the host sent the command but never received a response.

## Root Cause Analysis

### Problem: Handshake Message Queued as Response

**Location:** `cisscanner.cpp` - `process_agent_message()` method

**Issue:** The `process_agent_message()` method was queuing ALL messages, including the handshake, into the `response_queue`. This caused a critical bug:

1. Agent connects and sends handshake
2. Host receives handshake and processes it
3. Host sets `agent_ready = true` ✓
4. **BUT**: Host ALSO queues the handshake message into `response_queue` ✗
5. User clicks "Run Assessment"
6. Host sends `system-info req-abc123`
7. Agent responds with `{"operation":"system_info","request_id":"req-abc123",...}`
8. Reader thread receives response and queues it
9. `send_command()` checks queue and finds:
   - First item: handshake message (no request_id field)
   - Second item: actual response (has matching request_id)
10. `send_command()` pops the handshake, doesn't find matching request_id, discards it
11. Continues checking... but the actual response was already discarded!
12. **Timeout occurs** because the correct response was thrown away

**Why this happened:**

The code was:
```cpp
void process_agent_message(const std::string& message) {
    // ... extract fields ...
    
    if (operation == "handshake") {
        // Set agent_ready = true
    }
    
    // Queue ALL messages (including handshake!)
    connection_.response_queue.push(message);
}
```

The handshake was being queued even though it's not a command response.

## The Fix

### Change: Don't Queue Handshake Messages

**File:** `cisscanner.cpp`

**Solution:**

1. **Check for handshake BEFORE queuing:**
   - If the message is a handshake, process it and return early
   - Don't queue it into the response_queue

2. **Only queue actual command responses:**
   - Messages with operations like "system_info", "collect", "ping" get queued
   - Handshake is handled separately

3. **Added whitespace trimming:**
   - Trim leading/trailing whitespace from received lines
   - Prevents parsing issues from extra spaces or newlines

**Code changes:**

```cpp
void process_agent_message(const std::string& message) {
    // ... extract fields ...
    
    std::string operation = extract("operation");
    
    // CRITICAL: Check for handshake BEFORE acquiring lock
    if (operation == "handshake") {
        connection_.agent_version = extract("agent_version");
        connection_.hostname = extract("hostname");
        
        // Mark agent as ready AFTER processing handshake
        std::lock_guard<std::mutex> lock(connection_.mutex);
        connection_.agent_ready = true;
        
        // DO NOT queue handshake - it's not a command response
        return;  // <-- THIS IS THE FIX
    }
    
    // Queue response for send_command to pick up
    std::lock_guard<std::mutex> lock(connection_.mutex);
    connection_.response_queue.push(message);
}
```

Also added whitespace trimming in `read_loop()`:
```cpp
// Trim whitespace
size_t start = line.find_first_not_of(" \t\r\n");
size_t end = line.find_last_not_of(" \t\r\n");
if (start == std::string::npos) continue;  // Empty line
line = line.substr(start, end - start + 1);
```

## Expected Behavior After Fix

1. **Agent connects** → socket accepted
2. **Agent sends handshake** → reader thread receives it
3. **Host processes handshake** → sets `agent_ready = true`, does NOT queue it
4. **Response queue is EMPTY** (clean state)
5. **User clicks "Run Assessment"**
6. **Host sends `system-info req-abc123`**
7. **Agent responds** with matching request_id
8. **Reader thread queues the response**
9. **send_command() finds the correct response** (no stale handshake in queue)
10. **System info extraction succeeds** ✓
11. **Assessment proceeds normally** ✓

## Why This Fixes the Timeout

- **Clean response queue**: No stale handshake message blocking the queue
- **Direct response matching**: `send_command()` finds the correct response immediately
- **No discarding**: The actual response isn't thrown away looking for a match
- **Proper synchronization**: Agent is ready AND queue is clean before commands are sent

## Testing

- **Build:** ✓ Successful (after killing running instance)
- **Tests:** ✓ All 3 tests pass
- **Manual testing:** Ready for deployment

## Files Modified

1. `cisscanner.cpp` - Fixed `process_agent_message()` to not queue handshake
2. `cisscanner.cpp` - Added whitespace trimming in `read_loop()`

## Deployment Notes

- **Host:** Rebuild with `cmake --build build` and use the new `cisscanner-scanner.exe`
- **VM:** No changes needed to the agent script
- **Protocol:** No changes - still using protocol version "1"

## Related Commits

- Previous: `d683274` - fix: add detailed error diagnostics
- Previous: `4eb983d` - fix: add agent readiness synchronization
- Previous: `d5250fa` - fix: add request ID matching
- Previous: `f1a076f` - fix: resolve agent race condition
- This fix: (pending commit)

---

**Logged by:** LocalMaxxer  
**Date:** 2026-12-28  
**Status:** ✓ Critical fix applied - ready for testing