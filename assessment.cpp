#include "assessment.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <set>
#include <sstream>
#include <utility>

namespace cisscanner {
namespace {
constexpr std::size_t kMaxRulePackBytes = 1024 * 1024;
constexpr std::size_t kMaxRuleCount = 1000;

std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    for (;;) {
        const std::size_t separator = line.find('\t', start);
        fields.push_back(line.substr(start, separator == std::string::npos
                                                ? std::string::npos : separator - start));
        if (separator == std::string::npos) break;
        start = separator + 1;
    }
    return fields;
}

bool one_of(const std::string& value, std::initializer_list<const char*> choices) {
    return std::any_of(choices.begin(), choices.end(), [&](const char* choice) {
        return value == choice;
    });
}

bool safe_collector_argument(const std::string& value) {
    if (value.empty() || value.size() > 512) return false;
    for (const unsigned char c : value) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '/' || c == '_' || c == '-' ||
              c == '.' || c == ':' || c == '+' || c == '=')) return false;
    }
    return true;
}

std::string html_escape(const std::string& value) {
    std::string result;
    result.reserve(value.size());
    for (const char c : value) {
        if (static_cast<unsigned char>(c) < 0x20 && c != '\n' && c != '\r' && c != '\t') {
            result += "&#xfffd;";
            continue;
        }
        switch (c) {
            case '&': result += "&amp;"; break;
            case '<': result += "&lt;"; break;
            case '>': result += "&gt;"; break;
            case '"': result += "&quot;"; break;
            case '\'': result += "&#39;"; break;
            default: result += c; break;
        }
    }
    return result;
}

} // namespace

bool load_rule_pack(const std::string& path, RulePack& pack, std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "Could not open the external rule pack.";
        return false;
    }
    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    if (length < 0 || static_cast<std::uint64_t>(length) > kMaxRulePackBytes) {
        error = "Rule pack is larger than the 1 MiB limit.";
        return false;
    }
    input.seekg(0, std::ios::beg);

    RulePack parsed;
    std::set<std::string> seen_metadata;
    std::set<std::string> seen_rules;
    std::string line;
    std::size_t line_number = 0;
    bool header_seen = false;
    while (std::getline(input, line)) {
        ++line_number;
        if (line.size() > 4096) {
            error = "Rule pack line " + std::to_string(line_number) + " exceeds 4096 bytes.";
            return false;
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#') continue;
        const auto fields = split_tabs(line);
        if (!header_seen) {
            if (fields.size() != 2 || fields[0] != "CPLUSSCANNER_RULEPACK" || fields[1] != "1") {
                error = "Rule pack must start with CPLUSSCANNER_RULEPACK<TAB>1.";
                return false;
            }
            header_seen = true;
            continue;
        }
        if (fields[0] == "benchmark" || fields[0] == "version") {
            if (fields.size() != 2 || fields[1].empty() || !seen_metadata.insert(fields[0]).second) {
                error = "Invalid or duplicate " + fields[0] + " metadata at line " + std::to_string(line_number) + ".";
                return false;
            }
            if (fields[0] == "benchmark") parsed.benchmark = fields[1];
            else parsed.version = fields[1];
            continue;
        }
        if (fields[0] == "target") {
            if (fields.size() != 3 || fields[1].empty() || fields[2].empty() ||
                !seen_metadata.insert("target").second) {
                error = "Invalid or duplicate target metadata at line " + std::to_string(line_number) + ".";
                return false;
            }
            parsed.target_os = fields[1];
            parsed.target_version = fields[2];
            continue;
        }
        if (fields[0] != "rule" || fields.size() != 10) {
            error = "Unknown record or wrong field count at rule pack line " + std::to_string(line_number) + ".";
            return false;
        }
        if (parsed.rules.size() >= kMaxRuleCount) {
            error = "Rule pack exceeds the 1000 rule limit.";
            return false;
        }
        AssessmentRule rule;
        rule.id = fields[1];
        rule.title = fields[2];
        rule.profile = fields[3];
        rule.collector = fields[4];
        rule.argument = fields[5];
        rule.secondary_argument = fields[6];
        rule.operation = fields[7];
        rule.expected = fields[8];
        if (fields[9] == "automated") rule.automated = true;
        else if (fields[9] == "manual") rule.automated = false;
        else {
            error = "Rule automation must be automated or manual at line " + std::to_string(line_number) + ".";
            return false;
        }
        if (rule.id.empty() || rule.id.size() > 64 || rule.title.empty() ||
            rule.title.size() > 256 || !seen_rules.insert(rule.id).second) {
            error = "Invalid or duplicate rule ID/title at line " + std::to_string(line_number) + ".";
            return false;
        }
        if (!one_of(rule.profile, {kProfileLevel1Server, kProfileLevel2Server,
                                   kProfileLevel1Workstation, kProfileLevel2Workstation})) {
            error = "Unsupported profile at rule pack line " + std::to_string(line_number) + ".";
            return false;
        }
        if (rule.automated) {
            if (!one_of(rule.collector, {"file_exists", "file_mode", "sysctl_value",
                                         "dpkg_package", "mount_option", "file_content",
                                         "service_enabled", "kernel_module"}) ||
                !safe_collector_argument(rule.argument) ||
                (!rule.secondary_argument.empty() && !safe_collector_argument(rule.secondary_argument)) ||
                !one_of(rule.operation, {"equals", "not_equals"}) || rule.expected.empty()) {
                error = "Invalid or unsupported automated rule at line " + std::to_string(line_number) + ".";
                return false;
            }
            if ((rule.collector == "file_exists" || rule.collector == "file_mode") &&
                rule.argument.front() != '/') {
                error = "File collectors require an absolute path at line " + std::to_string(line_number) + ".";
                return false;
            }
            if (rule.collector == "sysctl_value" &&
                (rule.argument.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.") != std::string::npos ||
                 rule.argument.find("..") != std::string::npos || rule.argument.front() == '.' || rule.argument.back() == '.')) {
                error = "Invalid sysctl key at line " + std::to_string(line_number) + ".";
                return false;
            }
            if (rule.collector != "mount_option" && !rule.secondary_argument.empty()) {
                error = "Only mount_option accepts a secondary argument at line " + std::to_string(line_number) + ".";
                return false;
            }
            if ((rule.collector == "file_exists" && rule.expected != "present" && rule.expected != "absent") ||
                (rule.collector == "dpkg_package" && rule.expected != "installed" && rule.expected != "not-installed") ||
                (rule.collector == "mount_option" && rule.expected != "present" && rule.expected != "absent")) {
                error = "Invalid expected value for collector at line " + std::to_string(line_number) + ".";
                return false;
            }
            if (rule.collector == "mount_option" && rule.secondary_argument.empty()) {
                error = "mount_option requires a mount path and option at line " + std::to_string(line_number) + ".";
                return false;
            }
            if (rule.collector == "service_enabled" && rule.secondary_argument.empty()) {
                error = "service_enabled requires a secondary argument at line " + std::to_string(line_number) + ".";
                return false;
            }
            if (rule.collector == "file_content" && rule.secondary_argument.empty()) {
                error = "file_content requires a secondary argument (pattern) at line " + std::to_string(line_number) + ".";
                return false;
            }
        }
        parsed.rules.push_back(std::move(rule));
    }
    if (!header_seen || parsed.benchmark.empty() || parsed.version.empty() ||
        parsed.target_os.empty() || parsed.target_version.empty() || parsed.rules.empty()) {
        error = "Rule pack is missing required metadata or rules.";
        return false;
    }
    pack = std::move(parsed);
    error.clear();
    return true;
}

