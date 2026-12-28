# Captain's Log — 2026-12-28: Remove Redundant Files

## Objective
Clean up files and folders that are no longer needed after the unified refactoring.

## Files Removed

| File/Folder | Reason |
|-------------|--------|
| `agent/main.cpp` | Old C++ agent binary source — replaced by `agent/cisscanner-agent.sh` (bash script, no compilation needed) |
| `controller/main.cpp` | Old SSH controller — logic moved into `cisscanner.cpp` |
| `controller/` (folder) | Empty after removing main.cpp |
| `ui/main.cpp` | Old ImGui UI — moved into `cisscanner.cpp` |
| `ui/` (folder) | Empty after removing main.cpp |
| `include/controller_api.hpp` | Declared `run_controller()` — no longer referenced |
| `include/assessment_api.hpp` | Declared `run_assessment()` — now implemented inline in `cisscanner.cpp` |
| `include/protocol.hpp` | JSON escape + protocol constants — was used by old agent/controller, not by new unified code |
| `CONNECTION.md` | Documented old multi-binary SSH connection workflow |
| `DEVELOPMENT.md` | Documented old fragmented build/dev process |
| `TEST_PLAN.md` | Referenced old test structure with controller/agent executables |
| `tests/expect_exit_code.cmake` | Helper script for old controller/agent exit-code tests — removed from CMakeLists |

## Files Kept (still needed)

| File | Reason |
|------|--------|
| `assessment.cpp` | Assessment engine — linked by `cisscanner-scanner` and tests |
| `include/assessment.hpp` | Types and API used by assessment.cpp and cisscanner.cpp |
| `include/input_validation.hpp` | `parse_bounded_decimal()` used by UI input validation |
| `CIS standards/` | Reference documentation (not code, kept for future use) |
| `RULE_PACK_FORMAT.md` | Documents external rule pack format (still supported) |
| `examples/demo-rule-pack.tsv` | Used by assessment test |
| `activity-logs/` | Project history |

## Result
- Project is now clean: one executable source, one agent script, one assessment engine
- No dead code or orphaned headers
- Build still produces the same output