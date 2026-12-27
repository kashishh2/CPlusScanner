# CPlusScanner — Captain's Log / GUI Foundation

**Last updated:** 2026-12-27 (IST)  
**Repository:** https://github.com/kashishh2/CPlusScanner  
**Branch:** main  
**Milestone:** Native UI foundation and GUI-driven SSH connection  
**Next milestone:** Remote system inventory, then CIS rule/evidence model

## 1. User-approved UI stack

The project owner approved:
- C++17
- Dear ImGui for UI widgets and layout
- SDL3 for window creation, events, and rendering

Do not switch to Qt, Electron, a browser UI, or a separate UI program without discussing it first. The UI and controller are built into the CPlusScanner executable. SDL3 and Dear ImGui source are retrieved by CMake FetchContent and compiled into the project.

## 2. What this milestone adds

- Native CPlusScanner desktop window with Connection, CIS Assessment, and Report tabs.
- Connection fields: target host/IP, SSH username, private-key path, SSH port, timeout, and optional known_hosts path.
- Connection is asynchronous so SSH work does not block the UI render loop.
- GUI calls the existing run_controller implementation in-process through include/controller_api.hpp; it does not duplicate SSH policy or launch a second controller executable.
- Existing SSH security controls remain in force: BatchMode, public-key-only authentication, StrictHostKeyChecking=yes, no password/keyboard-interactive auth, no forwarding, no multiplexing, and bounded process timeout/response.
- Existing cisscanner-controller CLI remains available.
- Added DEVELOPMENT.md with macOS, Windows, and Debian/Ubuntu prerequisite, configure, build, test, and run commands.

## 3. Important scope boundary — no CIS checks yet

The UI currently shows the CIS Assessment and Report areas, but scan and PDF actions are intentionally disabled.

Reason:
- The repository currently has CIS benchmark catalogue metadata and official links only.
- It does not have the detailed licensed recommendation text, authored rule definitions, platform collectors, or tested expected conditions.
- The current remote agent supports ping and basic system-info; the controller only performs the ping handshake.
- There is no evidence schema or assessment result store yet.

Do not invent CIS controls, return fake YES/NO results, or claim a scan ran. A successful GUI connection means only that SSH and the agent protocol-v1 ping succeeded.

Before implementing real CIS assessment, the project owner must identify the initial benchmark/profile and provide access to appropriate licensed benchmark material or author approved rule definitions. Preserve benchmark version, recommendation ID, profile, evidence, evaluation method, and provenance. Missing evidence must never be treated as Pass.

PDF reporting should follow only after the assessment result and evidence models exist. The report must distinguish Pass, Fail, Manual, Not Applicable, and Error/Not Evaluated.

## 4. Current source changes

- CMakeLists.txt: C++17 project, pinned SDL3 and Dear ImGui FetchContent dependencies, ImGui SDL3/SDL renderer backends, existing agent and CLI targets, controller core library, and GUI executable cisscanner.
- controller/main.cpp: CLI entry point can be suppressed with CPLUSSCANNER_NO_MAIN so the same hardened controller implementation can be linked into the GUI.
- include/controller_api.hpp: exposes the narrow run_controller(argc, argv) entry point.
- ui/main.cpp: native window, connection form, asynchronous SSH ping, assessment/report placeholders with unsafe/fake actions disabled.
- DEVELOPMENT.md: platform-specific development setup and commands.
- README.md: reflects current UI and implementation limits.

## 5. Build and run commands

### macOS

Prerequisites:
~~~bash
xcode-select --install
brew install cmake git
~~~

Build/test/run:
~~~bash
git clone https://github.com/kashishh2/CPlusScanner.git
cd CPlusScanner
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
./build/cisscanner
~~~

### Windows

Install Visual Studio 2022 with Desktop development with C++, CMake, and Git. Use Developer PowerShell for VS 2022:
~~~powershell
git clone https://github.com/kashishh2/CPlusScanner.git
Set-Location CPlusScanner
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\build\Release\cisscanner.exe
~~~

Ensure Windows OpenSSH Client is installed and ssh.exe is on PATH.

### Debian / Ubuntu Linux

Install compiler, CMake, Git, OpenSSH client, and SDL3 build prerequisites as documented in DEVELOPMENT.md:
~~~bash
sudo apt update
sudo apt install -y build-essential cmake git pkg-config openssh-client libx11-dev libxext-dev libxrandr-dev libxrender-dev libxfixes-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libwayland-dev libxkbcommon-dev libegl1-mesa-dev libgl1-mesa-dev
git clone https://github.com/kashishh2/CPlusScanner.git
cd CPlusScanner
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
./build/cisscanner
~~~

First CMake configure fetches SDL3 and Dear ImGui from their pinned upstream tags and therefore needs internet access (unless already cached).

## 6. Validation and known limitations

