// CPlusScanner - Unified CIS Scanner Application
// Single executable: UI + Assessment Engine + SSH Controller
// Scans Ubuntu Linux VMs against CIS Benchmark v3.0.0

#include "assessment.hpp"
#include "input_validation.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlrenderer3.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

// ============================================================
// SSH Execution Layer
// ============================================================

std::string make_request_id() {
    static constexpr char hex[] = "0123456789abcdef";
    std::random_device random;
    std::string value = "req-";
    for (int i = 0; i < 16; ++i) {
        value += hex[random() & 0x0f];
    }
    return value;
}

bool valid_host(const std::string& value) {
    if (value.empty() || value.front() == '-') return false;
    for (const unsigned char c : value) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '-' ||
              c == '_' || c == ':' || c == '[' || c == ']' || c == '%')) {
            return false;
        }
    }
    return true;
}

bool valid_user(const std::string& value) {
    if (value.empty() || value.front() == '-') return false;
    for (const unsigned char c : value) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' ||
              c == '-' || c == '\\')) {
            return false;
        }
    }
    return true;
}

#ifdef _WIN32
std::wstring utf8_to_wide(const std::string& value) {
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                           value.c_str(), -1, nullptr, 0);
    if (length <= 0) return {};
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.c_str(), -1,
                            result.data(), length) <= 0) {
        return {};
    }
    result.pop_back();
    return result;
}

std::wstring quote_windows_argument(const std::wstring& argument) {
    std::wstring quoted = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
        } else if (character == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted += character;
            backslashes = 0;
        } else {
            quoted.append(backslashes, L'\\');
            backslashes = 0;
            quoted += character;
        }
    }
    quoted.append(backslashes * 2, L'\\');
    quoted += L'"';
    return quoted;
}

