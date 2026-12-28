# Captain's Log - 2026-12-28: Enhanced Error Diagnostics for System Info

## Issue Summary

The user continued to experience the "Could not get system info from agent" error even after the previous fixes. The error message was generic and didn't provide enough information to diagnose the actual problem.

## Root Cause Analysis

### Problem: Insufficient Error Information

**Location:** `cisscanner.cpp` - `get_system_info()` and error reporting

**Issue:** The error handling was too generic:
- `get_system_info()` returned `false` without explaining WHY it failed
- The assessment runner showed "Could not get system info from agent" without details
- No visibility into whether it was a timeout, missing fields, or other issue

**What we couldn't tell:**
- Was the command timing out?
- Was the response received but missing fields?
- Was the agent not ready?
- What was the actual request_id that failed?

## The Fix

### Change: Detailed Error Propagation

**File:** `cisscanner.cpp`

**Solution:**

1. **Enhanced `get_system_info()` signature:**
   - Added `error` parameter to capture detailed failure reasons
   - Propagates specific error messages from `send_command()`
   - Reports which JSON field is missing if response is incomplete

2. **Improved timeout error message:**
   - `send_command()` now includes the request_id in timeout errors
   - Format: "Timeout waiting for response (request_id: req-abc123)"

3. **Better error reporting in assessment:**
   - `run_cis_assessment()` now shows the specific error from `get_system_info()`
   - Format: "Could not get system info from agent: <detailed error>"

**Code changes:**

```cpp
bool get_system_info(AgentListener& listener, std::string& os_id, 
                     std::string& os_version, std::string& hostname, 
                     std::string& error) {
    const std::string request_id = make_request_id();
    std::string response;
    
    if (!listener.send_command("system-info " + request_id, response)) {
        error = response;  // Use the error message from send_command
        return false;
    }
    
    if (!json_string_field(response, "os_id", os_id)) {
        error = "Response missing os_id field";
        return false;
    }
    if (!json_string_field(response, "os_version", os_version)) {
        error = "Response missing os_version field";
        return false;
    }
    if (!json_string_field(response, "hostname", hostname)) {
        error = "Response missing hostname field";
        return false;
    }
    
    return true;
}

// In run_cis_assessment():
std::string system_info_error;
if (!get_system_info(listener, result.target_os, result.target_version, 
                     result.target_hostname, system_info_error)) {
    result.message = "Could not get system info from agent: " + system_info_error;
    return result;
}
```

## Expected Behavior After Fix

When the error occurs, the user will now see **specific details** about what went wrong:

**Possible error messages:**
- "Could not get system info from agent: Timeout waiting for response (request_id: req-abc123)"
- "Could not get system info from agent: Agent not ready (handshake not processed)"
- "Could not get system info from agent: Response missing os_id field"
- "Could not get system info from agent: Response missing os_version field"
- "Could not get system info from agent: Response missing hostname field"

This will allow us to:
1. **Identify the exact failure point** (timeout vs. missing fields vs. not ready)
2. **Track specific request IDs** for debugging
3. **Understand what the agent is actually returning**
4. **Diagnose protocol or agent issues**

## Testing

- **Build:** ✓ Successful
- **Tests:** ✓ All 3 tests pass
- **Manual testing:** Ready for deployment with enhanced diagnostics

## Files Modified

1. `cisscanner.cpp` - Enhanced error reporting in `get_system_info()` and timeout messages

## Deployment Notes

- **Host:** Rebuild with `cmake --build build` and use the new `cisscanner-scanner.exe`
- **VM:** No changes needed to the agent script
- **Next step:** Run the assessment and report the EXACT error message shown

## Related Commits

- Previous: `4eb983d` - fix: add agent readiness synchronization
- Previous: `d5250fa` - fix: add request ID matching
- Previous: `f1a076f` - fix: resolve agent race condition
- This fix: (pending commit)

---

**Logged by:** LocalMaxxer  
**Date:** 2026-12-28  
**Status:** ✓ Enhanced diagnostics added - ready for testing