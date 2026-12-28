#include "protocol.hpp"
#include "assessment_api.hpp"

#include <chrono>
#include <algorithm>
#include <cstdint>
#include <exception>
#include <iostream>
#include <new>
#include <limits>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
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
struct Options {
    std::string host;
    std::string user;
    std::string identity_file;
    std::string known_hosts_file;
    int port = 22;
    int timeout_seconds = 15;
};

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

bool parse_integer(const std::string& value, int& result) {
    if (value.empty()) return false;
    int parsed = 0;
    for (const unsigned char c : value) {
        if (c < '0' || c > '9') return false;
        const int digit = c - '0';
        if (parsed > (std::numeric_limits<int>::max() - digit) / 10) return false;
        parsed = parsed * 10 + digit;
    }
    result = parsed;
    return true;
}

bool parse_arguments(int argc, char** argv, Options& options) {
    bool host_seen = false;
    bool user_seen = false;
    bool identity_seen = false;
    bool port_seen = false;
    bool known_hosts_seen = false;
    bool timeout_seen = false;

    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (i + 1 >= argc) return false;
        const std::string value = argv[++i];

        if (argument == "--host" && !host_seen) {
            host_seen = true;
            options.host = value;
        } else if (argument == "--user" && !user_seen) {
            user_seen = true;
            options.user = value;
        } else if (argument == "--identity" && !identity_seen) {
            identity_seen = true;
            options.identity_file = value;
        } else if (argument == "--known-hosts" && !known_hosts_seen) {
            known_hosts_seen = true;
            options.known_hosts_file = value;
        } else if (argument == "--port" && !port_seen) {
            port_seen = true;
            if (!parse_integer(value, options.port)) return false;
        } else if (argument == "--timeout" && !timeout_seen) {
            timeout_seen = true;
            if (!parse_integer(value, options.timeout_seconds)) return false;
        } else {
            return false;
        }
    }

    return host_seen && user_seen && identity_seen &&
           valid_host(options.host) && valid_user(options.user) &&
           !options.identity_file.empty() &&
           (!known_hosts_seen || !options.known_hosts_file.empty()) &&
           options.port >= 1 && options.port <= 65535 &&
           options.timeout_seconds >= 1 && options.timeout_seconds <= 300;
}

std::string make_request_id() {
    static constexpr char hex[] = "0123456789abcdef";
    std::random_device random;
    std::string value = "req-";
    for (int i = 0; i < 16; ++i) {
        value += hex[random() & 0x0f];
    }
    return value;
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
        if (wide_argument.empty()) {
            std::cerr << "Invalid UTF-8 in SSH argument.\n";
            return false;
        }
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
    } catch (const std::exception& error) {
        std::cerr << "Could not start SSH output reader: " << error.what() << "\n";
        TerminateProcess(process.hProcess, 125);
        WaitForSingleObject(process.hProcess, INFINITE);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        CloseHandle(read_pipe);
        return false;
    }

    const DWORD wait_result = WaitForSingleObject(
        process.hProcess, static_cast<DWORD>(timeout_seconds * 1000));
    const DWORD wait_error = wait_result == WAIT_FAILED ? GetLastError() : ERROR_SUCCESS;
    if (wait_result == WAIT_TIMEOUT || wait_result == WAIT_FAILED) {
        TerminateProcess(process.hProcess, 124);
        WaitForSingleObject(process.hProcess, INFINITE);
    }

    DWORD exit_code = 1;
    const BOOL got_exit_code = GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    // Cancel a blocked read if an unexpected descendant retained the pipe.
    // On MinGW, native_handle() returns unsigned long long, not HANDLE.
#ifdef _WIN32
    CancelSynchronousIo(reinterpret_cast<HANDLE>(
        static_cast<unsigned long long>(reader.native_handle())));