bool run_ssh(const std::vector<std::string>& arguments, int timeout_seconds,
             std::string& output) {
    constexpr std::size_t kMaxResponseBytes = 65536;
    output.clear();
    output.reserve(kMaxResponseBytes);

    std::wstring command = L"ssh";
    for (const auto& argument : arguments) {
        const std::wstring wide_argument = utf8_to_wide(argument);
        if (wide_argument.empty()) return false;
        command += L" " + quote_windows_argument(wide_argument);
    }

    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;

    if (!CreatePipe(&read_pipe, &write_pipe, &security, 0)) return false;
    if (!SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0)) {
        CloseHandle(read_pipe);
        CloseHandle(write_pipe);
        return false;
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = write_pipe;
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(
        nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
        nullptr, nullptr, &startup, &process);
    CloseHandle(write_pipe);

    if (!created) {
        CloseHandle(read_pipe);
        return false;
    }

    bool output_too_large = false;
    std::thread reader;
    try {
        reader = std::thread([&]() {
            char buffer[4096];
            DWORD bytes_read = 0;
            while (ReadFile(read_pipe, buffer, sizeof(buffer), &bytes_read, nullptr) &&
                   bytes_read > 0) {
                if (bytes_read <= kMaxResponseBytes - output.size()) output.append(buffer, bytes_read);
                else output_too_large = true;
            }
        });
    } catch (...) {
        TerminateProcess(process.hProcess, 125);
        WaitForSingleObject(process.hProcess, INFINITE);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        CloseHandle(read_pipe);
        return false;
    }

    const DWORD wait_result = WaitForSingleObject(
        process.hProcess, static_cast<DWORD>(timeout_seconds * 1000));
    if (wait_result == WAIT_TIMEOUT || wait_result == WAIT_FAILED) {
        TerminateProcess(process.hProcess, 124);
        WaitForSingleObject(process.hProcess, INFINITE);
    }

    DWORD exit_code = 1;
    const BOOL got_exit_code = GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    reader.join();
    CloseHandle(read_pipe);

    if (wait_result == WAIT_TIMEOUT || wait_result == WAIT_FAILED) return false;
    return wait_result == WAIT_OBJECT_0 && got_exit_code && exit_code == 0 && !output_too_large;
}
#else
bool run_ssh(const std::vector<std::string>& arguments, int timeout_seconds,
             std::string& output) {
    constexpr std::size_t kMaxResponseBytes = 65536;
    output.clear();
    output.reserve(kMaxResponseBytes);

    std::vector<char*> child_arguments;
    child_arguments.reserve(arguments.size() + 2);
    child_arguments.push_back(const_cast<char*>("ssh"));
    for (const auto& argument : arguments) {
        child_arguments.push_back(const_cast<char*>(argument.c_str()));
    }
    child_arguments.push_back(nullptr);

    int pipe_fds[2];
    if (pipe(pipe_fds) != 0) return false;

    const pid_t child = fork();
    if (child < 0) {
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return false;
    }

    if (child == 0) {
        if (dup2(pipe_fds[1], STDOUT_FILENO) < 0) _exit(126);
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        execvp("ssh", child_arguments.data());
        _exit(127);
    }

    close(pipe_fds[1]);
    fcntl(pipe_fds[0], F_SETFL, fcntl(pipe_fds[0], F_GETFL, 0) | O_NONBLOCK);

    bool output_too_large = false;
    bool pipe_open = true;
    bool child_finished = false;
    bool timed_out = false;
    int child_status = 0;
    char buffer[4096];
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_seconds);

    while (pipe_open || !child_finished) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) { timed_out = true; break; }

        if (pipe_open) {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
            const int wait_ms = static_cast<int>(std::min<std::int64_t>(remaining.count(), 100));
            pollfd descriptor{pipe_fds[0], POLLIN | POLLHUP, 0};
            int poll_result;
            do { poll_result = poll(&descriptor, 1, wait_ms); } while (poll_result < 0 && errno == EINTR);

            if (poll_result < 0 || (descriptor.revents & POLLNVAL)) break;
            if (poll_result > 0 && (descriptor.revents & (POLLIN | POLLHUP | POLLERR))) {
                for (;;) {
                    const ssize_t count = read(pipe_fds[0], buffer, sizeof(buffer));
                    if (count > 0) {
                        const auto size = static_cast<std::size_t>(count);
                        if (output.size() + size <= kMaxResponseBytes) output.append(buffer, size);
                        else output_too_large = true;
                        continue;
                    }
                    if (count == 0) pipe_open = false;
                    else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) pipe_open = false;
                    break;
                }
            }
        } else if (!child_finished) {
            poll(nullptr, 0, 10);
        }

        if (!child_finished) {
            const pid_t waited = waitpid(child, &child_status, WNOHANG);
            if (waited == child) child_finished = true;
            else if (waited < 0 && errno != EINTR) break;
        }
    }

    if (!child_finished) {
        kill(child, SIGKILL);
        while (waitpid(child, &child_status, 0) < 0 && errno == EINTR) {}
    }

    close(pipe_fds[0]);
    if (output_too_large) return false;
    return child_finished && !timed_out && !pipe_open &&
           WIFEXITED(child_status) && WEXITSTATUS(child_status) == 0;
}
#endif

// ============================================================
// JSON Parsing
// ============================================================

bool json_string_field(const std::string& json, const std::string& key, std::string& value) {
    const std::string needle = "\"" + key + "\"";
    std::size_t position = json.find(needle);
    if (position == std::string::npos) return false;
    position = json.find(':', position + needle.size());
    if (position == std::string::npos) return false;
    ++position;
    while (position < json.size() && (json[position] == ' ' || json[position] == '\t')) ++position;
    if (position >= json.size() || json[position++] != '"') return false;
    value.clear();
    while (position < json.size()) {
        const char c = json[position++];
        if (c == '"') return true;
        if (c != '\\') { value += c; continue; }
        if (position >= json.size()) return false;
        const char escaped = json[position++];
        switch (escaped) {
            case '"': value += '"'; break;
            case '\\': value += '\\'; break;
            case '/': value += '/'; break;
            case 'b': value += '\b'; break;
            case 'f': value += '\f'; break;
            case 'n': value += '\n'; break;
            case 'r': value += '\r'; break;
            case 't': value += '\t'; break;
            default: return false;
        }
    }
    return false;
}

