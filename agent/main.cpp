#include "protocol.hpp"

#include <exception>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <sstream>
#include <string>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
std::string os_name() {
#ifdef _WIN32
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#elif defined(__linux__)
    return "Linux";
#elif defined(__FreeBSD__)
    return "FreeBSD";
#else
    return "Unknown";
#endif
}

std::string arch_name() {
#if defined(_M_X64) || defined(__x86_64__)
    return "x86_64";
#elif defined(_M_ARM64) || defined(__aarch64__)
    return "arm64";
#elif defined(_M_IX86) || defined(__i386__)
    return "x86";
#else
    return "unknown";
#endif
}

std::string host_name() {
#ifdef _WIN32
    wchar_t wide_name[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD length = MAX_COMPUTERNAME_LENGTH + 1;
    if (!GetComputerNameW(wide_name, &length)) {
        return "unknown";
    }

    const int bytes = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, wide_name, static_cast<int>(length),
        nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) {
        return "unknown";
    }

    std::string utf8(static_cast<std::size_t>(bytes), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide_name,
                            static_cast<int>(length), utf8.data(), bytes,
                            nullptr, nullptr) <= 0) {
        return "unknown";
    }
    return utf8;
#else
    char name[256]{};
    if (gethostname(name, sizeof(name) - 1) == 0) {
        return name;
    }
    return "unknown";
#endif
}

std::string os_release_value(const std::string& key) {
#ifdef __linux__
    std::ifstream input("/etc/os-release");
    std::string line;
    const std::string prefix = key + "=";
    while (std::getline(input, line)) {
        if (line.compare(0, prefix.size(), prefix) != 0) continue;
        std::string value = line.substr(prefix.size());
        if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') ||
                                  (value.front() == '\'' && value.back() == '\''))) {
            value = value.substr(1, value.size() - 2);
        }
        return value;
    }
#else
    (void)key;
#endif
    return "unknown";
}

bool valid_id(const std::string& value) {
    if (value.empty() || value.size() > 64) {
        return false;
    }
    for (const unsigned char c : value) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-')) {
            return false;
        }
    }
    return true;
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

