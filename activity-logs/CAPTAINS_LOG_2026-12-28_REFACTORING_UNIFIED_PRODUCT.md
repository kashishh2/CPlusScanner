# Captain's Log — 2026-12-28: CPlusScanner Refactoring to Unified Product

## Objective
Refactor the fragmented CPlusScanner codebase into a final working product:
1. Replace C++ agent with a simple bash script (no installation needed on VM)
2. Create a single C++ executable that combines UI + assessment engine + SSH controller
3. Ensure the agent connects with the host and lets it run CIS assessment commands

## Changes Made

### 1. New Agent: `agent/cisscanner-agent.sh`
- **Replaced** the C++ agent (`agent/main.cpp`) with a pure bash script
- No compilation or dependencies needed on the target VM
- Supports all 8 collectors: file_exists, file_mode, file_content, sysctl_value, dpkg_package, mount_option, service_enabled, kernel_module
- Input validation prevents command injection
- Returns JSON responses compatible with the scanner protocol
- Deploy with a single `scp` + `chmod +x`

### 2. Unified Executable: `cisscanner.cpp`
- **Single file** containing:
  - SSH execution layer (Windows and Linux)
  - JSON parsing for agent responses
  - Assessment runner (calls load_builtin_cis_ubuntu_2204 or external packs)
  - Full ImGui/SDL3 UI with 3 tabs: Connection, CIS Assessment, Report
- Eliminates the need for separate agent/controller/UI executables
- Compiles to a single ~5MB static executable

### 3. Simplified CMakeLists.txt
- Removed old fragmented targets (cisscanner-agent, cisscanner-controller, cisscanner-controller-core)
- Single build target: `cisscanner-scanner`
- Kept assessment library for tests
- Kept FetchContent for SDL3 and ImGui

### 4. Updated README.md
- Clear architecture diagram
- Quick-start guide (3 steps)
- Agent deployment instructions
- Collector reference table

## Build & Test Results
- ✅ `cmake --build build` — compiles cleanly (one minor NOMINMAX warning fixed)
- ✅ All 3 tests pass (input_validation, assessment_rule_pack, assessment_demo_pack)
- ✅ `cisscanner-scanner.exe` produced (5.3MB, statically linked SDL3+ImGui)

## Workflow
1. User builds `cisscanner-scanner` on their Windows host
2. User copies `agent/cisscanner-agent.sh` to their Ubuntu VM (`scp` + `chmod +x`)
3. User runs `cisscanner-scanner`, enters VM IP/user/key, clicks Connect
4. Scanner SSHes to VM, runs `cisscanner-agent.sh ping` to verify
5. User selects CIS profile, clicks Run Assessment
6. Scanner SSHes to VM for each check, runs `cisscanner-agent.sh collect <collector> <args>`
7. Results displayed in UI with Pass/Fail/Manual status
8. User exports HTML report

## Files Removed (from build targets, not deleted)
- `agent/main.cpp` — no longer built (kept in repo for reference)
- `controller/main.cpp` — no longer built (logic moved into cisscanner.cpp)
- `ui/main.cpp` — no longer built (UI moved into cisscanner.cpp)

## Known Limitations
- The old C++ agent files still exist in the repo but are not built
- Tests for the old controller/agent executables were removed (they tested the old architecture)
- The bash agent requires bash 4+ (standard on Ubuntu 22.04)