// ============================================================
// Agent Communication
// ============================================================

std::string agent_script_name() {
    // The agent script name on the remote VM
    return "cisscanner-agent.sh";
}

std::vector<std::string> build_ssh_arguments(const std::string& host, const std::string& user,
                                             const std::string& identity_file,
                                             const std::string& known_hosts_file,
                                             int port, int timeout_seconds,
                                             const std::vector<std::string>& remote_command) {
    std::vector<std::string> arguments = {
        "-F", "none", "-T", "-i", identity_file, "-p", std::to_string(port),
        "-o", "BatchMode=yes", "-o", "IdentitiesOnly=yes",
        "-o", "StrictHostKeyChecking=accept-new", "-o", "PasswordAuthentication=no",
        "-o", "KbdInteractiveAuthentication=no", "-o", "PreferredAuthentications=publickey",
        "-o", "ConnectTimeout=" + std::to_string(timeout_seconds),
        "-o", "ConnectionAttempts=1", "-o", "ServerAliveInterval=5",
        "-o", "ServerAliveCountMax=2", "-o", "TCPKeepAlive=yes",
        "-o", "RequestTTY=no", "-o", "ClearAllForwardings=yes",
        "-o", "ControlMaster=no", "-o", "ControlPath=none"
    };
    if (!known_hosts_file.empty()) {
        arguments.push_back("-o");
        arguments.push_back("UserKnownHostsFile=" + known_hosts_file);
    }
    arguments.push_back(user + "@" + host);
    arguments.insert(arguments.end(), remote_command.begin(), remote_command.end());
    return arguments;
}

bool ping_agent(const std::string& host, const std::string& user,
                const std::string& identity_file, const std::string& known_hosts,
                int port, int timeout, std::string& response) {
    const std::string request_id = make_request_id();
    auto args = build_ssh_arguments(host, user, identity_file, known_hosts, port, timeout,
        {agent_script_name(), "ping", request_id});
    return run_ssh(args, timeout + 5, response);
}

bool get_system_info(const std::string& host, const std::string& user,
                     const std::string& identity_file, const std::string& known_hosts,
                     int port, int timeout, std::string& os_id, std::string& os_version,
                     std::string& hostname) {
    const std::string request_id = make_request_id();
    std::string response;
    auto args = build_ssh_arguments(host, user, identity_file, known_hosts, port, timeout,
        {agent_script_name(), "system-info", request_id});
    if (!run_ssh(args, timeout + 5, response)) return false;
    return json_string_field(response, "os_id", os_id) &&
           json_string_field(response, "os_version", os_version) &&
           json_string_field(response, "hostname", hostname);
}

bool collect_value(const std::string& host, const std::string& user,
                   const std::string& identity_file, const std::string& known_hosts,
                   int port, int timeout,
                   const std::string& collector, const std::string& argument,
                   const std::string& secondary, std::string& value, std::string& error) {
    const std::string request_id = make_request_id();
    std::string response;
    
    std::vector<std::string> remote_cmd = {agent_script_name(), "collect", collector, argument};
    if (!secondary.empty()) {
        remote_cmd.push_back(secondary);
    }
    remote_cmd.push_back(request_id);
    
    auto args = build_ssh_arguments(host, user, identity_file, known_hosts, port, timeout, remote_cmd);
    if (!run_ssh(args, timeout + 5, response)) {
        error = "SSH connection failed";
        return false;
    }
    
    std::string collection_status;
    if (!json_string_field(response, "collection_status", collection_status)) {
        error = "Invalid agent response";
        return false;
    }
    
    if (collection_status == "ok") {
        if (!json_string_field(response, "value", value)) {
            error = "Agent response missing value";
            return false;
        }
        return true;
    } else {
        json_string_field(response, "error", error);
        if (error.empty()) error = "Collection failed";
        return false;
    }
}

// ============================================================
// Assessment Runner
// ============================================================