- GitHub Actions run 52148116309 was triggered for commit 181e69caeda45e9ac8f553305de32e57d7335945. At the time of this log update, the Windows, macOS, and Ubuntu jobs were still in progress; no build/test success is claimed.
- No local build was run in this session.
- Validate CMake FetchContent target names and SDL3 backend compilation on Windows, macOS, and Linux through CI.
- Validate GUI launch on a machine with a graphical desktop session.
- Validate GUI SSH connection against a real VM only after host-key fingerprint verification, key setup, and agent installation.
- The app currently relies on the local OpenSSH client being available on PATH.
- The UI connection task runs asynchronously; on application close, the current code waits for the bounded controller task to finish.
- No remote system inventory, CIS checks, PDF generator, installer, or release package is implemented.

## 7. Static dry-run review — follow-up

The project owner requested a manual source-logic/syntax review before downloading and testing locally. The review must not be represented as a successful build or runtime test.

### Review findings addressed in source
- GUI port/timeout parsing previously used sscanf, which accepts numeric prefixes such as "22x" and has unsafe overflow behavior for oversized text. Replaced with strict std::from_chars parsing and added a shared validation helper.
- GUI worker previously allowed exceptions from run_controller or std::async to escape the GUI flow. Added worker and task-start exception boundaries, plus guarded future retrieval.
- Partial Dear ImGui backend initialization previously did not shut down the SDL3 platform backend if renderer initialization failed. Added explicit cleanup.
- Added CTest input validation cases, agent response-pattern checks, and controller invalid-argument checks that assert the exact expected exit code. A second review iteration expanded the negative CLI matrix to cover malformed port text, out-of-range timeout, duplicate host options, duplicate agent operations, and duplicate request IDs.

### Manual test plan
See TEST_PLAN.md for static/build, input, UI lifecycle, SSH/protocol, assessment/report safety and security regression cases.

### Known issues still requiring attention
- Application close during an active connection waits for the controller's bounded timeout; with a 300-second UI timeout this can delay shutdown. A cancellable process lifecycle should be considered before production use.
- UI shows a generic failure message; detailed controller diagnostics are currently written to stderr and may not be visible in a GUI-first launch.
- The current application is a development executable, not a packaged installer or signed platform app.
- No CIS assessment, remote inventory, or PDF report is implemented.

### Fourth source-review iteration — headless builds and SSH isolation
- Found that CMake unconditionally configured SDL3/ImGui even when a target VM only needed the agent. This contradicted the lightweight agent setup instructions and could make headless/server builds fail due to missing X11/Wayland development libraries.
- Added `CPLUSSCANNER_BUILD_GUI` (default ON). Agent/controller-only builds can now configure with `-DCPLUSSCANNER_BUILD_GUI=OFF`, avoiding all SDL3/ImGui FetchContent and desktop prerequisites. Updated host/VM instructions accordingly.
- Added `-F none` to the SSH invocation to prevent user/system SSH config from injecting ProxyCommand, LocalCommand, aliases, or other unreviewed behavior; the controller now uses its explicit host/key/port/host-key inputs.
- Corrected CMake minimum-version documentation to 3.20 and aligned the Debian desktop dependency list with the CI prerequisites.
- Disabled automatic `push` and `pull_request` workflow triggers. GitHub Actions is now `workflow_dispatch` only, so future commits do not automatically start paid CI; do not dispatch it without explicit user approval.

### CI failure analysis and third correction iteration
- Inspected the actual cross-platform GitHub Actions failure logs rather than assuming the latest commit was buildable.
- Windows and macOS exposed `SDL_INIT_TIMER` as an undefined identifier under SDL3. Removed that obsolete flag; SDL3 timer initialization is automatic.
- Ubuntu CMake failed because the runner had neither X11 nor Wayland development libraries. Added a Linux-only workflow prerequisite installation step before configure.
- The next CI run must confirm these fixes on all three runners. Until that run completes, compilation remains unverified.

### Second iteration — negative CLI-path coverage
- Added five exact-exit-code CTest cases for malformed port input, timeout above the supported maximum, duplicate controller host option, duplicate agent operation, and duplicate agent request ID.
- Expanded TEST_PLAN.md with the corresponding manual/automated coverage references.
- These are source-level changes only until the new GitHub Actions matrix completes; no local compiler, GUI, SSH, or VM execution is claimed.

### Latest review status
- This iteration was a manual source/documentation review and GitHub source edit only. No compiler, CTest, GUI, SSH or VM execution was performed.
- No new GitHub Actions run was intentionally started. The workflow is now manual-dispatch-only to prevent future pushes from triggering paid jobs.

## 8. Next ChatGPT instructions

When continuing this repository:
1. Read this log, TEST_PLAN.md, and inspect the current main branch. Do not rely on this log alone if source has changed.
2. Review existing CI status if useful, but never dispatch or otherwise trigger GitHub Actions without the project owner's explicit approval; the workflow is manual-dispatch-only.
3. First verify GUI startup and SSH connection to a real VM; do not claim this test passed without evidence.
4. Implement remote system inventory as a fixed agent operation and parse its response structurally.
5. Then define a small versioned CIS rule/evidence model for one explicitly selected platform, benchmark version, and profile. Do not implement broad generic checks from assumptions.
6. Obtain/confirm licensed benchmark source or owner-authored permitted rule definitions before reproducing CIS recommendation content.
7. Add a small number of read-only controls with tests against known-good and known-bad VM states.
8. Only after real assessment results exist, implement PDF reporting.
9. Keep all work in C++17, Dear ImGui, and SDL3 unless the project owner approves a change.
10. Update the Captain's Log at the end of each work session with commits, CI, tested platforms, limitations, and next steps.

