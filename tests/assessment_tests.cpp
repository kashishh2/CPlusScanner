#include "assessment.hpp"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

namespace {
int failures = 0;

void check(bool condition, const std::string& name) {
    if (!condition) {
        std::cerr << "FAIL: " << name << '\n';
        ++failures;
    }
}

std::string temporary_path(const char* suffix) {
    return std::string("cisscanner-assessment-test-") + suffix + ".tsv";
}

void write_pack(const std::string& path, const std::string& body) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << body;
}
} // namespace

int main(int argc, char** argv) {
    const std::string good_path = temporary_path("valid");
    write_pack(good_path,
        "CPLUSSCANNER_RULEPACK\t1\n"
        "benchmark\tLocal test rules\n"
        "version\t1\n"
        "target\tubuntu\t22.04\n"
        "rule\tTEST-001\tCheck os-release\tLevel 1 - Server\tfile_exists\t/etc/os-release\t\tequals\tpresent\tautomated\n"
        "rule\tTEST-002\tManual review\tLevel 2 - Server\t\t\t\tequals\t\tmanual\n");
    cisscanner::RulePack pack;
    std::string error;
    check(cisscanner::load_rule_pack(good_path, pack, error), "valid rule pack loads");
    check(pack.rules.size() == 2, "valid rule count");
    check(pack.target_os == "ubuntu" && pack.target_version == "22.04", "exact target metadata loaded");
    if (argc > 1) {
        cisscanner::RulePack example;
        check(cisscanner::load_rule_pack(argv[1], example, error), "repository demo rule pack loads");
        check(example.rules.size() == 4, "demo pack has one example rule for each profile");
        check(example.benchmark.find("not a CIS") != std::string::npos,
              "demo pack is clearly identified as non-CIS");
    }

    const std::string bad_path = temporary_path("invalid");
    write_pack(bad_path,
        "CPLUSSCANNER_RULEPACK\t1\n"
        "benchmark\tLocal test rules\n"
        "version\t1\n"
        "target\tubuntu\t22.04\n"
        "rule\tTEST-003\tReject shell command\tLevel 1 - Server\tshell\tid\t\tequals\t0\tautomated\n");
    check(!cisscanner::load_rule_pack(bad_path, pack, error), "arbitrary shell collector is rejected");

    cisscanner::AssessmentResult result;
    result.pack.benchmark = "Local <demo>";
    result.pack.version = "1";
    result.selected_profile = cisscanner::kProfileLevel1Server;
    result.target_hostname = "test-host";
    result.target_os = "ubuntu";
    result.target_version = "22.04";
    result.completed = true;
    result.findings.push_back({"TEST-001", "<script>alert(1)</script>",
                               cisscanner::AssessmentStatus::Pass, "value <unsafe>"});
    const std::string html = cisscanner::render_assessment_report_html(result);
    check(html.find("Local &lt;demo&gt;") != std::string::npos, "report escapes benchmark metadata");
    check(html.find("&lt;script&gt;") != std::string::npos, "report escapes rule title");
    check(html.find("value &lt;unsafe&gt;") != std::string::npos, "report escapes evidence");

    std::remove(good_path.c_str());
    std::remove(bad_path.c_str());
    return failures == 0 ? 0 : 1;
}