cisscanner::AssessmentResult run_cis_assessment(const cisscanner::AssessmentRequest& request) {
    cisscanner::AssessmentResult result;
    result.selected_profile = request.profile;
    std::string error;
    
    // Load rule pack
    if (request.use_builtin_cis) {
        if (!cisscanner::load_builtin_cis_ubuntu_2204(result.pack, error)) {
            result.message = error;
            return result;
        }
    } else {
        if (!cisscanner::load_rule_pack(request.rule_pack_file, result.pack, error)) {
            result.message = error;
            return result;
        }
    }
    
    // Validate connection params
    if (request.host.empty() || request.user.empty() || request.identity_file.empty() ||
        request.port < 1 || request.port > 65535 || request.timeout_seconds < 1 ||
        request.timeout_seconds > 300 || request.profile.empty()) {
        result.message = "Connection settings or selected profile are invalid.";
        return result;
    }
    
    if (!valid_host(request.host) || !valid_user(request.user)) {
        result.message = "Host or SSH username contains unsupported characters.";
        return result;
    }
    
    // Filter rules for selected profile
    std::vector<const cisscanner::AssessmentRule*> selected_rules;
    for (const auto& rule : result.pack.rules) {
        if (rule.profile == request.profile) selected_rules.push_back(&rule);
    }
    if (selected_rules.empty()) {
        result.message = "No rules for the selected profile.";
        return result;
    }
    
    // Get system info from target
    if (!get_system_info(request.host, request.user, request.identity_file,
                         request.known_hosts_file, request.port, request.timeout_seconds,
                         result.target_os, result.target_version, result.target_hostname)) {
        result.message = "Could not connect to target or get system info. "
                         "Ensure the agent script is deployed and in PATH.";
        return result;
    }
    
    // Check OS match
    if (result.target_os != result.pack.target_os || result.target_version != result.pack.target_version) {
        result.message = "Target OS mismatch. Rule pack targets " + result.pack.target_os + " " +
                         result.pack.target_version + "; target is " + result.target_os + " " +
                         result.target_version;
        for (const auto* rule : selected_rules) {
            result.findings.push_back({rule->id, rule->title, cisscanner::AssessmentStatus::NotEvaluated,
                                       "Target OS/version does not match rule pack."});
        }
        return result;
    }
    
    // Run each rule
    bool transport_failed = false;
    for (const auto* rule : selected_rules) {
        if (!rule->automated) {
            result.findings.push_back({rule->id, rule->title, cisscanner::AssessmentStatus::Manual,
                                       "Manual check - requires human review."});
            continue;
        }
        if (transport_failed) {
            result.findings.push_back({rule->id, rule->title, cisscanner::AssessmentStatus::NotEvaluated,
                                       "Skipped after SSH failure."});
            continue;
        }
        
        std::string value, collect_error;
        if (!collect_value(request.host, request.user, request.identity_file,
                           request.known_hosts_file, request.port, request.timeout_seconds,
                           rule->collector, rule->argument, rule->secondary_argument,
                           value, collect_error)) {
            result.findings.push_back({rule->id, rule->title, cisscanner::AssessmentStatus::Error,
                                       collect_error});
            transport_failed = true;
            continue;
        }
        
        const bool matches = (rule->operation == "equals") ? (value == rule->expected) : (value != rule->expected);
        result.findings.push_back({rule->id, rule->title,
                                   matches ? cisscanner::AssessmentStatus::Pass : cisscanner::AssessmentStatus::Fail,
                                   rule->collector + "(" + rule->argument + ") = " + value});
    }
    
    result.completed = true;
    result.message = transport_failed
        ? "Assessment completed with some SSH errors."
        : "Assessment completed successfully.";
    return result;
}

// ============================================================
// UI State and Rendering
// ============================================================

struct ConnectionForm {
    char host[256] = "";
    char user[128] = "";
    char identity[512] = "";
    char port[8] = "22";
    char timeout[8] = "20";
    char known_hosts[512] = "";
};

enum class ConnectionState { NotConnected, Connecting, Connected, Failed };

struct AppState {
    ConnectionForm form;
    ConnectionState connection = ConnectionState::NotConnected;
    std::string status = "Enter the target VM IP and SSH key path, then click Connect.";
    std::future<int> connection_task;
    
