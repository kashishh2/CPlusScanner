# CPlusScanner

CPlusScanner is a C++17 desktop security configuration assessment tool in development. Its goal is to evaluate virtual machines against selected Center for Internet Security (CIS) Benchmark controls using read-only, evidence-driven remote collection over SSH.

## Current implementation

The project currently includes:
- A cross-platform SSH controller with public-key-only authentication and strict host-key verification.
- A short-lived target agent supporting protocol-v1 ping and basic system-info operations.
- A native desktop UI built with Dear ImGui and SDL3.
- A GUI connection screen that invokes the existing controller implementation in-process and reports the SSH agent handshake result.
- CIS Assessment and Report UI sections, currently disabled until benchmark-derived rules, remote evidence collection, and result/report models are implemented.

**The GUI does not yet execute CIS controls or generate PDF reports.** The repository's CIS catalogue contains benchmark metadata and official references only; it does not contain detailed CIS recommendation rules or tested collectors. Do not interpret a successful SSH connection as a successful assessment.

## Architecture

1. **Controller/UI:** runs on the operator's host, provides the native UI, invokes the hardened SSH controller, and will orchestrate assessment operations.
2. **Agent:** a short-lived C++ process on the target VM, exposing a narrow, fixed, versioned operation interface.
3. **Assessment engine (next implementation stage):** will evaluate platform-specific read-only evidence against explicitly versioned CIS rules.
4. **Reporting (later stage):** will produce a PDF with control identifiers, outcomes, evidence, and assessment metadata.

## UI technology

- C++17
- Dear ImGui
- SDL3 windowing and SDL renderer backend
- CMake FetchContent for SDL3 and Dear ImGui release tags (GUI build only)
- `CPLUSSCANNER_BUILD_GUI=OFF` for headless agent/controller builds without SDL3 or Dear ImGui

The UI and controller code are built into the CPlusScanner executable. The existing cisscanner-controller CLI remains available for diagnostics and scripted use.

## Build and run

See [DEVELOPMENT.md](DEVELOPMENT.md) for exact prerequisites, configure/build/test/run commands for macOS, Windows, and Debian/Ubuntu Linux.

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
- **Part 2 — Remote system inventory:** request and validate OS/version/architecture details through the controller.
- **Part 3 — Assessment framework:** define versioned rule, evidence, applicability, and outcome models using appropriately licensed CIS material.
- **Part 4 — Platform collectors:** implement and test read-only checks against lab VMs.
- **Part 5 — Reporting:** generate auditable PDF reports from real assessment results.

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