#endif
    reader.join();
    CloseHandle(read_pipe);

    if (wait_result == WAIT_TIMEOUT) {
        std::cerr << "SSH timed out.\n";
        return false;
    }
    if (wait_result == WAIT_FAILED) {
        std::cerr << "Could not wait for SSH process (Windows error " << wait_error << ").\n";
        return false;
    }
    return wait_result == WAIT_OBJECT_0 && got_exit_code && exit_code == 0 && !output_too_large;
}
#else
bool run_ssh(const std::vector<std::string>& arguments, int timeout_seconds,
             std::string& output) {
    constexpr std::size_t kMaxResponseBytes = 65536;
    output.clear();
    output.reserve(kMaxResponseBytes);

    // Prepare argv before fork: only async-signal-safe work is done in the child.
    std::vector<char*> child_arguments;
    child_arguments.reserve(arguments.size() + 2);
    child_arguments.push_back(const_cast<char*>("ssh"));
    for (const auto& argument : arguments) {
        child_arguments.push_back(const_cast<char*>(argument.c_str()));
    }
    child_arguments.push_back(nullptr);

    int pipe_fds[2];
    if (pipe(pipe_fds) != 0) {
        std::cerr << "Could not create SSH output pipe.\n";
        return false;
    }

    const pid_t child = fork();
    if (child < 0) {
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        std::cerr << "Could not start SSH process.\n";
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
    const int flags = fcntl(pipe_fds[0], F_GETFL, 0);
    if (flags < 0 || fcntl(pipe_fds[0], F_SETFL, flags | O_NONBLOCK) < 0) {
        close(pipe_fds[0]);
        kill(child, SIGKILL);
        while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
        std::cerr << "Could not configure SSH output pipe.\n";
        return false;
    }

    bool output_too_large = false;
    bool pipe_open = true;
    bool child_finished = false;
    bool timed_out = false;
    int child_status = 0;
    char buffer[4096];
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(timeout_seconds);

    while (pipe_open || !child_finished) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) { timed_out = true; break; }

        if (pipe_open) {
            const auto remaining =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
            const int wait_ms = static_cast<int>(
                std::min<std::int64_t>(remaining.count(), 100));
            pollfd descriptor{pipe_fds[0], POLLIN | POLLHUP, 0};
            int poll_result;
            do {
                poll_result = poll(&descriptor, 1, wait_ms);
            } while (poll_result < 0 && errno == EINTR);

            if (poll_result < 0 || (descriptor.revents & POLLNVAL)) break;
            if (poll_result > 0 && (descriptor.revents & (POLLIN | POLLHUP | POLLERR))) {
                for (;;) {
                    const ssize_t count = read(pipe_fds[0], buffer, sizeof(buffer));
                    if (count > 0) {
                        const auto size = static_cast<std::size_t>(count);
                        if (output.size() + size <= kMaxResponseBytes) {
                            output.append(buffer, size);
                        } else {
                            output_too_large = true;
                        }
                        continue;
                    }
                    if (count == 0) pipe_open = false;
                    else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                        pipe_open = false;
                    break;
                }
            }
        } else if (!child_finished) {
            // Avoid spinning while waiting for the process after stdout has closed.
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
        std::cerr << (timed_out ? "SSH operation timed out.\n"
                                : "Could not monitor SSH process; terminated it.\n");
    } else if (pipe_open) {
        timed_out = true;
        std::cerr << "SSH exited but its output pipe did not close before the deadline.\n";
    }

    // Drain any bytes already buffered before closing the pipe.
    if (pipe_open) {
        for (;;) {
            const ssize_t count = read(pipe_fds[0], buffer, sizeof(buffer));
            if (count > 0) {
                const auto size = static_cast<std::size_t>(count);
                if (output.size() + size <= kMaxResponseBytes) output.append(buffer, size);
                else output_too_large = true;
            } else {
                break;
            }
        }
    }
    close(pipe_fds[0]);

    if (output_too_large) {
        std::cerr << "SSH response exceeded the 64 KiB safety limit.\n";
        return false;
    }
    return child_finished && !timed_out && !pipe_open &&
           WIFEXITED(child_status) && WEXITSTATUS(child_status) == 0;
}
#endif

