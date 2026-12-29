# Debug Logging to File - Updated
**Date:** 2026-12-29  
**Commit:** 7633d5d

## What Changed

Debug output is now **stored in a file** instead of just going to console:

- **Log file:** `cisscanner-debug.log` (created in the same directory as the executable)
- **Location:** `C:\Users\Admin\Documents\projects\CPlusScanner\cisscanner-debug.log`
- **Format:** Same as console output, but persisted to file

## How to Use

1. **Run the scanner normally** (from GUI or command line):
   ```powershell
   cd C:\Users\Admin\Documents\projects\CPlusScanner
   .\build\cisscanner-scanner.exe
   ```

2. **Start the agent on the VM** (version 0.6.0):
   ```bash
   ./cisscanner-agent.sh <host_ip>
   ```

3. **Click "Run Assessment"** in the UI

4. **After the test, check the log file:**
   ```powershell
   Get-Content cisscanner-debug.log
   ```
   
   Or open it in any text editor:
   ```powershell
   notepad cisscanner-debug.log
   ```

## What the Log Contains

The log file will contain all debug messages:

```
=== CPlusScanner Debug Log ===
Started: Dec 29 2026 14:30:00
================================

[SCANNER] Application starting...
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

## Benefits

1. **Persistent:** Log survives after the application closes
2. **Easy to share:** Just send the log file
3. **Complete history:** All debug messages are captured
4. **No console needed:** Can run from GUI without seeing console

## Testing Steps

1. Run the scanner
2. Connect the agent
3. Run assessment
4. **Share the contents of `cisscanner-debug.log`**

The log file will show exactly where the breakdown is occurring, allowing us to identify and fix the root cause.

## Log File Location

The log file is created in the **current working directory** when the scanner runs. If you run the scanner from:
- `C:\Users\Admin\Documents\projects\CPlusScanner\` → log is at `C:\Users\Admin\Documents\projects\CPlusScanner\cisscanner-debug.log`
- Any other directory → log is in that directory

Make sure to check the correct location when reviewing the log.