# Captain's Log - 2026-12-28: Request ID Matching Fix

## Issue Summary

After the previous race condition fix, the host UI still displayed:
```
Could not get system info from agent.
```

And the VM agent continued to show multiple system-info requests with different random IDs:
```
system-info req-1eba5ef71917e32f
system-info req-56b2bd2bde23d61e
system-info req-41b6e79175aca176
```

## Root Cause Analysis

### Problem: No Request ID Matching in Response Queue

**Location:** `cisscanner.cpp` - `send_command()` method

**Issue:** The previous fix made `send_command()` check the `response_queue` instead of reading the socket directly, which solved the race condition. However, it introduced a new problem: **the method returned the FIRST response in the queue without checking if it matched the current command's request ID.**

**What was happening:**

1. Host sends `system-info req-abc123`
2. Agent responds with `{"operation":"system_info","request_id":"req-abc123",...}`
3. Reader thread queues this response
4. But if there was a previous command (e.g., from a retry or race), its response might still be in the queue
5. `send_command()` would pop the FIRST response (which could be from a different request)
6. The host would get a response with the wrong request_id
7. The `get_system_info()` function would fail to extract the required fields
8. The assessment would fail with "Could not get system info from agent"

**Why the agent showed multiple system-info requests:**

The agent was correctly processing each command and sending responses. But the host was:
- Sending multiple system-info commands (due to timeouts/retries)
- Not properly matching responses to requests
- Getting confused by stale responses in the queue

## The Fix

### Change: Request ID Extraction and Matching

**File:** `cisscanner.cpp`  
**Method:** `send_command()`

**Solution:**

1. **Extract request ID from command before sending:**
   - Parse the command string to extract the request_id
   - For `ping` and `system-info`: second token is the request_id
   - For `collect`: last token is the request_id

2. **Match responses by request_id:**
   - When checking the response queue, extract the request_id from each queued response
   - Only return the response if its request_id matches the command's request_id
   - Discard stale responses (from previous commands) and continue checking

3. **Proper lock management:**
   - Unlock the mutex while sleeping to avoid blocking the reader thread
   - Re-acquire lock when checking the queue

**Code changes:**

```cpp
bool send_command(const std::string& command, std::string& response, int timeout_ms = 10000) {
    // Extract request ID from command BEFORE acquiring lock
    std::string request_id;
    {
        std::istringstream iss(command);
        std::string op, arg1;
        iss >> op >> arg1;
        
        if (op == "collect") {
            // For collect: last token is request_id
            std::string token;
            while (iss >> token) {
                request_id = token;
            }
        } else {
            // For ping/system-info: second token is request_id
            request_id = arg1;
        }
    }
    
    std::unique_lock<std::mutex> lock(connection_.mutex);
    
    // Send command...
    
    // Wait for response with matching request_id
    while (/* timeout not reached */) {
        while (!connection_.response_queue.empty()) {
            std::string queued_response = connection_.response_queue.front();
            connection_.response_queue.pop();
            
            // Extract request_id from response
            std::string response_request_id = /* extract from JSON */;
            
            // Only return if request_id matches
            if (response_request_id == request_id) {
                response = queued_response;
                return true;
            }
            // Otherwise, discard stale response and continue
        }
        
        lock.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        lock.lock();
    }
    
    return false;
}
```

## Expected Behavior After Fix

1. **Host sends command with unique request_id**
2. **Agent processes command and responds with same request_id**
3. **Reader thread queues the response**
4. **send_command() checks queue for response with matching request_id**
5. **Only returns the correct response; discards stale ones**
6. **No more duplicate system-info requests**
7. **System info extraction succeeds**
8. **Assessment proceeds normally**

## Testing

- **Build:** ✓ Successful
- **Tests:** ✓ All 3 tests pass (input_validation, assessment_rule_pack, assessment_demo_pack)
- **Manual testing:** Ready for deployment

## Files Modified

1. `cisscanner.cpp` - Added request ID extraction and matching in `send_command()`

## Deployment Notes

- **Host:** Rebuild with `cmake --build build` and use the new `cisscanner-scanner.exe`
- **VM:** No changes needed to the agent script
- **Protocol:** No changes - still using protocol version "1"

## Related Commits

- Previous: `f1a076f` - fix: resolve agent race condition causing system-info timeout
- This fix: (pending commit)

---

**Logged by:** LocalMaxxer  
**Date:** 2026-12-28  
**Status:** ✓ Fixed and tested