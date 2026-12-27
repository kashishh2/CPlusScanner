# CPlusScanner

CPlusScanner is a C++17 desktop security configuration assessment tool in development. Its goal is to evaluate virtual machines against selected Center for Internet Security (CIS) Benchmark controls using read-only, evidence-driven remote collection over SSH.

## Current implementation

The project currently includes:
- A cross-platform SSH controller with public-key-only authentication and strict host-key verification.
- A short-lived target agent supporting ping, system inventory, and fixed read-only Linux evidence collectors.
- A native desktop UI built with Dear ImGui and SDL3.
- A GUI connection screen and an external rule-pack assessment flow that uses the same SSH security policy.
- Assessment results with Pass, Fail, Manual, Not evaluated, and Error outcomes, plus standalone HTML report export.

**No CIS recommendation text or CIS-derived rule pack is bundled.** The assessment engine loads an operator-supplied local TSV rule pack and provides a small fixed set of read-only Linux collectors. It requires an exact target OS/version match. The UI lists the Ubuntu 22.04 CIS benchmark metadata option and four profiles, but an external pack is required to run checks. A connection success only confirms the SSH agent ping; a completed rule-pack assessment is not CIS certification.

## Architecture

1. **Controller/UI:** runs on the operator's host, provides the native UI, and orchestrates assessment operations through the hardened SSH path.
2. **Agent:** a short-lived C++ process on the target VM, exposing a narrow, fixed, versioned operation interface.
3. **Assessment engine:** loads an external, versioned rule pack, invokes allowlisted read-only collectors, and records evidence and outcomes.
4. **Reporting:** saves assessment metadata, outcomes, and collected evidence as an HTML report.

## UI technology

- C++17
- Dear ImGui
- SDL3 windowing and SDL renderer backend
- CMake FetchContent for SDL3 and Dear ImGui release tags (GUI build only)
- `CPLUSSCANNER_BUILD_GUI=OFF` for headless agent/controller builds without SDL3 or Dear ImGui

The UI and controller code are built into the CPlusScanner executable. The existing cisscanner-controller CLI remains available for diagnostics and scripted use.

## Build and run

See [DEVELOPMENT.md](DEVELOPMENT.md) for exact prerequisites, configure/build/test/run commands for macOS, Windows, and Debian/Ubuntu Linux. See [RULE_PACK_FORMAT.md](RULE_PACK_FORMAT.md) for the external rules format and supported collectors.

For target VM and SSH key setup, see [CONNECTION.md](CONNECTION.md).

## Security principles

- **Read-only first:** no automatic hardening or remediation.
- **Least privilege:** use a dedicated account and grant only permissions required by future checks.
- **Strong SSH identity:** use public-key authentication and verify host keys; do not silently trust unknown hosts.
- **Narrow interface:** expose fixed, versioned agent operations rather than arbitrary remote shell execution.
- **Evidence-driven outcomes:** missing evidence must never be treated as a pass.
- **Benchmark provenance:** every rule must reference benchmark version, recommendation identifier, profile/applicability, evidence, and review date.
- **Honest coverage:** unimplemented controls must be marked unavailable/not evaluated, never represented as compliant.

## Benchmark catalogue

Benchmark metadata and official CIS references are maintained under [CIS standards](CIS%20standards/README.md). The catalogue is not a copy of CIS Benchmark publications. Future benchmark-derived rules must comply with applicable CIS licensing and attribution requirements.

## Roadmap

- **Part 0 — Scope and benchmark catalogue:** documented.
- **Part 1 — SSH connection foundation:** CLI controller and agent implemented; native UI connection screen added. Real end-to-end SSH testing against provisioned VMs remains outstanding unless separately recorded.
- **Part 2 — Remote system inventory:** implemented for OS ID/version and host details.
- **Part 3 — Generic assessment framework:** implemented for external, versioned rule packs and explicit profiles.
- **Part 4 — Platform collectors:** initial read-only Linux collectors implemented; broader coverage and real-VM validation remain.
- **Part 5 — Reporting:** HTML report export implemented; PDF export remains future work.

## Repository layout

~~~text
agent/                 Target-side agent source
controller/            Host-side SSH controller source
include/               Shared protocol and controller API headers
ui/                    Dear ImGui + SDL3 desktop UI
CIS standards/         Benchmark metadata and official references
activity-logs/         Timestamped Captain's Logs and session handoffs
CMakeLists.txt         Cross-platform C++17 build configuration
DEVELOPMENT.md         Native UI build and run instructions
CONNECTION.md          SSH host and target setup guide
~~~