std::string collect_value(const std::string& collector,
                          const std::string& argument,
                          const std::string& secondary,
                          bool& ok,
                          std::string& error) {
    ok = false;
    if (os_name() != "Linux") {
        error = "This collector is currently supported only on Linux.";
        return {};
    }
    if (!safe_collector_argument(argument) ||
        (!secondary.empty() && !safe_collector_argument(secondary))) {
        error = "Collector arguments contain unsupported characters.";
        return {};
    }
    if (collector == "file_exists") {
        if (argument.front() != '/') {
            error = "File path must be absolute.";
            return {};
        }
        std::error_code ec;
        const bool exists = std::filesystem::exists(argument, ec);
        if (ec) { error = "Could not inspect the requested file path."; return {}; }
        ok = true;
        return exists ? "present" : "absent";
    }
    if (collector == "file_mode") {
#ifdef _WIN32
        error = "File mode collection is not supported on Windows.";
        return {};
#else
        if (argument.front() != '/') { error = "File path must be absolute."; return {}; }
        struct stat info{};
        if (stat(argument.c_str(), &info) != 0) {
            error = "Could not read permissions for the requested path.";
            return {};
        }
        char mode[8]{};
        snprintf(mode, sizeof(mode), "%o", static_cast<unsigned>(info.st_mode & 07777));
        ok = true;
        return mode;
#endif
    }
    if (collector == "sysctl_value") {
#ifdef __linux__
        if (argument.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.") != std::string::npos ||
            argument.find("..") != std::string::npos || argument.front() == '.' || argument.back() == '.') {
            error = "Invalid kernel parameter key.";
            return {};
        }
        std::string relative = argument;
        for (char& c : relative) if (c == '.') c = '/';
        const std::string path = "/proc/sys/" + relative;
        std::ifstream input(path);
        std::string value;
        if (!input || !std::getline(input, value)) {
            error = "Could not read the requested kernel parameter.";
            return {};
        }
        ok = true;
        return value;
#endif
    }
    if (collector == "dpkg_package") {
#ifdef __linux__
        if (argument.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+.-:") != std::string::npos) {
            error = "Invalid Debian package name.";
            return {};
        }
        std::ifstream input("/var/lib/dpkg/status");
        if (!input) { error = "Could not read dpkg package status."; return {}; }
        std::string line;
        std::string package;
        std::string status;
        const auto finish_record = [&]() { return package == argument && status == "install ok installed"; };
        while (std::getline(input, line)) {
            if (line.empty()) {
                if (finish_record()) { ok = true; return "installed"; }
                package.clear(); status.clear();
            } else if (line.compare(0, 9, "Package: ") == 0) package = line.substr(9);
            else if (line.compare(0, 8, "Status: ") == 0) status = line.substr(8);
        }
        if (finish_record()) { ok = true; return "installed"; }
        ok = true;
        return "not-installed";
#endif
    }
    if (collector == "mount_option") {
#ifdef __linux__
        if (argument.front() != '/' || secondary.empty()) {
            error = "Mount option collector needs an absolute mount path and option.";
            return {};
        }
        std::ifstream input("/proc/self/mounts");
        if (!input) { error = "Could not read mounted filesystem information."; return {}; }
        std::string source, mount_path, type, options;
        while (input >> source >> mount_path >> type >> options) {
            std::string ignored;
            std::getline(input, ignored);
            if (mount_path != argument) continue;
            std::istringstream option_stream(options);
            std::string option;
            while (std::getline(option_stream, option, ',')) {
                if (option == secondary) { ok = true; return "present"; }
            }
            ok = true;
            return "absent";
        }
        error = "The requested mount point was not found.";
        return {};
#endif
    }
    if (collector == "file_content") {
        // Read a specific line/pattern from a file. Returns the matching line or "not-found".
        if (argument.front() != '/') {
            error = "File path must be absolute.";
            return {};
        }
        std::ifstream input(argument);
        if (!input) {
            error = "Could not read the requested file.";
            return {};
        }
        std::string line;
        std::string result = "not-found";
        while (std::getline(input, line)) {
            // Skip comments and empty lines
            if (line.empty() || line[0] == '#') continue;
            // Check if line contains the secondary argument (the pattern to match)
            if (secondary.empty() || line.find(secondary) != std::string::npos) {
                result = line;
                break;
            }
        }
        ok = true;
        return result;
    }
    if (collector == "service_enabled") {
        // Check if a systemd service is enabled and/or active
#ifdef __linux__
        if (secondary.empty()) {
            error = "service_enabled requires a secondary argument: 'enabled', 'active', or 'both'.";
            return {};
        }
        // Validate service name (alphanumeric, dash, underscore, dot, @)
        for (unsigned char c : argument) {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '-' || c == '_' || c == '.' || c == '@')) {
                error = "Invalid service name.";
                return {};
            }
        }
        std::string status = "unknown";
        // Check enabled status via systemctl
        {
            std::string cmd = "systemctl is-enabled " + argument + " 2>/dev/null";
            FILE* pipe = popen(cmd.c_str(), "r");
            if (pipe) {
                char buffer[128]{};
                if (fgets(buffer, sizeof(buffer), pipe)) {
                    std::string enabled(buffer);
                    while (!enabled.empty() && (enabled.back() == '\n' || enabled.back() == '\r'))
                        enabled.pop_back();
                    if (enabled == "enabled") status = "enabled";
                    else if (enabled == "disabled") status = "disabled";
                    else status = enabled;
                }
                pclose(pipe);
            }
        }
        // Check active status via systemctl
        std::string active_status = "unknown";
        {
            std::string cmd = "systemctl is-active " + argument + " 2>/dev/null";
            FILE* pipe = popen(cmd.c_str(), "r");
            if (pipe) {
                char buffer[128]{};
                if (fgets(buffer, sizeof(buffer), pipe)) {
                    std::string active(buffer);
                    while (!active.empty() && (active.back() == '\n' || active.back() == '\r'))
                        active.pop_back();
                    active_status = active;
                }
                pclose(pipe);
            }
        }
        ok = true;
        if (secondary == "enabled") return status;
        if (secondary == "active") return active_status;
        if (secondary == "both") return status + "/" + active_status;
        error = "Invalid secondary argument for service_enabled. Use 'enabled', 'active', or 'both'.";
        return {};
#else
        error = "Service status collection is only supported on Linux.";
        return {};
#endif
    }
    if (collector == "kernel_module") {
        // Check if a kernel module is loaded
#ifdef __linux__
        for (unsigned char c : argument) {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '-' || c == '_')) {
                error = "Invalid kernel module name.";
                return {};
            }
        }
        std::ifstream lsmod("/proc/modules");
        if (!lsmod) {
            error = "Could not read /proc/modules.";
            return {};
        }
        std::string line;
        while (std::getline(lsmod, line)) {
            // Module name is the first field
            auto space = line.find(' ');
            if (space != std::string::npos) {
                std::string mod_name = line.substr(0, space);
                if (mod_name == argument) {
                    ok = true;
                    return "loaded";
                }
            }
        }
        ok = true;
        return "not-loaded";
