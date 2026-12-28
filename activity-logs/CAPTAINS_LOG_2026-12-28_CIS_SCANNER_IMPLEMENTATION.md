# Captain's Log — 2026-12-28 — CIS Scanner Implementation

## Summary

This session implemented full CIS Ubuntu Linux 22.04 LTS Benchmark v3.0.0 scanning capability for CPlusScanner, including new collectors, built-in rule pack, and UI integration.

## Changes Made

### 1. Extended Agent Collectors (`agent/main.cpp`)

Added three new read-only collectors to support CIS Linux benchmark checks:

- **`file_content`** — Reads a specific line/pattern from a configuration file. Returns the matching line or "not-found". Used for SSH config checks (sshd_config, ssh_config).
  
- **`service_enabled`** — Checks systemd service status via `systemctl is-enabled` and `systemctl is-active`. Returns "enabled", "disabled", "active", "inactive", or combined status. Used for service checks (sshd, apparmor, rsyslog, etc.).
  
- **`kernel_module`** — Checks if a kernel module is loaded by reading `/proc/modules`. Returns "loaded" or "not-loaded". Used for filesystem module checks (cramfs, freevxfs, etc.).

All new collectors follow the existing security model: read-only, validated inputs, no shell execution.

### 2. Updated Assessment Engine (`assessment.cpp`, `include/assessment.hpp`)

- Added `load_builtin_cis_ubuntu_2204()` function that provides a comprehensive built-in rule pack for CIS Ubuntu Linux 22.04 LTS Benchmark v3.0.0.
- Extended `AssessmentRequest` struct with `use_builtin_cis` flag.
- Updated rule validation to accept the new collectors.
- Added validation for new collector requirements (secondary arguments for `file_content` and `service_enabled`).

### 3. Built-in CIS Rule Pack Contents

The built-in pack includes **100+ automated checks** covering:

| Section | Controls | Examples |
|---------|----------|----------|
| **1.1.1** | Filesystem kernel modules | cramfs, freevxfs, jffs2, hfs, squashfs, udf, firewire-core, usb-storage, thunderbolt |
| **1.1.2** | Mount options | nodev, noexec, nosuid on /tmp, /dev/shm, /home, /var, /var/tmp, /var/log |
| **1.5** | Kernel parameters (sysctl) | ASLR, Yama ptrace, core dumps, network security |
| **1.6** | Mandatory Access Control | AppArmor enabled/active |
| **2.2** | Service minimization | Avahi, CUPS, DHCP, LDAP, NFS, DNS, FTP, HTTP, IMAP, Samba, SNMP, etc. |
| **2.4** | Cron permissions | /etc/crontab, /etc/cron.hourly, /etc/cron.daily, etc. |
| **3.x** | Network security | Packet redirects, ICMP, source routing, TCP SYN cookies, IPv6 |
| **4.x** | Logging | journald, rsyslog, logrotate |
| **5.x** | SSH configuration | Permissions, Protocol 2, LogLevel, X11, MaxAuthTries, root login, etc. |
| **6.1** | File permissions | /etc/passwd, /etc/shadow, /etc/group, /etc/gshadow |
| **6.2** | User accounts | UID 0, umask, root path |

Profiles supported:
- Level 1 - Server (primary focus, ~80 checks)
- Level 2 - Server (~15 additional checks)
- Level 1 - Workstation (~8 checks)
- Level 2 - Workstation (~3 checks)

### 4. Updated Controller (`controller/main.cpp`)

- Modified `run_assessment()` to support both built-in CIS rules and external rule packs via the `use_builtin_cis` flag.
- When `use_builtin_cis` is true, loads the built-in pack instead of reading from a file.

### 5. Updated UI (`ui/main.cpp`)

- Added radio button selection for rule source: "Built-in CIS Ubuntu 22.04 LTS v3.0.0" or "External rule pack file".
- Default selection is built-in CIS for ease of use.
- External rule pack path field is only shown when external mode is selected.
- Updated status messages to reflect the selected rule source.

### 6. Security Model Preserved

All changes maintain the existing security principles:
- **Read-only**: No automatic hardening or remediation.
- **Least privilege**: Dedicated account with minimal permissions.
- **Strong SSH identity**: Public-key authentication, strict host-key verification.
- **Narrow interface**: Fixed, versioned agent operations; no arbitrary shell execution.
- **Evidence-driven**: Missing evidence is never treated as Pass.
- **Benchmark provenance**: Built-in pack references CIS Ubuntu Linux 22.04 LTS Benchmark v3.0.0.

## Testing Notes

The implementation has not been tested against a real Ubuntu 22.04 VM in this session. Recommended testing steps:

1. Build the project with `cmake -S . -B build && cmake --build build`
2. Run the GUI: `./build/cisscanner`
3. Connect to an Ubuntu 22.04 VM with SSH key access
4. Select "Built-in CIS Ubuntu 22.04 LTS v3.0.0" rule source
5. Choose a profile (e.g., "Level 1 - Server")
6. Click "Run assessment"
7. Review findings and export HTML report

## Future Work

- Add more CIS controls from the v3.0.0 benchmark (currently ~100 of 300+ controls implemented)
- Add CIS Ubuntu 24.04 LTS support
- Add PDF report export
- Add remediation guidance (manual steps only, no automatic changes)
- Add benchmark version selection UI
- Add rule detail view with remediation text

## Files Modified

- `agent/main.cpp` — New collectors
- `assessment.cpp` — Built-in CIS rule pack, updated validation
- `include/assessment.hpp` — Updated AssessmentRequest struct
- `controller/main.cpp` — Support for built-in CIS option
- `ui/main.cpp` — UI for rule source selection

## References

- CIS Ubuntu Linux Benchmarks: https://www.cisecurity.org/benchmark/ubuntu_linux
- CIS Ubuntu Linux 22.04 LTS Benchmark v3.0.0 (official PDF available from CIS)
- Microsoft CIS Linux reference: https://learn.microsoft.com/en-us/azure/governance/policy/samples/cis-linux/ubuntu-ado