# CPlusScanner — Manual Dry-Run Test Plan

**Purpose:** review and execute the desktop UI, SSH, and external rule-pack assessment foundation.

## Scope

The app can run operator-supplied rule packs through fixed read-only Linux collectors. It does not bundle CIS recommendations or CIS-derived rules. A rule pack must match the target OS/version exactly. HTML reports are supported; PDF reports are not.

## A. Static review and build

| ID | Test | Expected result |
|---|---|---|
| S-01 | Configure CMake on Windows, macOS and Ubuntu | SDL3 and Dear ImGui dependencies resolve; all targets generate. |
| S-02 | Compile all targets | Agent, CLI controller, controller core, ImGui backends and GUI compile. |
| S-03 | Confirm C++ standard | All project targets compile as C++17. |
| S-04 | Inspect controller-core build | GUI links the same controller logic; CLI entry point is excluded from controller-core. |
| S-05 | Confirm dependency pinning | SDL3 and Dear ImGui use fixed release tags. |
| S-06 | Verify ImGui backends | SDL3 platform and SDL_Renderer3 backend APIs match the pinned ImGui version. |
| S-07 | Review CI platform prerequisites | Ubuntu runner installs SDL3 X11/Wayland development dependencies before CMake configure. |
| S-08 | Review SDL3 initialization | GUI uses SDL3-supported initialization flags; do not use removed SDL2-era flags. |
| S-09 | Configure headless agent/controller build with `-DCPLUSSCANNER_BUILD_GUI=OFF` | CMake does not fetch or configure SDL3/ImGui; agent and controller targets remain available. |
| S-10 | Inspect SSH client configuration isolation | Controller uses `-F none` so user SSH config cannot inject ProxyCommand, LocalCommand or unexpected host aliases. |

## B. Input validation

| ID | Input | Expected result |
|---|---|---|
| I-01 | Empty host, username or key path | Reject before starting SSH. |
| I-02 | Port 22 | Accept. |
| I-03 | Port 1 and 65535 | Accept. |
| I-04 | Port 0 or 65536 | Reject. |
| I-05 | Timeout 1 and 300 | Accept. |
| I-06 | Timeout 0 or 301 | Reject. |
| I-07 | Port "22x", "+22", "-1", whitespace or oversized integer | Reject; no partial parse or overflow. |
| I-10 | CLI timeout 301 or malformed port "22x" | Reject with exit code 2 before SSH starts. |
| I-11 | Duplicate host option or duplicate agent operation/request ID | Reject with exit code 2; do not silently accept the last value. |
| I-08 | No known_hosts override | Use OpenSSH default known_hosts. |
| I-09 | Explicit known_hosts path | Pass the supplied path to controller. |

## C. UI lifecycle and responsiveness

| ID | Scenario | Expected result |
|---|---|---|
| U-01 | Launch application | One native CPlusScanner window opens. |
| U-02 | Switch tabs | All three tabs render; connection form values persist. |
| U-03 | Connect to slow/unreachable host | UI remains responsive and shows CONNECTING. |
| U-04 | Click Connect repeatedly while active | Further attempts are disabled until completion. |
| U-05 | Connection worker throws or cannot start | UI reports failure instead of terminating due to an uncaught exception. |
| U-06 | Close while connection is active | Shutdown waits for bounded SSH operation; assess whether the delay is acceptable. |
| U-07 | Backend initialization fails | Any already-initialized backend and SDL resources are shut down cleanly. |
| U-08 | Launch on a high-DPI display and resize the window | Text, controls, and pointer hit targets stay aligned and readable; all connection fields accept keyboard input. |
| U-09 | Open CIS Assessment | Ubuntu 22.04 metadata option and all four server/workstation profiles are visible; external rule pack path is required. |
| U-10 | Run with no pack or no connection | Scan does not start; the UI shows an actionable message. |
| U-11 | Run with a pack for another OS version | No collector runs; findings are Not evaluated with an exact version mismatch. |
| U-12 | Run a matching external rule pack | UI shows captured scalar evidence and distinct Pass, Fail, Manual, Not evaluated, and Error outcomes. |
| U-13 | Export a completed assessment | HTML report contains pack metadata, target details, outcomes, and escaped evidence. |

## D. SSH and protocol

Only test against VMs you own or are authorized to assess. Verify host-key fingerprints through a trusted channel before first connection.

| ID | Scenario | Expected result |
|---|---|---|
| C-01 | Valid host, user, key, trusted host key and installed agent | CONNECTED; protocol-v1 ping succeeds. |
| C-02 | Unknown host key | Fail closed; no automatic acceptance. |
| C-03 | Changed/mismatched host key | Fail closed. |
| C-04 | Wrong private key | Fail; no password fallback. |
| C-05 | SSH server unreachable | Bounded failure; UI remains responsive. |
| C-06 | Agent missing from remote PATH | Failure with actionable diagnostic. |
| C-07 | Agent returns wrong protocol/version/request ID | Controller rejects response. |
| C-08 | Agent emits extra stdout text | Exact response validation rejects it. |
| C-09 | Agent response exceeds 64 KiB | Controller rejects it. |
| C-10 | SSH process exceeds timeout | Process is terminated and failure returned. |
| C-11 | Host/user begins with '-' or contains unsupported characters | Reject before SSH invocation. |
| C-12 | Key path contains spaces or Unicode | Path is passed as one argument and works when file exists. |

## E. Assessment/report safety gates

| ID | Test | Expected result |
|---|---|---|
| A-01 | Use the generic demo pack | Report identifies it as a local demo, not a CIS assessment. |
| A-02 | Rule pack requests an unknown collector or shell operation | Reject the pack before SSH starts. |
| A-03 | Automated collector fails | Record Error; do not infer Pass. |
| A-04 | Rule is marked manual | Record Manual and do not run a collector. |
| A-05 | Target version does not match pack metadata | Mark findings Not evaluated and run no check. |
| A-06 | Export report containing markup in rule title/evidence | Escape HTML content; do not execute embedded markup. |

## F. Security regression checks

- Strict host-key checking remains enabled.
- SSH user/system configuration files are disabled for the controller invocation (`-F none`); connection inputs are explicit.
- Password and keyboard-interactive authentication remain disabled.
- No agent forwarding, port forwarding, TTY or SSH multiplexing is enabled.
- The controller uses a fixed agent operation, not user-supplied remote shell text.
- Rule packs can select only fixed collectors and validated scalar arguments; arbitrary shell commands are rejected.
- The target agent remains read-only and does not modify system configuration.
- Private key contents are never read into the UI or logged.
- Missing or unsupported evidence cannot be reported as compliant.

## Automated coverage

CTest includes agent ping, agent system-info, agent invalid-argument rejection, controller missing-argument rejection, controller invalid-port rejection, controller option-like-host rejection, strict decimal input validation, and assessment rule-pack/report checks.

Automated checks also cover duplicate agent operations/request IDs, malformed CLI port, out-of-range timeout, and duplicate controller host options. Automated checks do not replace the real-VM SSH cases in section D.