#else
        error = "Kernel module check is only supported on Linux.";
        return {};
#endif
    }
    error = "Unknown collector type.";
    return {};
}
} // namespace

int main(int argc, char* argv[]) {
    try {
    std::string operation;
    std::string request_id;
    std::string collector;
    std::string collector_argument;
    std::string collector_secondary;
    bool request_id_seen = false;

    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];

        if (argument == "--ping" || argument == "--system-info" || argument == "--collect") {
            if (!operation.empty()) {
                std::cerr << "Specify exactly one operation.\n";
                return 2;
            }
            operation = argument;
        } else if (argument == "--collector" || argument == "--argument" ||
                   argument == "--secondary-argument" || argument == "--request-id") {
            if (argument == "--request-id" && request_id_seen) {
                std::cerr << "--request-id must be supplied once with a value.\n";
                return 2;
            }
            if (i + 1 >= argc) {
                std::cerr << argument << " requires a value.\n";
                return 2;
            }
            const std::string value = argv[++i];
            if (argument == "--collector") {
                if (!collector.empty()) return 2;
                collector = value;
            } else if (argument == "--argument") {
                if (!collector_argument.empty()) return 2;
                collector_argument = value;
            } else if (argument == "--secondary-argument") {
                if (!collector_secondary.empty()) return 2;
                collector_secondary = value;
            } else {
                request_id_seen = true;
                request_id = value;
                if (!valid_id(request_id)) {
                    std::cerr << "Invalid request ID.\n";
                    return 2;
                }
            }
        } else {
            std::cerr << "Unsupported argument: " << argument << '\n';
            return 2;
        }
    }

    if (operation.empty()) {
        std::cerr << "Usage: cisscanner-agent (--ping|--system-info|--collect) [options]\n";
        return 2;
    }
    if (operation == "--collect" && (collector.empty() || collector_argument.empty() || !request_id_seen)) {
        std::cerr << "--collect requires --collector, --argument, and --request-id.\n";
        return 2;
    }
    if (operation != "--collect" && (!collector.empty() || !collector_argument.empty() || !collector_secondary.empty())) {
        std::cerr << "Collector options require --collect.\n";
        return 2;
    }

    std::cout << "{\"protocol_version\":\"" << cisscanner::kProtocolVersion
              << "\",\"agent_version\":\"" << cisscanner::kAgentVersion
              << "\",\"status\":\"ok\",\"operation\":\""
              << (operation == "--ping" ? "ping" : operation == "--system-info" ? "system_info" : "collect")
              << "\",\"request_id\":\""
              << cisscanner::json_escape(request_id) << "\"";

    if (operation == "--system-info") {
        std::cout << ",\"system\":\"" << os_name()
                  << "\",\"architecture\":\"" << arch_name()
                  << "\",\"hostname\":\"" << cisscanner::json_escape(host_name()) << "\""
                  << ",\"os_id\":\"" << cisscanner::json_escape(os_release_value("ID"))
                  << "\",\"os_version\":\"" << cisscanner::json_escape(os_release_value("VERSION_ID")) << "\"";
    } else if (operation == "--collect") {
        bool collection_ok = false;
        std::string error;
        const std::string value = collect_value(collector, collector_argument,
                                                collector_secondary, collection_ok, error);
        std::cout << ",\"collector\":\"" << cisscanner::json_escape(collector)
                  << "\",\"collection_status\":\"" << (collection_ok ? "ok" : "error") << "\"";
        if (collection_ok) std::cout << ",\"value\":\"" << cisscanner::json_escape(value) << "\"";
        else std::cout << ",\"error\":\"" << cisscanner::json_escape(error) << "\"";
    }
    std::cout << "}\n";
    if (!std::cout) {
        std::cerr << "Failed to write the agent response to standard output.\n";
        return 4;
    }
    return 0;
    } catch (const std::bad_alloc&) {
        std::cerr << "Agent error: insufficient memory.\n";
        return 70;
    } catch (const std::exception& error) {
        std::cerr << "Agent error: " << error.what() << "\n";
        return 70;
    } catch (...) {
        std::cerr << "Agent error: unknown exception.\n";
        return 70;
    }
}