**Do not mark this milestone validated until the new CI build succeeds and the manual real-VM checks are completed.**

## 9. High-DPI UI correction follow-up — 2026-12-27

- Reworked connection form labels so they render above their input boxes instead of after full-width controls where they could be clipped. Added hints, a two-column port/timeout row, and decimal-only entry for those numeric fields.
- Set renderer scale from the SDL window and pixel dimensions, and refresh it after pixel-size or display-scale changes. This keeps rendered controls aligned with logical mouse coordinates on high-DPI displays.
- Increased default UI font/style sizing and changed the main panel to a centered, responsive layout with a more moderate initial window size.
- Added TEST_PLAN U-08 for high-DPI rendering, resizing, and input interaction.
- Verification: CMake configured a macOS ARM64 Release GUI build in a workspace copy using the repository's cached SDL3 and Dear ImGui sources; all targets, including `cisscanner`, compiled successfully. All 12 existing CTest checks passed.
- Not verified: the app could not be opened through the available desktop-control bridge, so the updated live rendering and keyboard/mouse interaction have not been manually confirmed. No GitHub Actions workflow was run.
- The repository's `imgui.ini` was already untracked and was left unchanged.

## 10. External assessment engine follow-up — 2026-12-27

- The project owner selected the Ubuntu 22.04 profile set (Level 1/2 Server and Workstation) and requested a generic engine with CIS-derived rules kept external.
- Added a local TSV rule-pack loader with exact OS/version matching, explicit profiles, automated/manual rule types, bounded size/counts, and an allowlist of read-only Linux collectors: file existence, file mode, sysctl values, dpkg package state, and mount options. Remote rule packs cannot specify shell commands.
- The target agent now returns Ubuntu ID/version and exposes these collectors. Agent version is 0.2.0; old agents must be rebuilt/reinstalled for scan support.
- The UI lists Ubuntu 22.04 LTS and all four profile choices, accepts an external rule-pack path, runs the assessment asynchronously, displays evidence/outcomes, and saves an escaped HTML report. The report is not a CIS certification claim.
- Added an explicitly non-CIS demo pack, rule-pack format documentation, and assessment parser/report tests. The benchmark PDF and CIS-derived rules remain outside this public repo.
- Verification: macOS ARM64 Release GUI and all associated targets built in a workspace copy with cached SDL3/ImGui sources. All 14 CTest checks passed. No GitHub Actions were run.
- Not verified: no real Ubuntu VM or SSH scan was available. The local macOS environment cannot exercise Linux collectors end-to-end. Cross-platform Windows/Linux builds and live UI behavior remain unverified.
- The existing untracked `imgui.ini` was not staged or changed.

## 11. Generic assessment engine and handoff — 2026-12-27

- Continued the assessment implementation from the owner-provided Ubuntu 22.04 CIS benchmark PDF. The owner chose a generic engine with CIS rule content kept external and selected all four profiles (Level 1/2 Server and Workstation).
- Kept the supplied PDF and CIS-derived rule text out of the public repository. Added an external TSV rule-pack format and a clearly labeled demo pack that is not a CIS benchmark. Packs identify an exact OS/version, profile, rule, and supported collector; rules cannot provide arbitrary shell commands.
- Implemented fixed read-only remote collectors, agent OS/version reporting, SSH assessment orchestration, result/evidence capture, and UI report export to HTML. The UI shows Ubuntu 22.04 and the four profile choices, but a matching external pack is required. A target with a different OS/version is marked not evaluated.
- Built the macOS ARM64 Release GUI and all targets in a workspace copy using the repository's cached SDL3 and Dear ImGui sources. CTest passed all 15 checks. `git diff --check` passed. No real Ubuntu VM scan, live GUI interaction, Windows/Linux build, or GitHub Actions run was performed.
- Committed as `535e28e` (`Add generic external assessment engine`) and pushed to `origin/main`. The untracked `imgui.ini` remains untouched.

### Next session
- Start by checking `git status` and reading this log, TEST_PLAN.md, and RULE_PACK_FORMAT.md.
- Install/rebuild the 0.2.0 agent on an authorized Ubuntu VM, verify its SSH host key, then exercise a permitted external test pack against known states. Check profile selection, target-version mismatch, collection errors, evidence, and HTML report output.
- Verify the app visually and test keyboard input on the user's Mac. Later, validate Linux and Windows builds. Do not dispatch GitHub Actions without explicit approval.
- Add more collector types only with safe argument validation and tests. Keep benchmark rule content external unless its publication rights are confirmed.
