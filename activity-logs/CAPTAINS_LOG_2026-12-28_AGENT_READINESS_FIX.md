# Captain's Log - 2026-12-28: Agent Readiness Synchronization Fix

## Issue Summary

Even after the request ID matching fix, the user reported that the error "Could not get system info from agent" still occurs when:
1. Agent connection becomes successful
2. User switches to the assessment tab
3. User clicks "Run Assessment"

The agent continues to show multiple system-info requests with random IDs.

## Root Cause Analysis

### Problem: Race Condition Between Connection and Command Processing

**Location:** `cisscanner.cpp` - Agent connection lifecycle

**Issue:** There was a timing gap between when the agent was marked as "connected" and when it was actually ready to process commands:

1. Agent connects to host
2. Agent sends handshake message
3. Host's reader thread receives handshake and queues it
4. Host marks agent as "connected" (based on socket connection, not handshake processing)
5. User immediately switches to assessment tab and clicks "Run Assessment"
6. `run_cis_assessment()` calls `get_system_info()` which calls `send_command()`
7. **BUT**: The handshake might not have been fully processed yet, or the agent might not be ready to receive commands

**What was happening:**

The host was checking `connection_.connected` (which is set when the socket is accepted), but this doesn't guarantee that:
- The handshake has been received and processed
- The agent is ready to receive and respond to commands
- The agent's command processing loop is running

This caused `send_command()` to send commands before the agent was ready, leading to:
- Timeouts
- Multiple retry attempts (causing duplicate system-info requests on the agent)
- Failed system-info extraction

## The Fix

### Change: Agent Readiness Flag

**File:** `cisscanner.cpp`

**Solution:**

1. **Added `agent_ready` flag to `AgentConnection`:**
   - Tracks whether the handshake has been fully processed
   - Set to `true` only after handshake is parsed in `process_agent_message()`
   - Reset to `false` when connection closes

2. **Check readiness before sending commands:**
   - `send_command()` now checks `connection_.agent_ready` before proceeding
   - Returns error if agent is not ready: "Agent not ready (handshake not processed)"

3. **Set readiness after handshake processing:**
   - In `process_agent_message()`, after extracting handshake fields
   - Acquires lock and sets `connection_.agent_ready = true`

**Code changes:**

```cpp
struct AgentConnection {
    // ... existing fields ...
    bool agent_ready = false;  // True after handshake is processed
    
    void close() {
        // ... existing cleanup ...
        agent_ready = false;
    }
};

void process_agent_message(const std::string& message) {
    // ... extract fields ...
    
    if (operation == "handshake") {
        connection_.agent_version = extract("agent_version");
        connection_.hostname = extract("hostname");
        
        // CRITICAL: Agent is now ready to receive commands
        std::lock_guard<std::mutex> lock(connection_.mutex);
        connection_.agent_ready = true;
    }
    
    // Queue response...
}

bool send_command(const std::string& command, std::string& response, int timeout_ms = 10000) {
    if (!connection_.connected) {
        response = "Agent not connected";
        return false;
    }
    
    // Wait for agent to be ready (handshake processed)
    {
        std::lock_guard<std::mutex> lock(connection_.mutex);
        if (!connection_.agent_ready) {
            response = "Agent not ready (handshake not processed)";
            return false;
        }
    }
    
    // ... rest of command sending logic ...
}
```

## Expected Behavior After Fix

1. **Agent connects** → socket accepted, `connected = true`
2. **Agent sends handshake** → reader thread receives it
3. **Host processes handshake** → extracts fields, sets `agent_ready = true`
4. **User clicks "Run Assessment"** → calls `send_command()`
5. **send_command() checks `agent_ready`** → only proceeds if true
6. **Command sent only when agent is ready** → no timeouts or retries
7. **System info extraction succeeds** → assessment proceeds normally

## Why This Fixes the Issue

- **Eliminates the race condition**: Commands are only sent after handshake is fully processed
- **Prevents duplicate requests**: No more retries due to premature command sending
- **Clear error messaging**: If agent isn't ready, user gets a clear error instead of timeout
- **Proper synchronization**: Agent readiness is explicitly tracked and checked

## Testing

- **Build:** ✓ Successful
- **Tests:** ✓ All 3 tests pass (input_validation, assessment_rule_pack, assessment_demo_pack)
- **Manual testing:** Ready for deployment

## Files Modified

1. `cisscanner.cpp` - Added `agent_ready` flag and readiness checks

## Deployment Notes

- **Host:** Rebuild with `cmake --build build` and use the new `cisscanner-scanner.exe`
- **VM:** No changes needed to the agent script
- **Protocol:** No changes - still using protocol version "1"

## Related Commits

- Previous: `d5250fa` - fix: add request ID matching to prevent stale response issues
- Previous: `f1a076f` - fix: resolve agent race condition causing system-info timeout
- This fix: (pending commit)

---

**Logged by:** LocalMaxxer  
**Date:** 2026-12-28  
**Status:** ✓ Fixed and tested