    int selected_profile = 0;
    char rule_pack_path[512] = "";
    char report_path[512] = "CIS-assessment-report.html";
    std::string assessment_status = "Select a profile and click Run Assessment.";
    bool assessment_running = false;
    bool use_builtin_cis = true;
    cisscanner::AssessmentResult assessment_result;
    std::future<cisscanner::AssessmentResult> assessment_task;
};

bool non_empty(const char* value) { return value != nullptr && value[0] != '\0'; }

void start_connection(AppState& state) {
    if (!non_empty(state.form.host) || !non_empty(state.form.user) || !non_empty(state.form.identity)) {
        state.connection = ConnectionState::Failed;
        state.status = "Host, username, and private key path are required.";
        return;
    }
    
    int port = 0, timeout = 0;
    if (!cisscanner::parse_bounded_decimal(state.form.port, 1, 65535, port) ||
        !cisscanner::parse_bounded_decimal(state.form.timeout, 1, 300, timeout)) {
        state.connection = ConnectionState::Failed;
        state.status = "Port must be 1-65535, timeout 1-300 seconds.";
        return;
    }
    
    state.connection = ConnectionState::Connecting;
    state.status = "Connecting to target VM via SSH...";
    
    std::string host = state.form.host;
    std::string user = state.form.user;
    std::string identity = state.form.identity;
    std::string known_hosts = state.form.known_hosts;
    
    try {
        state.connection_task = std::async(std::launch::async,
            [host, user, identity, known_hosts, port, timeout]() -> int {
                std::string response;
                if (ping_agent(host, user, identity, known_hosts, port, timeout, response)) {
                    return 0; // success
                }
                return 1; // failure
            });
    } catch (const std::exception& e) {
        state.connection = ConnectionState::Failed;
        state.status = std::string("Connection failed: ") + e.what();
    }
}

void start_assessment(AppState& state) {
    if (state.connection != ConnectionState::Connected) {
        state.assessment_status = "Connect to the target VM first.";
        return;
    }
    if (!state.use_builtin_cis && !non_empty(state.rule_pack_path)) {
        state.assessment_status = "Provide a rule pack path or enable built-in CIS.";
        return;
    }
    
    static const char* profiles[] = {
        cisscanner::kProfileLevel1Server, cisscanner::kProfileLevel2Server,
        cisscanner::kProfileLevel1Workstation, cisscanner::kProfileLevel2Workstation
    };
    
    cisscanner::AssessmentRequest request;
    request.host = state.form.host;
    request.user = state.form.user;
    request.identity_file = state.form.identity;
    request.known_hosts_file = state.form.known_hosts;
    request.rule_pack_file = state.rule_pack_path;
    request.profile = profiles[state.selected_profile];
    request.use_builtin_cis = state.use_builtin_cis;
    
    if (!cisscanner::parse_bounded_decimal(state.form.port, 1, 65535, request.port) ||
        !cisscanner::parse_bounded_decimal(state.form.timeout, 1, 300, request.timeout_seconds)) {
        state.assessment_status = "Invalid port or timeout on Connection tab.";
        return;
    }
    
    state.assessment_running = true;
    state.assessment_result = {};
    state.assessment_status = "Running CIS assessment... This may take several minutes.";
    
    try {
        state.assessment_task = std::async(std::launch::async, [request]() {
            return run_cis_assessment(request);
        });
    } catch (const std::exception& e) {
        state.assessment_running = false;
        state.assessment_status = std::string("Assessment failed to start: ") + e.what();
    }
}

