# CPlusScanner development setup

This guide covers the current GUI development build. It does not describe installers or release packaging.

## Test plan

Review [TEST_PLAN.md](TEST_PLAN.md) before building. It covers input validation, UI lifecycle, SSH failure modes, protocol checks, and security regression cases.

## Current milestone

- Native C++ desktop window using Dear ImGui and SDL3.
- Target connection form: host/IP, SSH username, private-key path, port, timeout, and optional known_hosts path.
- Non-blocking connection action that reuses the existing hardened controller implementation in-process.
- CIS Assessment and Report screens load external rule packs, collect allowlisted Linux evidence over SSH, and export HTML reports.

**Important:** The repository does not contain CIS benchmark recommendation text or CIS-derived rules. A local external rule pack is required. The engine checks the target OS and version exactly and refuses to run a pack on a nonmatching release. The built-in example is generic and is not a CIS pack. A connection verifies only the SSH agent ping; a later rule-pack run evaluates only the controls in that supplied pack.

## Prerequisites before compiling

C++ source must be compiled before it can run as a desktop application. There is no supported way to run the .cpp files directly as the finished program.

### macOS

Install Xcode Command Line Tools and CMake:

~~~bash
xcode-select --install
brew install cmake git
clang++ --version
cmake --version
~~~

With the default CPLUSSCANNER_BUILD_GUI=ON setting, SDL3 and Dear ImGui are downloaded automatically by CMake during the first configure, so internet access is required unless the dependencies are already cached. Set CPLUSSCANNER_BUILD_GUI=OFF to build only the agent/controller on headless VMs without fetching or configuring SDL3 and Dear ImGui.

### Windows

Install Visual Studio 2022 with **Desktop development with C++**, the Windows SDK, CMake, and Git. Open **Developer PowerShell for VS 2022**.

Verify:

~~~powershell
cl
cmake --version
git --version
ssh -V
~~~

Ensure Windows OpenSSH Client is installed and ssh.exe is on PATH. From elevated PowerShell if needed:

~~~powershell
Add-WindowsCapability -Online -Name OpenSSH.Client~~~~0.0.1.0
~~~

### Debian / Ubuntu Linux

~~~bash
sudo apt update
sudo apt install -y build-essential cmake git pkg-config openssh-client libasound2-dev libpulse-dev libx11-dev libxext-dev libxrandr-dev libxrender-dev libxfixes-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libwayland-dev libdecor-0-dev libxkbcommon-dev libegl1-mesa-dev libgl1-mesa-dev
g++ --version
cmake --version
ssh -V
~~~

SDL3 window-system dependencies vary by distribution and desktop session. If CMake reports a missing SDL3 system dependency, install the package named in the diagnostic and reconfigure.

## Get the source

~~~bash
git clone https://github.com/kashishh2/CPlusScanner.git
cd CPlusScanner
~~~

For an existing clone:

~~~bash
git pull
~~~

## Configure, compile, test, and run

### macOS

~~~bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
./build/cisscanner
~~~

### Windows (Developer PowerShell for VS 2022)

~~~powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\build\Release\cisscanner.exe
~~~

### Debian / Ubuntu Linux

~~~bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
./build/cisscanner
~~~

## First connection

Before connecting, the target VM must already have:
- OpenSSH Server enabled and reachable.
- The CPlusScanner agent installed in the SSH account's PATH.
- The controller's public key installed for that account.
- The VM host key verified through a trusted channel and present in the user's known_hosts file.

Launch CPlusScanner and enter the target host/IP, SSH username, private-key path on the controller machine, SSH port (normally 22), timeout, and optional explicit known_hosts path.

Click **Connect to target**. A successful result means the existing protocol-v1 agent ping succeeded. It does not mean a CIS assessment has run.

Do not bypass host-key verification or treat ssh-keyscan output as trusted without independently verifying the fingerprint. See [CONNECTION.md](CONNECTION.md) for the complete SSH setup procedure.

## External rule packs and reports

See [RULE_PACK_FORMAT.md](RULE_PACK_FORMAT.md) for the TSV schema, supported profile names, fixed collectors, and generic example pack. Do not put benchmark content or derived rules in the public repository unless their terms allow public distribution. The app saves an HTML report to the path entered on the Report tab; report content is escaped before writing.

## Build dependency behavior

CMake FetchContent retrieves pinned SDL3 and Dear ImGui source revisions during configure and builds them as part of this project. The user does not need to install or launch a separate UI program. Internet access is required for the first configure unless those source dependencies are already cached.
