#pragma once

#include <string>
#include <vector>

namespace cisscanner {

inline constexpr const char* kProfileLevel1Server = "Level 1 - Server";
inline constexpr const char* kProfileLevel2Server = "Level 2 - Server";
inline constexpr const char* kProfileLevel1Workstation = "Level 1 - Workstation";
inline constexpr const char* kProfileLevel2Workstation = "Level 2 - Workstation";

struct AssessmentRule {
    std::string id;
    std::string title;
    std::string profile;
    std::string collector;
    std::string argument;
    std::string secondary_argument;
    std::string operation;
    std::string expected;
    bool automated = true;
};

struct RulePack {
    std::string benchmark;
    std::string version;
    std::string target_os;
    std::string target_version;
    std::vector<AssessmentRule> rules;
};

enum class AssessmentStatus { Pass, Fail, Manual, NotEvaluated, Error };

struct AssessmentFinding {
    std::string id;
    std::string title;
    AssessmentStatus status = AssessmentStatus::Error;
    std::string evidence;
};

struct AssessmentResult {
    RulePack pack;
    std::string selected_profile;
    std::string target_hostname;
    std::string target_os;
    std::string target_version;
    bool completed = false;
    std::string message;
    std::vector<AssessmentFinding> findings;
};

struct AssessmentRequest {
    std::string host;
    std::string user;
    std::string identity_file;
    std::string known_hosts_file;
    std::string rule_pack_file;
    std::string profile;
    int port = 22;
    int timeout_seconds = 20;
    bool use_builtin_cis = false;  // Use built-in CIS Ubuntu 22.04 rules
};

bool load_rule_pack(const std::string& path, RulePack& pack, std::string& error);
bool load_builtin_cis_ubuntu_2204(RulePack& pack, std::string& error);
const char* assessment_status_name(AssessmentStatus status);
std::string render_assessment_report_html(const AssessmentResult& result);
bool save_assessment_report_html(const AssessmentResult& result,
                                 const std::string& path,
                                 std::string& error);

} // namespace cisscanner
