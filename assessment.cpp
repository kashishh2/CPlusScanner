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
                                         "dpkg_package", "mount_option"}) ||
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

} // namespace cisscanner