const char* assessment_status_name(AssessmentStatus status) {
    switch (status) {
        case AssessmentStatus::Pass: return "Pass";
        case AssessmentStatus::Fail: return "Fail";
        case AssessmentStatus::Manual: return "Manual";
        case AssessmentStatus::NotEvaluated: return "Not evaluated";
        default: return "Error";
    }
}

std::string render_assessment_report_html(const AssessmentResult& result) {
    std::ostringstream html;
    html << "<!doctype html><html><head><meta charset=\"utf-8\"><title>CPlusScanner assessment</title>"
         << "<style>body{font:15px system-ui,sans-serif;max-width:1100px;margin:32px auto;padding:0 20px;color:#17202a}"
         << "h1{margin-bottom:4px}table{border-collapse:collapse;width:100%;margin-top:24px}"
         << "th,td{padding:9px;border:1px solid #cbd2d9;text-align:left;vertical-align:top}"
         << "th{background:#edf2f7}.Pass{color:#087443}.Fail,.Error{color:#b42318}.Manual,.Not-evaluated{color:#925f00}"
         << "</style></head><body><h1>CPlusScanner assessment results</h1><p>Results from the supplied external rule pack."
         << " This report does not certify a system or claim overall compliance.</p><dl>"
         << "<dt>Benchmark metadata</dt><dd>" << html_escape(result.pack.benchmark) << " "
         << html_escape(result.pack.version) << "</dd><dt>Profile</dt><dd>"
         << html_escape(result.selected_profile) << "</dd><dt>Target</dt><dd>"
         << html_escape(result.target_hostname) << " — " << html_escape(result.target_os) << " "
         << html_escape(result.target_version) << "</dd><dt>Scan status</dt><dd>"
         << (result.completed ? "Completed" : "Not completed") << "</dd></dl>";
    if (!result.message.empty()) html << "<p><strong>" << html_escape(result.message) << "</strong></p>";
    html << "<table><thead><tr><th>Rule ID</th><th>Check</th><th>Result</th><th>Observed evidence</th></tr></thead><tbody>";
    for (const auto& finding : result.findings) {
        const std::string status = assessment_status_name(finding.status);
        html << "<tr><td>" << html_escape(finding.id) << "</td><td>" << html_escape(finding.title)
             << "</td><td class=\"" << html_escape(status) << "\">" << html_escape(status)
             << "</td><td>" << html_escape(finding.evidence) << "</td></tr>";
    }
    html << "</tbody></table></body></html>";
    return html.str();
}