bool valid_ping_response(const std::string& response,
                         const std::string& request_id) {
    const std::string expected =
        std::string("{\"protocol_version\":\"") + cisscanner::kProtocolVersion +
        "\",\"agent_version\":\"" + cisscanner::kAgentVersion +
        "\",\"status\":\"ok\",\"operation\":\"ping\","
        "\"request_id\":\"" + request_id + "\"}";
    return response == expected + "\n" || response == expected + "\r\n";
}

std::vector<std::string> build_ssh_arguments(const Options& options,
                                             const std::vector<std::string>& remote_arguments) {
    std::vector<std::string> arguments = {
        "-F", "none", "-T", "-i", options.identity_file, "-p", std::to_string(options.port),
        "-o", "BatchMode=yes", "-o", "IdentitiesOnly=yes",
        "-o", "StrictHostKeyChecking=yes", "-o", "PasswordAuthentication=no",
        "-o", "KbdInteractiveAuthentication=no", "-o", "PreferredAuthentications=publickey",
        "-o", "ConnectTimeout=" + std::to_string(options.timeout_seconds),
        "-o", "ConnectionAttempts=1", "-o", "ServerAliveInterval=5",
        "-o", "ServerAliveCountMax=2", "-o", "TCPKeepAlive=yes",
        "-o", "RequestTTY=no", "-o", "ClearAllForwardings=yes",
        "-o", "ControlMaster=no", "-o", "ControlPath=none"
    };
    if (!options.known_hosts_file.empty()) {
        arguments.push_back("-o");
        arguments.push_back("UserKnownHostsFile=" + options.known_hosts_file);
    }
    arguments.push_back(options.user + "@" + options.host);
    arguments.insert(arguments.end(), remote_arguments.begin(), remote_arguments.end());
    return arguments;
}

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

bool validate_agent_response(const std::string& response,
                             const std::string& operation,
                             const std::string& request_id) {
    std::size_t end = response.size();
    while (end > 0 && (response[end - 1] == '\n' || response[end - 1] == '\r')) --end;
    if (end < 2 || response[0] != '{' || response[end - 1] != '}' ||
        response.find('\n') < end || response.find('\r') < end) return false;
    std::string protocol, agent_version, status, received_operation, received_id;
    return json_string_field(response, "protocol_version", protocol) &&
           protocol == cisscanner::kProtocolVersion &&
           json_string_field(response, "agent_version", agent_version) && agent_version == cisscanner::kAgentVersion &&
           json_string_field(response, "status", status) && status == "ok" &&
           json_string_field(response, "operation", received_operation) && received_operation == operation &&
           json_string_field(response, "request_id", received_id) && received_id == request_id;
}
} // namespace

