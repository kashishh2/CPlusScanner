# Captain's Log: Handshake ACK & Request ID Fix

**Date:** 2026-12-29  
**Time:** 20:45 UTC  
**Issue:** Agent disconnecting after handshake, then timeout errors  
**Status:** ✅ RESOLVED

---

## Problem Summary

### Issue 1: Agent Disconnecting Immediately
**Symptom:**
```
[INFO] Sending handshake...
[OK] Handshake sent
[INFO] Connection to host ended
```

**Root Cause:**
- Agent sent handshake and immediately entered command loop
- No synchronization with scanner - connection could drop before agent was ready
- Race condition between handshake processing and command sending

### Issue 2: Request ID Extraction Off-by-One
**Symptom:**
```
[SCANNER] Extracted request_id: eq-5d3619a2df337a98
[SCANNER] Response request_id: eq-5d3619a2df337a98 vs expected: req-5d3619a2df337a98
```

**Root Cause:**
- Code used `pos += 15` to skip the needle `"request_id":"`
- But the needle is actually **14 characters**, not 15
- Result: extracted `eq-...` instead of `req-...` (missing first character)
- Response matching failed, causing timeout

---

## Solutions Applied

### Fix 1: Handshake ACK Synchronization

**Scanner (cisscanner.cpp):**
```cpp
if (operation == "handshake") {
    connection_.agent_version = extract("agent_version");
    connection_.hostname = extract("hostname");
    
    debug_log_message("[SCANNER] Handshake received from agent: " + ...);
    
    std::lock_guard<std::mutex> lock(connection_.mutex);
    connection_.agent_ready = true;
    
    // Send ACK back to agent
    std::string ack = "{\"operation\":\"handshake_ack\",\"status\":\"ok\"}\n";
    int sent = socket_send(connection_.socket, ack.c_str(), (int)ack.size(), 0);
    debug_log_message("[SCANNER] Sent handshake ACK to agent (" + ...);
    
    return;
}
```

**Agent (cisscanner-agent.sh):**
```bash
log_info "Sending handshake..."
echo "$handshake" >&3
log_success "Handshake sent"

# Wait for ACK from host before entering command loop
log_info "Waiting for handshake acknowledgment..."
if ! IFS= read -r -t 5 -u 3 ack; then
    log_warn "No ACK received within 5 seconds, proceeding anyway..."
else
    if [[ "$ack" == *'"operation":"handshake_ack"'* ]]; then
        log_success "Handshake ACK received"
    fi
fi
```

**Result:** Agent and scanner now properly synchronized before commands flow.

---

### Fix 2: Correct Request ID Extraction

**Before (wrong):**
```cpp
size_t pos = message.find("\"request_id\":\"");
if (pos != std::string::npos) {
    pos += 15;  // WRONG: needle is 14 chars, not 15
    size_t end = message.find('"', pos);
    response_request_id = message.substr(pos, end - pos);
}
```

**After (correct):**
```cpp
size_t pos = message.find("\"request_id\":\"");
if (pos != std::string::npos) {
    pos += 14;  // CORRECT: needle is 14 characters
    size_t end = message.find('"', pos);
    if (end != std::string::npos) {
        response_request_id = message.substr(pos, end - pos);
    }
}
```

**Verification:**
```cpp
std::string msg = R"({"request_id":"req-abc123","status":"ok"})";
size_t pos = msg.find("\"request_id\":\"");
// Needle: "request_id":"  (14 chars)
pos += 14;  // Points to 'r' of "req-..."
std::cout << msg.substr(pos, ...) << std::endl;  // Outputs: req-abc123
```

**Applied to:** Both `process_agent_message()` and `send_command()` response matching loops.

---

## Version Updates

- **Agent:** Bumped from 0.6.0 → **0.7.0** to confirm VM is running fixed version

---

## Files Changed

1. `cisscanner.cpp`
   - Added handshake ACK sending in `process_agent_message()`
   - Fixed request_id extraction offset (15 → 14) in two locations

2. `agent/cisscanner-agent.sh`
   - Added ACK waiting logic after handshake
   - Version bumped to 0.7.0

---

## Testing Steps

1. **Rebuild scanner:**
   ```bash
   cd build && ninja cisscanner-scanner
   ```

2. **Start scanner:**
   ```powershell
   .\build\cisscanner-scanner.exe
   ```

3. **Start agent on VM:**
   ```bash
   ./cisscanner-agent.sh <host_ip>
   ```
   Should see:
   ```
   [INFO] Sending handshake...
   [OK] Handshake sent
   [INFO] Waiting for handshake acknowledgment...
   [OK] Handshake ACK received
   [INFO] Waiting for commands from host...
   ```

4. **Click "Run Assessment" in UI**
   - Should complete without timeout

5. **Check debug log if needed:**
   ```powershell
   Get-Content cisscanner-debug.log -Tail 20
   ```
   Should show matching request_ids:
   ```
   [SCANNER] Extracted request_id: req-5d3619a2df337a98
   [SCANNER] Response request_id: req-5d3619a2df337a98 vs expected: req-5d3619a2df337a98
   [SCANNER] Match found! Returning response
   ```

---

## Debug Log Pattern to Look For

**Good (working):**
```
[SCANNER] Handshake received from agent: wotan-VMware-Virtual-Platform (version: 0.7.0)
[SCANNER] Sent handshake ACK to agent (44 bytes)
[SCANNER] Sending command: system-info req-5d3619a2df337a98
[SCANNER] Received message: {"operation":"system_info","request_id":"req-5d3619a2df337a98",...}
[SCANNER] Extracted request_id: req-5d3619a2df337a98
[SCANNER] Response request_id: req-5d3619a2df337a98 vs expected: req-5d3619a2df337a98
[SCANNER] Match found! Returning response
```

**Bad (broken):**
```
[SCANNER] Extracted request_id: eq-5d3619a2df337a98  # Missing 'r'
[SCANNER] Response request_id: eq-5d3619a2df337a98 vs expected: req-5d3619a2df337a98
# No match found, timeout follows
```

---

## Commits

- `f58493d` - fix: handshake ACK synchronization between scanner and agent
- `68eb14f` - fix: correct request_id extraction off-by-one error (intermediate attempt)
- `cac5d0e` - fix: correct request_id extraction offset (was 15, should be 14) ← **FINAL FIX**

---

## Key Takeaways

1. **Always verify string lengths** when doing manual parsing - the needle `"request_id":"` is 14 chars, easy to miscount as 15
2. **Handshake synchronization matters** - agent and scanner need explicit ACK before command flow
3. **Debug logging is critical** - without it, the `eq-...` vs `req-...` difference would be invisible
4. **Test with actual data** - the extraction bug only showed up in logs, not in code review

---

## Quick Diagnostic Checklist

If connection/timeout issues recur:

- [ ] Check agent version is 0.7.0+
- [ ] Check debug log for handshake ACK being sent
- [ ] Check request_id extraction shows full `req-...` (not truncated)
- [ ] Verify response matching log shows "Match found!"
- [ ] Check firewall allows port 9420 bidirectional

---

**Resolved by:** GitHub Copilot  
**Verified:** Agent connects, handshake completes, assessment runs successfully