void update_connection_task(AppState& state) {
    if (state.connection != ConnectionState::Connecting || !state.connection_task.valid()) return;
    if (state.connection_task.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
    
    try {
        int result = state.connection_task.get();
        if (result == 0) {
            state.connection = ConnectionState::Connected;
            state.status = "Connected successfully! Ready to run assessment.";
        } else {
            state.connection = ConnectionState::Failed;
            state.status = "Connection failed. Check: VM is running, SSH is enabled, "
                           "key is correct, and agent script is deployed.";
        }
    } catch (...) {
        state.connection = ConnectionState::Failed;
        state.status = "Connection task failed with an error.";
    }
}

void update_assessment_task(AppState& state) {
    if (!state.assessment_running || !state.assessment_task.valid()) return;
    if (state.assessment_task.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
    
    try {
        state.assessment_result = state.assessment_task.get();
        state.assessment_status = state.assessment_result.message;
    } catch (const std::exception& e) {
        state.assessment_status = std::string("Assessment error: ") + e.what();
    } catch (...) {
        state.assessment_status = "Assessment failed with unknown error.";
    }
    state.assessment_running = false;
}

const char* connection_label(ConnectionState state) {
    switch (state) {
        case ConnectionState::Connecting: return "CONNECTING...";
        case ConnectionState::Connected: return "CONNECTED";
        case ConnectionState::Failed: return "FAILED";
        default: return "NOT CONNECTED";
    }
}

void render_connection_tab(AppState& state) {
    ImGui::SeparatorText("Target VM Connection");
    ImGui::Spacing();
    ImGui::TextWrapped("Connect to your Ubuntu VM. The agent script (cisscanner-agent.sh) must be "
                       "deployed on the VM and accessible in PATH or as a full command.");
    ImGui::Spacing();
    
    ImGui::Text("Host / IP Address");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##host", "e.g., 192.168.1.100", state.form.host, sizeof(state.form.host));
    
    ImGui::Text("SSH Username");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##user", "e.g., ubuntu, root", state.form.user, sizeof(state.form.user));
    
    ImGui::Text("Private Key Path");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##key", "e.g., C:\\Users\\you\\.ssh\\id_rsa or ~/.ssh/id_rsa",
                             state.form.identity, sizeof(state.form.identity));
    
    if (ImGui::BeginTable("conn_opts", 2, ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableNextColumn();
        ImGui::Text("SSH Port");
        ImGui::TableNextColumn();
        ImGui::Text("Timeout (sec)");
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##port", state.form.port, sizeof(state.form.port), ImGuiInputTextFlags_CharsDecimal);
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##timeout", state.form.timeout, sizeof(state.form.timeout), ImGuiInputTextFlags_CharsDecimal);
        ImGui::EndTable();
    }
    
    ImGui::Text("Known Hosts File (optional)");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##kh", "Leave blank for default", state.form.known_hosts, sizeof(state.form.known_hosts));
    
    ImGui::Spacing();
    const bool busy = (state.connection == ConnectionState::Connecting);
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Connect to VM", ImVec2(200, 40))) start_connection(state);
    ImGui::EndDisabled();
    
    ImGui::SameLine();
    ImGui::TextColored(
        state.connection == ConnectionState::Connected ? ImVec4(0, 1, 0.5, 1) :
        state.connection == ConnectionState::Failed ? ImVec4(1, 0.3, 0.3, 1) :
        ImVec4(0.7, 0.7, 0.7, 1),
        "%s", connection_label(state.connection));
    
    ImGui::Spacing();
    ImGui::TextWrapped("%s", state.status.c_str());
    
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextDisabled("Agent Deployment Instructions:");
    ImGui::TextDisabled("1. Copy agent/cisscanner-agent.sh to the target VM");
    ImGui::TextDisabled("2. chmod +x cisscanner-agent.sh");
    ImGui::TextDisabled("3. Move to /usr/local/bin/ or ensure it's in PATH");
    ImGui::TextDisabled("4. Ensure SSH key-based auth is configured");
}

void render_assessment_tab(AppState& state) {
    ImGui::SeparatorText("CIS Benchmark Assessment");
    ImGui::Spacing();
    ImGui::TextWrapped("Run CIS Ubuntu Linux 22.04 LTS Benchmark v3.0.0 checks against the connected VM.");
    ImGui::Spacing();
    
    int rule_source = state.use_builtin_cis ? 0 : 1;
    ImGui::Text("Rule Source");
    if (ImGui::RadioButton("Built-in CIS Ubuntu 22.04 LTS v3.0.0", &rule_source, 0))
        state.use_builtin_cis = true;
    ImGui::SameLine();
    if (ImGui::RadioButton("External rule pack file", &rule_source, 1))
        state.use_builtin_cis = false;
    ImGui::Spacing();
    
    if (state.use_builtin_cis) {
        ImGui::TextDisabled("Using built-in CIS controls (100+ checks across all sections)");
    } else {
        ImGui::Text("Rule pack file path");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##rp", "Path to .tsv rule pack", state.rule_pack_path, sizeof(state.rule_pack_path));
    }
    
    ImGui::Spacing();
    ImGui::Text("CIS Profile");
    static const char* profiles[] = {
        cisscanner::kProfileLevel1Server, cisscanner::kProfileLevel2Server,
        cisscanner::kProfileLevel1Workstation, cisscanner::kProfileLevel2Workstation
    };
    ImGui::SetNextItemWidth(350);
    ImGui::Combo("##profile", &state.selected_profile, profiles, IM_ARRAYSIZE(profiles));
    
    ImGui::Spacing();
    ImGui::BeginDisabled(state.assessment_running || state.connection != ConnectionState::Connected);
    if (ImGui::Button("Run Assessment", ImVec2(200, 45))) start_assessment(state);
    ImGui::EndDisabled();
    
    if (state.connection != ConnectionState::Connected) {
        ImGui::SameLine();
        ImGui::TextDisabled("(Connect first)");
    }
    
    ImGui::Spacing();
    ImGui::TextWrapped("%s", state.assessment_status.c_str());
    
    if (!state.assessment_result.completed) return;
    
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Text("Target: %s (%s %s)", state.assessment_result.target_hostname.c_str(),
                state.assessment_result.target_os.c_str(), state.assessment_result.target_version.c_str());
    
    // Count results
    int pass_count = 0, fail_count = 0, manual_count = 0, error_count = 0;
    for (const auto& f : state.assessment_result.findings) {
        switch (f.status) {
            case cisscanner::AssessmentStatus::Pass: pass_count++; break;
            case cisscanner::AssessmentStatus::Fail: fail_count++; break;
            case cisscanner::AssessmentStatus::Manual: manual_count++; break;
            case cisscanner::AssessmentStatus::Error: error_count++; break;
            default: break;
        }
    }
    
    ImGui::TextColored(ImVec4(0, 0.8, 0, 1), "Pass: %d", pass_count);
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, 0.2, 0.2, 1), "Fail: %d", fail_count);
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.7, 0.7, 0, 1), "Manual: %d", manual_count);
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.5, 0.5, 0.5, 1), "Error: %d", error_count);
    
    ImGui::BeginChild("findings_scroll", ImVec2(0, 300), true);
    if (ImGui::BeginTable("findings_table", 3,
        ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Rule ID", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 80.0f);
        ImGui::TableSetupColumn("Check / Evidence", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        
        for (const auto& finding : state.assessment_result.findings) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(finding.id.c_str());
            
            ImGui::TableNextColumn();
            const char* status_name = cisscanner::assessment_status_name(finding.status);
            ImVec4 color = ImVec4(0.5, 0.5, 0.5, 1);
            switch (finding.status) {
                case cisscanner::AssessmentStatus::Pass: color = ImVec4(0, 0.8, 0, 1); break;
                case cisscanner::AssessmentStatus::Fail: color = ImVec4(1, 0.2, 0.2, 1); break;
                case cisscanner::AssessmentStatus::Manual: color = ImVec4(0.8, 0.8, 0, 1); break;
                default: break;
            }
            ImGui::TextColored(color, "%s", status_name);
            
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s — %s", finding.title.c_str(), finding.evidence.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void render_report_tab(AppState& state) {
    ImGui::SeparatorText("Export Report");
    ImGui::Spacing();
    ImGui::TextWrapped("Save the assessment results as a standalone HTML report for documentation.");
    ImGui::Spacing();
    
    ImGui::Text("Output file path");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##report_path", state.report_path, sizeof(state.report_path));
    
    ImGui::Spacing();
    ImGui::BeginDisabled(!state.assessment_result.completed);
    if (ImGui::Button("Save HTML Report", ImVec2(200, 40))) {
        std::string error;
        if (cisscanner::save_assessment_report_html(state.assessment_result, state.report_path, error)) {
            state.assessment_status = "Report saved: " + std::string(state.report_path);
        } else {
            state.assessment_status = "Save failed: " + error;
        }
    }
    ImGui::EndDisabled();
    
    if (!state.assessment_result.completed) {
        ImGui::Spacing();
        ImGui::TextDisabled("Run an assessment first to enable report export.");
    } else {
        ImGui::Spacing();
        ImGui::Text("Benchmark: %s %s", state.assessment_result.pack.benchmark.c_str(),
                    state.assessment_result.pack.version.c_str());
        ImGui::Text("Profile: %s", state.assessment_result.selected_profile.c_str());
        ImGui::Text("Target: %s (%s %s)", state.assessment_result.target_hostname.c_str(),
                    state.assessment_result.target_os.c_str(),
                    state.assessment_result.target_version.c_str());
        ImGui::Text("Total checks: %zu", state.assessment_result.findings.size());
    }
}

void render_ui(AppState& state) {
    update_connection_task(state);
    update_assessment_task(state);
    
    const ImVec2 display_size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(display_size);
    ImGui::Begin("CPlusScanner - CIS Linux Scanner", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    
    ImGui::Text("CPlusScanner");
    ImGui::SameLine();
    ImGui::TextDisabled("— CIS Ubuntu 22.04 LTS v3.0.0 Scanner");
    ImGui::Separator();
    
    if (ImGui::BeginTabBar("tabs")) {
        if (ImGui::BeginTabItem("1. Connection")) {
            render_connection_tab(state);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("2. CIS Assessment")) {
            render_assessment_tab(state);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("3. Report")) {
            render_report_tab(state);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    
    ImGui::End();
}

void update_renderer_scale(SDL_Window* window, SDL_Renderer* renderer) {
    int window_width = 0, window_height = 0, pixel_width = 0, pixel_height = 0;
    SDL_GetWindowSize(window, &window_width, &window_height);
    SDL_GetWindowSizeInPixels(window, &pixel_width, &pixel_height);
    if (window_width > 0 && window_height > 0 && pixel_width > 0 && pixel_height > 0) {
        SDL_SetRenderScale(renderer,
                          static_cast<float>(pixel_width) / static_cast<float>(window_width),
                          static_cast<float>(pixel_height) / static_cast<float>(window_height));
    }
}

} // anonymous namespace

// ============================================================
// Main Entry Point
// ============================================================

int main(int, char**) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    
    SDL_Window* window = SDL_CreateWindow("CPlusScanner - CIS Linux Scanner",
        1200, 800, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        SDL_Log("SDL_CreateRenderer failed: %s", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    
    update_renderer_scale(window, renderer);
    
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.FontGlobalScale = 1.1f;
    ImGui::GetStyle().ScaleAllSizes(1.1f);
    
    if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer)) {
        SDL_Log("ImGui SDL3 init failed.");
        ImGui::DestroyContext();
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    
    if (!ImGui_ImplSDLRenderer3_Init(renderer)) {
        SDL_Log("ImGui SDLRenderer3 init failed.");
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    
    AppState state;
    bool running = true;
    
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) running = false;
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                event.window.windowID == SDL_GetWindowID(window)) running = false;
            if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED &&
                event.window.windowID == SDL_GetWindowID(window))
                update_renderer_scale(window, renderer);
            if (event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED &&
                event.window.windowID == SDL_GetWindowID(window))
                update_renderer_scale(window, renderer);
        }
        
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        render_ui(state);
        ImGui::Render();
        
        SDL_SetRenderDrawColor(renderer, 30, 30, 38, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }
    
    // Wait for background tasks
    if (state.connection_task.valid()) state.connection_task.wait();
    if (state.assessment_task.valid()) state.assessment_task.wait();
    
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}