cisscanner::AssessmentResult cisscanner::run_assessment(const AssessmentRequest& request) {
    AssessmentResult result;
    result.selected_profile = request.profile;
    std::string error;
    
    // Load rule pack - either built-in CIS or external file
    if (request.use_builtin_cis) {
        if (!load_builtin_cis_ubuntu_2204(result.pack, error)) {
            result.message = error;
            return result;
        }
    } else {
        if (!load_rule_pack(request.rule_pack_file, result.pack, error)) {
            result.message = error;
            return result;
        }
    }
    if (request.host.empty() || request.user.empty() || request.identity_file.empty() ||
        request.port < 1 || request.port > 65535 || request.timeout_seconds < 1 ||
        request.timeout_seconds > 300 || request.profile.empty()) {
        result.message = "Connection settings or selected profile are invalid.";
        return result;
    }
    std::vector<const AssessmentRule*> selected_rules;
    for (const auto& rule : result.pack.rules) {
        if (rule.profile == request.profile) selected_rules.push_back(&rule);
    }
    if (selected_rules.empty()) {
        result.message = "The external rule pack has no rules for the selected profile.";
        return result;
    }

    Options options;
    options.host = request.host;
    options.user = request.user;
    options.identity_file = request.identity_file;
    options.known_hosts_file = request.known_hosts_file;
    options.port = request.port;
    options.timeout_seconds = request.timeout_seconds;
    if (!valid_host(options.host) || !valid_user(options.user)) {
        result.message = "Host or SSH username contains unsupported characters.";
        return result;
    }

    const std::string info_request = make_request_id();
    std::string response;
    if (!run_ssh(build_ssh_arguments(options, {"cisscanner-agent", "--system-info",
                                               "--request-id", info_request}),
                 options.timeout_seconds + 5, response) ||
        !validate_agent_response(response, "system_info", info_request) ||
        !json_string_field(response, "os_id", result.target_os) ||
        !json_string_field(response, "os_version", result.target_version) ||
        !json_string_field(response, "hostname", result.target_hostname)) {
        result.message = "Could not verify the target OS and version; assessment was not started.";
        return result;
    }
    if (result.target_os != result.pack.target_os || result.target_version != result.pack.target_version) {
        result.message = "Rule pack targets " + result.pack.target_os + " " + result.pack.target_version +
                         "; connected target is " + result.target_os + " " + result.target_version +
                         ". No rules were run.";
        for (const auto* rule : selected_rules) {
            result.findings.push_back({rule->id, rule->title, AssessmentStatus::NotEvaluated,
                                       "Target OS/version does not exactly match the rule pack."});
        }
        return result;
    }

    bool transport_failed = false;
    for (const auto* rule : selected_rules) {
        if (!rule->automated) {
            result.findings.push_back({rule->id, rule->title, AssessmentStatus::Manual,
                                       "This rule pack marks the check as manual; no automated collection was attempted."});
            continue;
        }
        if (transport_failed) {
            result.findings.push_back({rule->id, rule->title, AssessmentStatus::NotEvaluated,
                                       "Not attempted after an earlier SSH collection failure."});
            continue;
        }
        const std::string request_id = make_request_id();
        std::vector<std::string> remote = {"cisscanner-agent", "--collect", "--collector", rule->collector,
                                           "--argument", rule->argument};
        if (!rule->secondary_argument.empty()) {
            remote.push_back("--secondary-argument");
            remote.push_back(rule->secondary_argument);
        }
        remote.push_back("--request-id");
        remote.push_back(request_id);
        if (!run_ssh(build_ssh_arguments(options, remote), options.timeout_seconds + 5, response)) {
            result.findings.push_back({rule->id, rule->title, AssessmentStatus::Error,
                                       "SSH evidence collection failed; inspect controller diagnostics."});
            transport_failed = true;
            continue;
        }
        std::string collector, collection_status, observed, collection_error;
        if (!validate_agent_response(response, "collect", request_id) ||
            !json_string_field(response, "collector", collector) || collector != rule->collector ||
            !json_string_field(response, "collection_status", collection_status)) {
            result.findings.push_back({rule->id, rule->title, AssessmentStatus::Error,
                                       "Agent response did not match the expected collection protocol."});
            continue;
        }
        if (collection_status != "ok") {
            json_string_field(response, "error", collection_error);
            result.findings.push_back({rule->id, rule->title, AssessmentStatus::Error,
                                       collection_error.empty() ? "Agent could not collect the requested evidence." : collection_error});
            continue;
        }
        if (!json_string_field(response, "value", observed)) {
            result.findings.push_back({rule->id, rule->title, AssessmentStatus::Error,
                                       "Agent response omitted the collected evidence value."});
            continue;
        }
        const bool matches = rule->operation == "equals" ? observed == rule->expected
                                                          : observed != rule->expected;
        result.findings.push_back({rule->id, rule->title,
                                   matches ? AssessmentStatus::Pass : AssessmentStatus::Fail,
                                   rule->collector + "(" + rule->argument + ") = " + observed});
    }
    result.completed = true;
    result.message = transport_failed
        ? "Assessment finished with an SSH collection error; some checks were not evaluated."
        : "Assessment finished. Review Manual, Not evaluated, and Error findings separately.";
    return result;
}