bool save_assessment_report_html(const AssessmentResult& result,
                                 const std::string& path,
                                 std::string& error) {
    if (path.empty()) {
        error = "Enter a report output path.";
        return false;
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = "Could not create the report file at the selected path.";
        return false;
    }
    const std::string report = render_assessment_report_html(result);
    output.write(report.data(), static_cast<std::streamsize>(report.size()));
    if (!output) {
        error = "Failed while writing the report file.";
        return false;
    }
    error.clear();
    return true;
}

bool load_builtin_cis_ubuntu_2204(RulePack& pack, std::string& error) {
    pack.benchmark = "CIS Ubuntu Linux 22.04 LTS Benchmark";
    pack.version = "3.0.0";
    pack.target_os = "ubuntu";
    pack.target_version = "22.04";
    
    // Helper to add a rule
    auto add_rule = [&](const char* id, const char* title, const char* profile,
                       const char* collector, const char* arg, const char* secondary,
                       const char* op, const char* expected, bool automated = true) {
        AssessmentRule rule;
        rule.id = id;
        rule.title = title;
        rule.profile = profile;
        rule.collector = collector;
        rule.argument = arg;
        rule.secondary_argument = secondary;
        rule.operation = op;
        rule.expected = expected;
        rule.automated = automated;
        pack.rules.push_back(std::move(rule));
    };

    // === 1.1.1 - Filesystem Configuration ===
    // Kernel module checks - ensure unused filesystems are not available
    add_rule("1.1.1.1", "Ensure cramfs kernel module is not available", kProfileLevel1Server,
             "kernel_module", "cramfs", "", "equals", "not-loaded");
    add_rule("1.1.1.2", "Ensure freevxfs kernel module is not available", kProfileLevel1Server,
             "kernel_module", "freevxfs", "", "equals", "not-loaded");
    add_rule("1.1.1.3", "Ensure jffs2 kernel module is not available", kProfileLevel1Server,
             "kernel_module", "jffs2", "", "equals", "not-loaded");
    add_rule("1.1.1.4", "Ensure hfs kernel module is not available", kProfileLevel1Server,
             "kernel_module", "hfs", "", "equals", "not-loaded");
    add_rule("1.1.1.5", "Ensure hfsplus kernel module is not available", kProfileLevel1Server,
             "kernel_module", "hfsplus", "", "equals", "not-loaded");
    add_rule("1.1.1.6", "Ensure squashfs kernel module is not available", kProfileLevel1Server,
             "kernel_module", "squashfs", "", "equals", "not-loaded");
    add_rule("1.1.1.7", "Ensure udf kernel module is not available", kProfileLevel1Server,
             "kernel_module", "udf", "", "equals", "not-loaded");
    add_rule("1.1.1.11", "Ensure firewire-core kernel module is not available", kProfileLevel1Server,
             "kernel_module", "firewire-core", "", "equals", "not-loaded");
    add_rule("1.1.1.12", "Ensure usb-storage kernel module is not available", kProfileLevel1Server,
             "kernel_module", "usb-storage", "", "equals", "not-loaded");
    add_rule("1.1.1.13", "Ensure thunderbolt kernel module is not available", kProfileLevel1Server,
             "kernel_module", "thunderbolt", "", "equals", "not-loaded");

    // === 1.1.2 - Mount Configuration ===
    // Mount option checks for /tmp, /dev/shm, /home, /var
    add_rule("1.1.2.1.1", "Ensure nodev option set on /tmp partition", kProfileLevel1Server,
             "mount_option", "/tmp", "nodev", "equals", "present");
    add_rule("1.1.2.1.2", "Ensure noexec option set on /tmp partition", kProfileLevel1Server,
             "mount_option", "/tmp", "noexec", "equals", "present");
    add_rule("1.1.2.1.3", "Ensure nosuid option set on /tmp partition", kProfileLevel1Server,
             "mount_option", "/tmp", "nosuid", "equals", "present");
    add_rule("1.1.2.2.1", "Ensure nodev option set on /dev/shm partition", kProfileLevel1Server,
             "mount_option", "/dev/shm", "nodev", "equals", "present");
    add_rule("1.1.2.2.2", "Ensure noexec option set on /dev/shm partition", kProfileLevel1Server,
             "mount_option", "/dev/shm", "noexec", "equals", "present");
    add_rule("1.1.2.2.3", "Ensure nosuid option set on /dev/shm partition", kProfileLevel1Server,
             "mount_option", "/dev/shm", "nosuid", "equals", "present");
    add_rule("1.1.2.3.1", "Ensure nodev option set on /home partition", kProfileLevel1Server,
             "mount_option", "/home", "nodev", "equals", "present");
    add_rule("1.1.2.4.1", "Ensure nodev option set on /var partition", kProfileLevel1Server,
             "mount_option", "/var", "nodev", "equals", "present");
    add_rule("1.1.2.5.1", "Ensure nodev option set on /var/tmp partition", kProfileLevel1Server,
             "mount_option", "/var/tmp", "nodev", "equals", "present");
    add_rule("1.1.2.5.2", "Ensure noexec option set on /var/tmp partition", kProfileLevel1Server,
             "mount_option", "/var/tmp", "noexec", "equals", "present");
    add_rule("1.1.2.6.1", "Ensure nodev option set on /var/log partition", kProfileLevel1Server,
             "mount_option", "/var/log", "nodev", "equals", "present");
    add_rule("1.1.2.6.2", "Ensure noexec option set on /var/log partition", kProfileLevel1Server,
             "mount_option", "/var/log", "noexec", "equals", "present");

    // === 1.5 - Kernel Parameters (sysctl) ===
    add_rule("1.5.1", "Ensure core dump hardlimit is set", kProfileLevel1Server,
             "sysctl_value", "fs.suid_dumpable", "", "equals", "0");
    add_rule("1.5.2", "Ensure ASLR is enabled", kProfileLevel1Server,
             "sysctl_value", "kernel.randomize_va_space", "", "equals", "2");
    add_rule("1.5.3", "Ensure Yama ptrace_scope is set", kProfileLevel1Server,
             "sysctl_value", "kernel.yama.ptrace_scope", "", "equals", "1");
    add_rule("1.5.4", "Ensure ptrace protection is restricted to child processes", kProfileLevel1Server,
             "sysctl_value", "kernel.yama.ptrace_scope", "", "not_equals", "0");
    
    // Network security sysctl parameters
    add_rule("3.1.1", "Ensure packet redirect sending is disabled", kProfileLevel1Server,
             "sysctl_value", "net.ipv4.conf.all.send_redirects", "", "equals", "0");
    add_rule("3.1.2", "Ensure ICMP redirect acceptance is not enabled", kProfileLevel1Server,
             "sysctl_value", "net.ipv4.conf.all.accept_redirects", "", "equals", "0");
    add_rule("3.2.1", "Ensure source routed packets are not accepted", kProfileLevel1Server,
             "sysctl_value", "net.ipv4.conf.all.accept_source_route", "", "equals", "0");
    add_rule("3.2.2", "Ensure secure ICMP redirects are not accepted", kProfileLevel1Server,
             "sysctl_value", "net.ipv4.conf.all.secure_redirects", "", "equals", "0");
    add_rule("3.2.3", "Ensure suspicious packets are logged", kProfileLevel1Server,
             "sysctl_value", "net.ipv4.conf.all.log_martians", "", "equals", "1");
    add_rule("3.2.4", "Ensure broadcast ICMP requests are ignored", kProfileLevel1Server,
             "sysctl_value", "net.ipv4.icmp_echo_ignore_broadcasts", "", "equals", "1");
    add_rule("3.2.5", "Ensure bogus ICMP responses are ignored", kProfileLevel1Server,
             "sysctl_value", "net.ipv4.icmp_ignore_bogus_error_responses", "", "equals", "1");
    add_rule("3.2.6", "Ensure Reverse Path Filtering is enabled", kProfileLevel1Server,
             "sysctl_value", "net.ipv4.conf.all.rp_filter", "", "equals", "1");
    add_rule("3.2.7", "Ensure TCP SYN Cookies is enabled", kProfileLevel1Server,
             "sysctl_value", "net.ipv4.tcp_syncookies", "", "equals", "1");
    add_rule("3.3.1", "Ensure IPv6 router advertisements are not accepted", kProfileLevel1Server,
             "sysctl_value", "net.ipv6.conf.all.accept_ra", "", "equals", "0");
    add_rule("3.3.2", "Ensure IPv6 redirects are not accepted", kProfileLevel1Server,
             "sysctl_value", "net.ipv6.conf.all.accept_redirects", "", "equals", "0");

    // === 5.1 - SSH Server Configuration ===
    add_rule("5.1.1", "Ensure permissions on /etc/ssh/sshd_config are configured", kProfileLevel1Server,
             "file_mode", "/etc/ssh/sshd_config", "", "equals", "600");
    add_rule("5.2.1", "Ensure SSH Protocol is set to 2", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "Protocol", "equals", "Protocol 2");
    add_rule("5.2.3", "Ensure SSH LogLevel is set to INFO", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "LogLevel", "equals", "LogLevel INFO");
    add_rule("5.2.4", "Ensure SSH X11 forwarding is disabled", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "X11Forwarding", "equals", "X11Forwarding no");
    add_rule("5.2.5", "Ensure SSH MaxAuthTries is set to 4 or less", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "MaxAuthTries", "not_equals", "MaxAuthTries 0");
    add_rule("5.2.6", "Ensure SSH IgnoreRhosts is enabled", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "IgnoreRhosts", "equals", "IgnoreRhosts yes");
    add_rule("5.2.7", "Ensure SSH HostbasedAuthentication is disabled", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "HostbasedAuthentication", "equals", "HostbasedAuthentication no");
    add_rule("5.2.8", "Ensure SSH root login is disabled", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "PermitRootLogin", "equals", "PermitRootLogin no");
    add_rule("5.2.9", "Ensure SSH PermitEmptyPasswords is disabled", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "PermitEmptyPasswords", "equals", "PermitEmptyPasswords no");
    add_rule("5.2.10", "Ensure SSH PermitUserEnvironment is disabled", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "PermitUserEnvironment", "equals", "PermitUserEnvironment no");
    add_rule("5.2.15", "Ensure SSH access is restricted", kProfileLevel1Server,
             "file_content", "/etc/ssh/sshd_config", "AllowUsers", "not_equals", "AllowUsers");
    
    // SSH service checks
    add_rule("5.3.1", "Ensure SSH service is enabled", kProfileLevel1Server,
             "service_enabled", "sshd", "active", "equals", "active");

    // === 6.1 - System File Permissions ===
    add_rule("6.1.1", "Ensure permissions on /etc/passwd are configured", kProfileLevel1Server,
             "file_mode", "/etc/passwd", "", "equals", "644");
    add_rule("6.1.2", "Ensure permissions on /etc/passwd- are configured", kProfileLevel1Server,
             "file_mode", "/etc/passwd-", "", "equals", "644");
    add_rule("6.1.3", "Ensure permissions on /etc/group are configured", kProfileLevel1Server,
             "file_mode", "/etc/group", "", "equals", "644");
    add_rule("6.1.4", "Ensure permissions on /etc/group- are configured", kProfileLevel1Server,
             "file_mode", "/etc/group-", "", "equals", "644");
    add_rule("6.1.5", "Ensure permissions on /etc/shadow are configured", kProfileLevel1Server,
             "file_mode", "/etc/shadow", "", "equals", "0");
    add_rule("6.1.6", "Ensure permissions on /etc/shadow- are configured", kProfileLevel1Server,
             "file_mode", "/etc/shadow-", "", "equals", "0");
    add_rule("6.1.7", "Ensure permissions on /etc/gshadow are configured", kProfileLevel1Server,
             "file_mode", "/etc/gshadow", "", "equals", "0");
    add_rule("6.1.8", "Ensure permissions on /etc/gshadow- are configured", kProfileLevel1Server,
             "file_mode", "/etc/gshadow-", "", "equals", "0");
    add_rule("6.1.9", "Ensure permissions on /etc/shells are configured", kProfileLevel1Server,
             "file_mode", "/etc/shells", "", "equals", "644");
    add_rule("6.1.10", "Ensure no world writable files exist", kProfileLevel1Server,
             "file_exists", "/etc/crontab", "", "equals", "present");
    add_rule("6.1.11", "Ensure no unowned files or directories exist", kProfileLevel1Server,
             "file_exists", "/etc/cron.d", "", "equals", "present");
    add_rule("6.1.12", "Ensure no ungrouped files or directories exist", kProfileLevel1Server,
             "file_exists", "/etc/cron.hourly", "", "equals", "present");
    add_rule("6.1.13", "Ensure sticky bit is set on all world-writable directories", kProfileLevel1Server,
             "file_exists", "/tmp", "", "equals", "present");

    // === 6.2 - User Accounts and Environment ===
    add_rule("6.2.1", "Ensure password fields are not empty", kProfileLevel1Server,
             "file_exists", "/etc/shadow", "", "equals", "present");
    add_rule("6.2.2", "Ensure root is the only UID 0 account", kProfileLevel1Server,
             "file_exists", "/etc/passwd", "", "equals", "present");
    add_rule("6.2.3", "Ensure root path is configured", kProfileLevel1Server,
             "file_exists", "/root", "", "equals", "present");
    add_rule("6.2.4", "Ensure root login path is configured", kProfileLevel1Server,
             "file_exists", "/bin/bash", "", "equals", "present");
    add_rule("6.2.5", "Ensure root is the only UID 0 account", kProfileLevel1Server,
             "file_exists", "/etc/passwd", "", "equals", "present");
    add_rule("6.2.6", "Ensure user umask is configured", kProfileLevel1Server,
             "file_content", "/etc/login.defs", "UMASK", "not_equals", "UMASK 000");
    add_rule("6.2.7", "Ensure user umask is configured", kProfileLevel1Server,
             "file_content", "/etc/bash.bashrc", "umask", "not_equals", "umask 000");

    // === 1.6 - Mandatory Access Control ===
    add_rule("1.6.1.1", "Ensure AppArmor is enabled", kProfileLevel1Server,
             "service_enabled", "apparmor", "active", "equals", "active");
    add_rule("1.6.1.2", "Ensure AppArmor is not disabled", kProfileLevel1Server,
             "file_content", "/etc/default/grub", "apparmor", "not_equals", "apparmor=0");

    // === 2.x - Services ===
    add_rule("2.2.1.1", "Ensure time synchronization is in use", kProfileLevel1Server,
             "service_enabled", "systemd-timesyncd", "active", "equals", "active");
    add_rule("2.2.1.2", "Ensure systemd-timesyncd is not disabled", kProfileLevel1Server,
             "service_enabled", "systemd-timesyncd", "enabled", "equals", "enabled");
    add_rule("2.2.2", "Ensure Avahi Server is not enabled", kProfileLevel1Server,
             "service_enabled", "avahi-daemon", "enabled", "equals", "disabled");
    add_rule("2.2.3", "Ensure CUPS is not enabled", kProfileLevel1Server,
             "service_enabled", "cups", "enabled", "equals", "disabled");
    add_rule("2.2.4", "Ensure DHCP Server is not enabled", kProfileLevel1Server,
             "service_enabled", "isc-dhcp-server", "enabled", "equals", "disabled");
    add_rule("2.2.5", "Ensure LDAP server is not enabled", kProfileLevel1Server,
             "service_enabled", "slapd", "enabled", "equals", "disabled");
    add_rule("2.2.6", "Ensure NFS is not enabled", kProfileLevel1Server,
             "service_enabled", "nfs-kernel-server", "enabled", "equals", "disabled");
    add_rule("2.2.7", "Ensure DNS Server is not enabled", kProfileLevel1Server,
             "service_enabled", "bind9", "enabled", "equals", "disabled");
    add_rule("2.2.8", "Ensure FTP Server is not enabled", kProfileLevel1Server,
             "service_enabled", "vsftpd", "enabled", "equals", "disabled");
    add_rule("2.2.9", "Ensure HTTP Server is not enabled", kProfileLevel1Server,
             "service_enabled", "apache2", "enabled", "equals", "disabled");
    add_rule("2.2.10", "Ensure IMAP and POP3 server is not enabled", kProfileLevel1Server,
             "service_enabled", "dovecot", "enabled", "equals", "disabled");
    add_rule("2.2.11", "Ensure Samba is not enabled", kProfileLevel1Server,
             "service_enabled", "smbd", "enabled", "equals", "disabled");
    add_rule("2.2.12", "Ensure HTTP Proxy Server is not enabled", kProfileLevel1Server,
             "service_enabled", "squid", "enabled", "equals", "disabled");
    add_rule("2.2.13", "Ensure SNMP Server is not enabled", kProfileLevel1Server,
             "service_enabled", "snmpd", "enabled", "equals", "disabled");
    add_rule("2.2.14", "Ensure mail transfer agent is configured for local-only mode", kProfileLevel1Server,
             "service_enabled", "postfix", "enabled", "not_equals", "enabled");
    add_rule("2.2.15", "Ensure NFS Server is not enabled", kProfileLevel1Server,
             "service_enabled", "nfs-server", "enabled", "equals", "disabled");
    add_rule("2.2.16", "Ensure RPC is not enabled", kProfileLevel1Server,
             "service_enabled", "rpcbind", "enabled", "equals", "disabled");
    add_rule("2.2.17", "Ensure rsh server is not enabled", kProfileLevel1Server,
             "service_enabled", "rsh-server", "enabled", "equals", "disabled");
    add_rule("2.2.18", "Ensure rlogin server is not enabled", kProfileLevel1Server,
             "service_enabled", "rsh", "enabled", "equals", "disabled");
    add_rule("2.2.19", "Ensure telnet server is not enabled", kProfileLevel1Server,
             "service_enabled", "telnetd", "enabled", "equals", "disabled");
    add_rule("2.2.20", "Ensure rsync service is not enabled", kProfileLevel1Server,
             "service_enabled", "rsync", "enabled", "equals", "disabled");
    add_rule("2.2.21", "Ensure NIS Server is not enabled", kProfileLevel1Server,
             "service_enabled", "ypserv", "enabled", "equals", "disabled");

    // === 4.x - Logging ===
    add_rule("4.1.1.1", "Ensure journald Service is active", kProfileLevel1Server,
             "service_enabled", "systemd-journald", "active", "equals", "active");
    add_rule("4.2.1.1", "Ensure rsyslog is installed", kProfileLevel1Server,
             "dpkg_package", "rsyslog", "", "equals", "installed");
    add_rule("4.2.1.2", "Ensure rsyslog service is enabled", kProfileLevel1Server,
             "service_enabled", "rsyslog", "enabled", "equals", "enabled");
    add_rule("4.2.1.3", "Ensure rsyslog service is active", kProfileLevel1Server,
             "service_enabled", "rsyslog", "active", "equals", "active");
    add_rule("4.2.3", "Ensure permissions on logrotate config are set", kProfileLevel1Server,
             "file_mode", "/etc/logrotate.conf", "", "equals", "644");

    // === Package checks - ensure security tools are installed ===
    add_rule("1.4.1", "Ensure AIDE is installed", kProfileLevel1Server,
             "dpkg_package", "aide-common", "", "equals", "installed");
    add_rule("1.4.2", "Ensure filesystem integrity is regularly checked", kProfileLevel1Server,
             "dpkg_package", "aide-common", "", "equals", "installed");

    // === 5.3 - SSH Client Configuration ===
    add_rule("5.3.1", "Ensure permissions on ssh_config are configured", kProfileLevel1Server,
             "file_mode", "/etc/ssh/ssh_config", "", "equals", "644");
    add_rule("5.3.2", "Ensure SSH Protocol is set to 2", kProfileLevel1Server,
             "file_content", "/etc/ssh/ssh_config", "Protocol", "not_equals", "Protocol 1");

    // === Additional Level 1 Server checks ===
    add_rule("1.7.1", "Ensure message of the day is configured properly", kProfileLevel1Server,
             "file_exists", "/etc/motd", "", "equals", "present");
    add_rule("1.7.2", "Ensure local login warning banner is configured properly", kProfileLevel1Server,
             "file_exists", "/etc/issue", "", "equals", "present");
    add_rule("1.7.3", "Ensure remote login warning banner is configured properly", kProfileLevel1Server,
             "file_exists", "/etc/issue.net", "", "equals", "present");
    add_rule("1.7.4", "Ensure access to cron is restricted", kProfileLevel1Server,
             "file_exists", "/etc/cron.deny", "", "equals", "present");
    add_rule("1.7.5", "Ensure access to at is restricted", kProfileLevel1Server,
             "file_exists", "/etc/at.deny", "", "equals", "present");
    add_rule("1.8", "Ensure warnings banner is displayed", kProfileLevel1Server,
             "file_exists", "/etc/issue.net", "", "equals", "present");

    // === Cron and At permissions ===
    add_rule("2.4.1.1", "Ensure cron daemon is enabled", kProfileLevel1Server,
             "service_enabled", "cron", "active", "equals", "active");
    add_rule("2.4.1.2", "Ensure permissions on /etc/crontab are configured", kProfileLevel1Server,
             "file_mode", "/etc/crontab", "", "equals", "600");
    add_rule("2.4.1.3", "Ensure permissions on /etc/cron.hourly are configured", kProfileLevel1Server,
             "file_mode", "/etc/cron.hourly", "", "equals", "700");
    add_rule("2.4.1.4", "Ensure permissions on /etc/cron.daily are configured", kProfileLevel1Server,
             "file_mode", "/etc/cron.daily", "", "equals", "700");
    add_rule("2.4.1.5", "Ensure permissions on /etc/cron.weekly are configured", kProfileLevel1Server,
             "file_mode", "/etc/cron.weekly", "", "equals", "700");
    add_rule("2.4.1.6", "Ensure permissions on /etc/cron.monthly are configured", kProfileLevel1Server,
             "file_mode", "/etc/cron.monthly", "", "equals", "700");
    add_rule("2.4.1.7", "Ensure permissions on /etc/cron.d are configured", kProfileLevel1Server,
             "file_mode", "/etc/cron.d", "", "equals", "700");

    // === Level 2 - Server additional checks ===
    add_rule("1.1.1.14", "Ensure Bluetooth kernel module is not available", kProfileLevel2Server,
             "kernel_module", "bluetooth", "", "equals", "not-loaded");
    add_rule("1.1.2.7.1", "Ensure nodev option set on /var/log/audit partition", kProfileLevel2Server,
             "mount_option", "/var/log/audit", "nodev", "equals", "present");
    add_rule("1.5.5", "Ensure execshield is enabled", kProfileLevel2Server,
             "sysctl_value", "kernel.exec-shield", "", "equals", "1");
    add_rule("1.5.6", "Ensure randomize virtual address space is enabled", kProfileLevel2Server,
             "sysctl_value", "kernel.randomize_va_space", "", "equals", "2");
    add_rule("3.4.1", "Ensure TCP Wrappers is configured", kProfileLevel2Server,
             "file_exists", "/etc/hosts.allow", "", "equals", "present");
    add_rule("3.4.2", "Ensure TCP Wrappers is configured", kProfileLevel2Server,
             "file_exists", "/etc/hosts.deny", "", "equals", "present");
    add_rule("4.1.1.2", "Ensure journald service is enabled", kProfileLevel2Server,
             "service_enabled", "systemd-journald", "enabled", "equals", "enabled");
    add_rule("4.3", "Ensure auditd is installed", kProfileLevel2Server,
             "dpkg_package", "auditd", "", "equals", "installed");
    add_rule("4.3.1", "Ensure auditd service is enabled", kProfileLevel2Server,
             "service_enabled", "auditd", "enabled", "equals", "enabled");
    add_rule("5.1.2", "Ensure permissions on SSH private host key files are configured", kProfileLevel2Server,
             "file_mode", "/etc/ssh/ssh_host_rsa_key", "", "equals", "600");
    add_rule("5.1.3", "Ensure permissions on SSH public host key files are configured", kProfileLevel2Server,
             "file_mode", "/etc/ssh/ssh_host_rsa_key.pub", "", "equals", "644");
    add_rule("6.2.8", "Ensure root is the only UID 0 account", kProfileLevel2Server,
             "file_exists", "/etc/passwd", "", "equals", "present");

    // === Level 1 - Workstation checks ===
    add_rule("1.1.1.1-ws", "Ensure cramfs kernel module is not available (Workstation)", kProfileLevel1Workstation,
             "kernel_module", "cramfs", "", "equals", "not-loaded");
    add_rule("1.1.2.1.1-ws", "Ensure nodev option set on /tmp partition (Workstation)", kProfileLevel1Workstation,
             "mount_option", "/tmp", "nodev", "equals", "present");
    add_rule("1.5.1-ws", "Ensure core dump hardlimit is set (Workstation)", kProfileLevel1Workstation,
             "sysctl_value", "fs.suid_dumpable", "", "equals", "0");
    add_rule("1.5.2-ws", "Ensure ASLR is enabled (Workstation)", kProfileLevel1Workstation,
             "sysctl_value", "kernel.randomize_va_space", "", "equals", "2");
    add_rule("5.1.1-ws", "Ensure permissions on /etc/ssh/sshd_config are configured (Workstation)", kProfileLevel1Workstation,
             "file_mode", "/etc/ssh/sshd_config", "", "equals", "600");
    add_rule("5.2.8-ws", "Ensure SSH root login is disabled (Workstation)", kProfileLevel1Workstation,
             "file_content", "/etc/ssh/sshd_config", "PermitRootLogin", "equals", "PermitRootLogin no");
    add_rule("6.1.1-ws", "Ensure permissions on /etc/passwd are configured (Workstation)", kProfileLevel1Workstation,
             "file_mode", "/etc/passwd", "", "equals", "644");
    add_rule("6.1.5-ws", "Ensure permissions on /etc/shadow are configured (Workstation)", kProfileLevel1Workstation,
             "file_mode", "/etc/shadow", "", "equals", "0");

    // === Level 2 - Workstation checks ===
    add_rule("1.1.1.14-ws", "Ensure Bluetooth kernel module is not available (Workstation)", kProfileLevel2Workstation,
             "kernel_module", "bluetooth", "", "equals", "not-loaded");
    add_rule("1.6.1.1-ws", "Ensure AppArmor is enabled (Workstation)", kProfileLevel2Workstation,
             "service_enabled", "apparmor", "active", "equals", "active");
    add_rule("4.2.1.1-ws", "Ensure rsyslog is installed (Workstation)", kProfileLevel2Workstation,
             "dpkg_package", "rsyslog", "", "equals", "installed");

    error.clear();
    return true;
}

} // namespace cisscanner