int run_controller(int argc, char** argv) {
    Options options;
    if (!parse_arguments(argc, argv, options)) {
        std::cerr
            << "Usage: cisscanner-controller --host HOST --user USER "
               "--identity KEYFILE [--port 22] [--known-hosts FILE] "
               "[--timeout 15]\n";
        return 2;
    }

    const std::string request_id = make_request_id();
    std::vector<std::string> ssh_arguments = {
        "-F", "none",
        "-T",
        "-i", options.identity_file,
        "-p", std::to_string(options.port),
        "-o", "BatchMode=yes",
        "-o", "IdentitiesOnly=yes",
        "-o", "StrictHostKeyChecking=yes",
        "-o", "PasswordAuthentication=no",
        "-o", "KbdInteractiveAuthentication=no",
        "-o", "PreferredAuthentications=publickey",
        "-o", "ConnectTimeout=" + std::to_string(options.timeout_seconds),
        "-o", "ConnectionAttempts=1",
        "-o", "ServerAliveInterval=5",
        "-o", "ServerAliveCountMax=2",
        "-o", "TCPKeepAlive=yes",
        "-o", "RequestTTY=no",
        "-o", "ClearAllForwardings=yes",
        "-o", "ControlMaster=no",
        "-o", "ControlPath=none",
    };

    if (!options.known_hosts_file.empty()) {
        ssh_arguments.push_back("-o");
        ssh_arguments.push_back("UserKnownHostsFile=" + options.known_hosts_file);
    }

    ssh_arguments.push_back(options.user + "@" + options.host);
    ssh_arguments.insert(ssh_arguments.end(),
                         {"cisscanner-agent", "--ping", "--request-id", request_id});

    std::string response;
    if (!run_ssh(ssh_arguments, options.timeout_seconds + 5, response)) {
        std::cerr
            << "Connection failed. Check network access, SSH server status, "
               "key permissions, host-key trust, and that cisscanner-agent "
               "is executable in the remote account's PATH.\n";
        return 1;
    }

    if (!valid_ping_response(response, request_id)) {
        std::cerr
            << "SSH completed, but the agent response did not exactly match "
               "the expected protocol-v1 ping response.\n";
        return 3;
    }

    std::cout << "Connection successful. Protocol "
              << cisscanner::kProtocolVersion << ", agent "
              << cisscanner::kAgentVersion << ", request "
              << request_id << ".\n";
    return 0;
}

#ifndef CPLUSSCANNER_NO_MAIN
#ifdef _WIN32
namespace {
std::string wide_to_utf8(const wchar_t* value) {
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                           value, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1,
                            result.data(), length, nullptr, nullptr) <= 0) {
        return {};
    }
    result.pop_back();
    return result;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
    std::vector<std::string> utf8_arguments;
    std::vector<char*> argument_pointers;
    utf8_arguments.reserve(static_cast<std::size_t>(argc));
    argument_pointers.reserve(static_cast<std::size_t>(argc));

    for (int i = 0; i < argc; ++i) {
        std::string converted = wide_to_utf8(argv[i]);
        if (converted.empty()) {
            std::cerr << "Could not convert a command-line argument to UTF-8.\n";
            return 2;
        }
        utf8_arguments.push_back(std::move(converted));
    }
    for (auto& argument : utf8_arguments) {
        argument_pointers.push_back(argument.data());
    }
    return run_controller(argc, argument_pointers.data());
    } catch (const std::bad_alloc&) {
        std::cerr << "Fatal error: insufficient memory.\n";
        return 70;
    } catch (const std::exception& error) {
        std::cerr << "Fatal controller error: " << error.what() << "\n";
        return 70;
    } catch (...) {
        std::cerr << "Fatal controller error: unknown exception.\n";
        return 70;
    }
}
#else
int main(int argc, char** argv) {
    try {
        return run_controller(argc, argv);
    } catch (const std::bad_alloc&) {
        std::cerr << "Fatal error: insufficient memory.\n";
        return 70;
    } catch (const std::exception& error) {
        std::cerr << "Fatal controller error: " << error.what() << "\n";
        return 70;
    } catch (...) {
        std::cerr << "Fatal controller error: unknown exception.\n";
        return 70;
    }
}
#endif

#endif // CPLUSSCANNER_NO_MAIN
