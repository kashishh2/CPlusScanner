// CPlusScanner - Unified CIS Scanner Application
// Single executable: UI + Assessment Engine + Agent Listener
// Scans Ubuntu Linux VMs against CIS Benchmark v3.0.0
//
// Architecture: The host LISTENS for the agent to connect (reverse connection).
// The agent on the VM connects OUT to this host - no SSH needed on the VM.

#include "assessment.hpp"
#include "input_validation.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlrenderer3.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <fstream>
#include <future>
#include <iostream>
#include <mutex>
#include <queue>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#else
#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace {

// Global debug log file
std::ofstream debug_log;

void init_debug_log() {
    debug_log.open("cisscanner-debug.log", std::ios::out | std::ios::trunc);
    if (debug_log.is_open()) {
        debug_log << "=== CPlusScanner Debug Log ===" << std::endl;
        debug_log << "Started: " << __DATE__ << " " << __TIME__ << std::endl;
        debug_log << "================================" << std::endl << std::endl;
    }
}

void debug_log_message(const std::string& message) {
    std::cerr << message << std::endl;
    if (debug_log.is_open()) {
        debug_log << message << std::endl;
        debug_log.flush();
    }
}

// ============================================================
// Network Layer - Cross-platform socket helpers
// ============================================================

#ifdef _WIN32
using socket_t = SOCKET;
constexpr socket_t INVALID_SOCKET_VALUE = INVALID_SOCKET;
void close_socket(socket_t s) { closesocket(s); }
int socket_recv(socket_t s, char* buf, int len, int flags) { return recv(s, buf, len, flags); }
int socket_send(socket_t s, const char* buf, int len, int flags) { return send(s, buf, len, flags); }
#else
using socket_t = int;
constexpr socket_t INVALID_SOCKET_VALUE = -1;
void close_socket(socket_t s) { ::close(s); }
int socket_recv(socket_t s, char* buf, int len, int flags) { return ::recv(s, buf, len, flags); }
int socket_send(socket_t s, const char* buf, int len, int flags) { return ::send(s, buf, len, flags); }
#endif

void init_network() {
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
}

std::string get_local_ip() {
#ifdef _WIN32
    // Use GetAdaptersInfo to find local IP
    IP_ADAPTER_INFO* adapter_info = nullptr;
    DWORD buffer_size = 0;
    
    if (GetAdaptersInfo(adapter_info, &buffer_size) == ERROR_BUFFER_OVERFLOW) {
        adapter_info = (IP_ADAPTER_INFO*)malloc(buffer_size);
    }
    if (!adapter_info) return "127.0.0.1";
    
    std::string result = "127.0.0.1";
    if (GetAdaptersInfo(adapter_info, &buffer_size) == NO_ERROR) {
        for (PIP_ADAPTER_INFO adapter = adapter_info; adapter; adapter = adapter->Next) {
            if (adapter->Type == MIB_IF_TYPE_ETHERNET || adapter->Type == MIB_IF_TYPE_TOKENRING) {
                // Convert IP address string
                IP_ADDR_STRING* ip_addr = &adapter->IpAddressList;
                if (strcmp(ip_addr->IpAddress.String, "0.0.0.0") != 0) {
                    result = ip_addr->IpAddress.String;
                    break;
                }
            }
        }
    }
    free(adapter_info);
    return result;
#else
    struct ifaddrs* interfaces;
    if (getifaddrs(&interfaces) == -1) return "127.0.0.1";
    
    std::string result = "127.0.0.1";
    for (struct ifaddrs* ifa = interfaces; ifa != nullptr; ifa = ifa->ifa_next) {
        if (ifa->ifa_addr && ifa->ifa_addr->sa_family == AF_INET) {
            char addr[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &((struct sockaddr_in*)ifa->ifa_addr)->sin_addr, addr, sizeof(addr));
            if (strcmp(ifa->ifa_name, "lo") != 0 && strncmp(addr, "127.", 4) != 0) {
                result = addr;
                break;
            }
        }
    }
    freeifaddrs(interfaces);
    return result;
#endif
}

// ============================================================
// Agent Connection Manager
// ============================================================

struct AgentConnection {
    socket_t socket = INVALID_SOCKET_VALUE;
    bool connected = false;
    std::string remote_ip;
    std::string hostname;
    std::string agent_version;
    bool agent_ready = false;  // True after handshake is processed
    
    // Command/response handling
    std::mutex mutex;
    std::queue<std::string> response_queue;
    std::string pending_request_id;
    std::atomic<bool> waiting_for_response{false};
    
    void close() {
        std::lock_guard<std::mutex> lock(mutex);
        if (socket != INVALID_SOCKET_VALUE) {
            close_socket(socket);
            socket = INVALID_SOCKET_VALUE;
        }
        connected = false;
        agent_ready = false;
    }
};

class AgentListener {
public:
    AgentListener() = default;
    ~AgentListener() { stop(); }
    
    bool start(int port, std::string& error) {
        stop();
        port_ = port;
        
        listen_socket_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listen_socket_ == INVALID_SOCKET_VALUE) {
            error = "Failed to create socket";
            return false;
        }
        
        // Allow address reuse
        int opt = 1;
#ifdef _WIN32
        setsockopt(listen_socket_, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
#else
        setsockopt(listen_socket_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif
        
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(port);
        
        if (bind(listen_socket_, (sockaddr*)&addr, sizeof(addr)) < 0) {
            error = "Failed to bind to port " + std::to_string(port);
            close_socket(listen_socket_);
            listen_socket_ = INVALID_SOCKET_VALUE;
            return false;
        }
        
        if (listen(listen_socket_, 1) < 0) {
            error = "Failed to listen";
            close_socket(listen_socket_);
            listen_socket_ = INVALID_SOCKET_VALUE;
            return false;
        }
        
        running_ = true;
        accept_thread_ = std::thread(&AgentListener::accept_loop, this);
        return true;
    }
    
    void stop() {
        running_ = false;
        
        // Shut down client socket to unblock reader thread's recv()
        // Must hold mutex to safely read socket value
        {
            std::lock_guard<std::mutex> lock(connection_.mutex);
            if (connection_.socket != INVALID_SOCKET_VALUE) {
#ifdef _WIN32
                shutdown(connection_.socket, SD_BOTH);
#else
                shutdown(connection_.socket, SHUT_RDWR);
#endif
            }
        }
        
        // Close listen socket to unblock accept()
        if (listen_socket_ != INVALID_SOCKET_VALUE) {
#ifdef _WIN32
            shutdown(listen_socket_, SD_BOTH);
#else
            shutdown(listen_socket_, SHUT_RDWR);
#endif
        }
        
        // Join threads
        if (accept_thread_.joinable()) {
            accept_thread_.join();
        }
        if (reader_thread_.joinable()) {
            reader_thread_.join();
        }
        
        // Close sockets
        if (listen_socket_ != INVALID_SOCKET_VALUE) {
            close_socket(listen_socket_);
            listen_socket_ = INVALID_SOCKET_VALUE;
        }
        connection_.close();
    }
    
    bool is_running() const { return running_; }
    bool is_agent_connected() const { return connection_.connected; }
    const std::string& host_ip() const { return host_ip_; }
    int port() const { return port_; }
    
    // Send a command and wait for response
    bool send_command(const std::string& command, std::string& response, int timeout_ms = 10000) {
        if (!connection_.connected) {
            response = "Agent not connected";
            return false;
        }
        
        // Wait for agent to be ready (handshake processed)
        {
            std::lock_guard<std::mutex> lock(connection_.mutex);
            if (!connection_.agent_ready) {
                response = "Agent not ready (handshake not processed)";
                return false;
            }
        }
        
        // CRITICAL FIX: Extract request ID from command BEFORE acquiring lock
        // Format: "<operation> <request_id>" or "collect <collector> <arg> [secondary] <request_id>"
        std::string request_id;
        {
            std::istringstream iss(command);
            std::string op, arg1;
            iss >> op >> arg1;
            
            if (op == "collect") {
                // For collect: last token is request_id
                std::string token;
                while (iss >> token) {
                    request_id = token;  // Keep overwriting to get last token
                }
            } else {
                // For ping/system-info: second token is request_id
                request_id = arg1;
            }
        }
        
        // DEBUG: Log command being sent
        debug_log_message("[SCANNER] Sending command: " + command);
        debug_log_message("[SCANNER] Extracted request_id: " + request_id);
        
        // Now acquire lock for sending command
        std::unique_lock<std::mutex> lock(connection_.mutex);
        
        // CRITICAL FIX: Check socket is still valid before sending
        if (connection_.socket == INVALID_SOCKET_VALUE) {
            response = "Socket is invalid";
            return false;
        }
        
        // Send command with newline
        command_with_newline_ = command + "\n";
        int sent = socket_send(connection_.socket, command_with_newline_.c_str(), 
                               (int)command_with_newline_.size(), 0);
        if (sent <= 0) {
            response = "Failed to send command (socket error)";
            connection_.connected = false;
            return false;
        }
        
        debug_log_message("[SCANNER] Command sent successfully (" + std::to_string(sent) + " bytes)");
        
        // Release lock BEFORE waiting for response to avoid blocking reader thread
        lock.unlock();
        
        // Wait for response with matching request_id
        auto start = std::chrono::steady_clock::now();
        
        while (std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - start).count() < timeout_ms) {
            
            // Re-acquire lock to check queue
            lock.lock();
            
            // Check if reader thread has queued a response
            while (!connection_.response_queue.empty()) {
                std::string queued_response = connection_.response_queue.front();
                connection_.response_queue.pop();
                
                debug_log_message("[SCANNER] Checking queued response: " + queued_response);
                
                // Extract request_id from response
                std::string response_request_id;
                size_t pos = queued_response.find("\"request_id\":\"");
                if (pos != std::string::npos) {
                    pos += 14;  // Skip past "request_id":"
                    size_t end = queued_response.find('"', pos);
                    if (end != std::string::npos) {
                        response_request_id = queued_response.substr(pos, end - pos);
                    }
                }
                
                debug_log_message("[SCANNER] Response request_id: " + response_request_id + 
                                " vs expected: " + request_id);
                
                // If this is our response, return it
                if (response_request_id == request_id) {
                    response = queued_response;
                    debug_log_message("[SCANNER] Match found! Returning response");
                    return true;
                }
                
                // Otherwise, it's a stale response - discard it and continue checking
                // (This handles race conditions from previous commands)
            }
            
            // Check if connection is still alive
            if (!connection_.connected) {
                response = "Connection lost while waiting for response";
                return false;
            }
            
            // Release lock before sleeping to allow reader thread to queue responses
            lock.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        
        response = "Timeout waiting for response (request_id: " + request_id + ")";
        return false;
    }

private:
    void accept_loop() {
        while (running_) {
            sockaddr_in client_addr{};
            int addr_len = sizeof(client_addr);
            
            socket_t client = accept(listen_socket_, (sockaddr*)&client_addr, &addr_len);
            if (client == INVALID_SOCKET_VALUE) {
                if (!running_) break;
                continue;
            }
            
            // CRITICAL FIX: Join previous reader thread before closing connection
            if (reader_thread_.joinable()) {
                reader_thread_.join();
            }
            
            // Close previous connection if any (this acquires mutex internally)
            connection_.close();
            
            // CRITICAL FIX: Set connection fields under mutex to avoid race with reader thread
            {
                std::lock_guard<std::mutex> lock(connection_.mutex);
                connection_.socket = client;
                connection_.connected = true;
                connection_.agent_ready = false;  // Reset for new connection
                
                // Clear any stale responses from previous connection
                while (!connection_.response_queue.empty()) {
                    connection_.response_queue.pop();
                }
            }
            
            // Get remote IP (doesn't need mutex - local variable)
            char ip_str[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &client_addr.sin_addr, ip_str, sizeof(ip_str));
            connection_.remote_ip = ip_str;
            
            // Start new reader thread
            reader_thread_ = std::thread(&AgentListener::read_loop, this);
        }
    }
    
    void read_loop() {
        char buffer[4096];
        std::string partial;
        
        while (true) {
            // CRITICAL FIX: Check connection status AND get socket under same lock
            socket_t sock;
            {
                std::lock_guard<std::mutex> lock(connection_.mutex);
                if (!connection_.connected || !running_) break;
                sock = connection_.socket;
            }
            
            // Use local copy of socket - safe to use outside lock
            int bytes = socket_recv(sock, buffer, sizeof(buffer) - 1, 0);
            if (bytes > 0) {
                buffer[bytes] = '\0';
                partial.append(buffer, bytes);
                
                // Process complete lines
                size_t pos;
                while ((pos = partial.find('\n')) != std::string::npos) {
                    std::string line = partial.substr(0, pos);
                    partial = partial.substr(pos + 1);
                    
                    // Trim whitespace
                    size_t start = line.find_first_not_of(" \t\r\n");
                    size_t end = line.find_last_not_of(" \t\r\n");
                    if (start == std::string::npos) continue;  // Empty line
                    line = line.substr(start, end - start + 1);
                    
                    // Parse handshake or response
                    process_agent_message(line);
                }
            } else if (bytes == 0) {
                // Connection closed by peer
                break;
            } else {
                // Error or socket was shut down
                break;
            }
        }
        
        std::lock_guard<std::mutex> lock(connection_.mutex);
        connection_.connected = false;
    }
    
    void process_agent_message(const std::string& message) {
        // Simple JSON field extraction
        auto extract = [&](const std::string& key) -> std::string {
            std::string needle = "\"" + key + "\":\"";
            size_t pos = message.find(needle);
            if (pos == std::string::npos) return "";
            pos += needle.length();
            size_t end = message.find('"', pos);
            if (end == std::string::npos) return "";
            return message.substr(pos, end - pos);
        };
        
        std::string operation = extract("operation");
        
        // CRITICAL: Check for handshake BEFORE acquiring lock
        if (operation == "handshake") {
            connection_.agent_version = extract("agent_version");
            connection_.hostname = extract("hostname");
            
            debug_log_message("[SCANNER] Handshake received from agent: " + connection_.hostname + 
                            " (version: " + connection_.agent_version + ")");
            
            // Mark agent as ready AFTER processing handshake
            std::lock_guard<std::mutex> lock(connection_.mutex);
            connection_.agent_ready = true;
            
            // Send ACK back to agent to confirm handshake received
            std::string ack = "{\"operation\":\"handshake_ack\",\"status\":\"ok\"}\n";
            int sent = socket_send(connection_.socket, ack.c_str(), (int)ack.size(), 0);
            debug_log_message("[SCANNER] Sent handshake ACK to agent (" + std::to_string(sent) + " bytes)");
            
            // DO NOT queue handshake - it's not a command response
            return;
        }
        
        // DEBUG: Log what we received
        debug_log_message("[SCANNER] Received message: " + message);
        
        // Extract request_id from response for debugging
        std::string response_request_id;
        size_t pos = message.find("\"request_id\":\"");
        if (pos != std::string::npos) {
            pos += 14;  // Skip past "request_id":"
            size_t end = message.find('"', pos);
            if (end != std::string::npos) {
                response_request_id = message.substr(pos, end - pos);
            }
        }
        debug_log_message("[SCANNER] Extracted request_id: " + response_request_id);
        
        // Queue response for send_command to pick up
        std::lock_guard<std::mutex> lock(connection_.mutex);
        connection_.response_queue.push(message);
        debug_log_message("[SCANNER] Queued response. Queue size: " + std::to_string(connection_.response_queue.size()));
    }

    socket_t listen_socket_ = INVALID_SOCKET_VALUE;
    std::atomic<bool> running_{false};
    int port_ = 9420;
    std::string host_ip_;
    AgentConnection connection_;
    std::thread accept_thread_;
    std::thread reader_thread_;
    std::string command_with_newline_;
};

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

std::string make_request_id() {
    static constexpr char hex[] = "0123456789abcdef";
    std::random_device random;
    std::string value = "req-";
    for (int i = 0; i < 16; ++i) {
        value += hex[random() & 0x0f];
    }
    return value;
}

// ============================================================
// Agent Communication (via reverse connection)
// ============================================================

bool get_system_info(AgentListener& listener, std::string& os_id, std::string& os_version,
                     std::string& hostname, std::string& error) {
    const std::string request_id = make_request_id();
    std::string response;
    if (!listener.send_command("system-info " + request_id, response)) {
        error = response;  // Use the error message from send_command
        return false;
    }
    
    if (!json_string_field(response, "os_id", os_id)) {
        error = "Response missing os_id field";
        return false;
    }
    if (!json_string_field(response, "os_version", os_version)) {
        error = "Response missing os_version field";
        return false;
    }
    if (!json_string_field(response, "hostname", hostname)) {
        error = "Response missing hostname field";
        return false;
    }
    
    return true;
}

bool collect_value(AgentListener& listener,
                   const std::string& collector, const std::string& argument,
                   const std::string& secondary, std::string& value, std::string& error) {
    const std::string request_id = make_request_id();
    std::string response;
    
    std::string command = "collect " + collector + " " + argument;
    if (!secondary.empty()) {
        command += " " + secondary;
    }
    command += " " + request_id;
    
    if (!listener.send_command(command, response)) {
        error = response;  // Pass through the real error (timeout, disconnect, etc.)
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

cisscanner::AssessmentResult run_cis_assessment(AgentListener& listener,
                                                 const cisscanner::AssessmentRequest& request) {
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
    
    // Filter rules for selected profile
    std::vector<const cisscanner::AssessmentRule*> selected_rules;
    for (const auto& rule : result.pack.rules) {
        if (rule.profile == request.profile) selected_rules.push_back(&rule);
    }
    if (selected_rules.empty()) {
        result.message = "No rules for the selected profile.";
        return result;
    }
    
    // Get system info from agent
    std::string system_info_error;
    if (!get_system_info(listener, result.target_os, result.target_version, result.target_hostname, system_info_error)) {
        result.message = "Could not get system info from agent: " + system_info_error;
        return result;
    }
    
    // OS match check: Bypassed - rules are generic CIS criteria, not version-specific.
    // Run tests regardless of target OS/version; just note the difference for the user.
    if (result.target_os != result.pack.target_os || result.target_version != result.pack.target_version) {
        debug_log_message("[SCANNER] Note: running generic CIS checks; target " + result.target_os + " " +
                          result.target_version + " differs from rule pack default " +
                          result.pack.target_os + " " + result.pack.target_version);
        if (!result.message.empty()) result.message += " | ";
        result.message += "Running generic CIS assessment on " + result.target_os + " " +
                          result.target_version + " (rule pack defaults: " +
                          result.pack.target_os + " " + result.pack.target_version + ").";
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
                                       "Skipped after connection failure."});
            continue;
        }
        
        std::string value, collect_error;
        if (!collect_value(listener, rule->collector, rule->argument, rule->secondary_argument,
                           value, collect_error)) {
            // Only treat as a transport failure if the connection itself is broken.
            // Rule-level errors (collector failed, missing value, etc.) must NOT
            // abort the whole assessment - record the error and keep going.
            const bool transport_error =
                collect_error.find("Timeout") != std::string::npos ||
                collect_error.find("not connected") != std::string::npos ||
                collect_error.find("Connection lost") != std::string::npos ||
                collect_error.find("Socket is invalid") != std::string::npos;
            
            if (transport_error) {
                transport_failed = true;
                result.findings.push_back({rule->id, rule->title, cisscanner::AssessmentStatus::NotEvaluated,
                                           "Connection failure: " + collect_error});
            } else {
                result.findings.push_back({rule->id, rule->title, cisscanner::AssessmentStatus::Error,
                                           collect_error});
            }
            continue;
        }
        
        const bool matches = (rule->operation == "equals") ? (value == rule->expected) : (value != rule->expected);
        result.findings.push_back({rule->id, rule->title,
                                   matches ? cisscanner::AssessmentStatus::Pass : cisscanner::AssessmentStatus::Fail,
                                   rule->collector + "(" + rule->argument + ") = " + value});
    }
    
    result.completed = true;
    result.message = transport_failed
        ? "Assessment completed with some errors."
        : "Assessment completed successfully.";
    return result;
}

// ============================================================
// UI State and Rendering
// ============================================================

struct AppState {
    AgentListener listener;
    int listen_port = 9420;
    std::string host_ip;
    bool listener_running = false;
    std::string listener_error;
    
    std::string status = "Click 'Start Listening' to wait for agent connection.";
    
    int selected_profile = 0;
    char rule_pack_path[512] = "";
    char report_path[512] = "CIS-assessment-report.html";
    std::string assessment_status = "Connect an agent first.";
    bool assessment_running = false;
    bool use_builtin_cis = true;
    cisscanner::AssessmentResult assessment_result;
    std::future<cisscanner::AssessmentResult> assessment_task;
};

void start_listener(AppState& state) {
    if (state.listener_running) {
        state.listener.stop();
        state.listener_running = false;
        state.status = "Listener stopped.";
        return;
    }
    
    state.host_ip = get_local_ip();
    state.listener_error.clear();
    
    if (!state.listener.start(state.listen_port, state.listener_error)) {
        state.status = "Failed to start listener: " + state.listener_error;
        return;
    }
    
    state.listener_running = true;
    state.status = "Listening on port " + std::to_string(state.listen_port) + 
                   ". Run the agent on your VM: ./cisscanner-agent.sh " + state.host_ip;
}

void start_assessment(AppState& state) {
    if (!state.listener.is_agent_connected()) {
        state.assessment_status = "Wait for agent to connect first.";
        return;
    }
    
    static const char* profiles[] = {
        cisscanner::kProfileLevel1Server, cisscanner::kProfileLevel2Server,
        cisscanner::kProfileLevel1Workstation, cisscanner::kProfileLevel2Workstation
    };
    
    cisscanner::AssessmentRequest request;
    request.profile = profiles[state.selected_profile];
    request.use_builtin_cis = state.use_builtin_cis;
    request.rule_pack_file = state.rule_pack_path;
    
    state.assessment_running = true;
    state.assessment_result = {};
    state.assessment_status = "Running CIS assessment... This may take several minutes.";
    
    // Capture listener pointer for the async task
    AgentListener* listener_ptr = &state.listener;
    
    try {
        state.assessment_task = std::async(std::launch::async, [listener_ptr, request]() {
            return run_cis_assessment(*listener_ptr, request);
        });
    } catch (const std::exception& e) {
        state.assessment_running = false;
        state.assessment_status = std::string("Assessment failed to start: ") + e.what();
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

void render_connection_tab(AppState& state) {
    ImGui::SeparatorText("Agent Connection (Reverse Mode)");
    ImGui::Spacing();
    ImGui::TextWrapped("The agent on your VM connects OUT to this host. "
                       "No SSH configuration needed on the VM.");
    ImGui::Spacing();
    
    ImGui::Text("Host IP Address");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##hostip", const_cast<char*>(state.host_ip.c_str()), 64, 
                     ImGuiInputTextFlags_ReadOnly);
    
    ImGui::Spacing();
    ImGui::Text("Listen Port");
    ImGui::SetNextItemWidth(150);
    ImGui::InputInt("##port", &state.listen_port);
    
    ImGui::Spacing();
    
    if (!state.listener_running) {
        if (ImGui::Button("Start Listening", ImVec2(200, 45))) {
            start_listener(state);
        }
    } else {
        if (ImGui::Button("Stop Listening", ImVec2(200, 45))) {
            state.listener.stop();
            state.listener_running = false;
            state.status = "Listener stopped.";
        }
    }
    
    ImGui::SameLine();
    if (state.listener.is_agent_connected()) {
        ImGui::TextColored(ImVec4(0, 1, 0.5, 1), "AGENT CONNECTED");
    } else if (state.listener_running) {
        ImGui::TextColored(ImVec4(1, 1, 0, 1), "WAITING FOR AGENT...");
    } else {
        ImGui::TextColored(ImVec4(0.5, 0.5, 0.5, 1), "NOT LISTENING");
    }
    
    ImGui::Spacing();
    ImGui::TextWrapped("%s", state.status.c_str());
    
    if (state.listener.is_agent_connected()) {
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Text("Connected Agent:");
        ImGui::Text("  IP: %s", state.listener.is_agent_connected() ? "connected" : "");
        ImGui::Text("  Version: %s", "0.5.0");
    }
    
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextDisabled("Agent Setup Instructions:");
    ImGui::TextDisabled("1. Copy agent/cisscanner-agent.sh to the target VM");
    ImGui::TextDisabled("2. chmod +x cisscanner-agent.sh");
    ImGui::TextDisabled("3. Run: ./cisscanner-agent.sh %s", state.host_ip.c_str());
    ImGui::TextDisabled("   (No additional dependencies needed - uses bash built-in TCP)");
}

void render_assessment_tab(AppState& state) {
    ImGui::SeparatorText("Basic CIS Assessment");
    ImGui::Spacing();
    ImGui::TextWrapped("Run generic CIS Linux security assessment checks against the connected agent.");
    ImGui::Spacing();
    
    int rule_source = state.use_builtin_cis ? 0 : 1;
    ImGui::Text("Rule Source");
    if (ImGui::RadioButton("Built-in CIS rule pack", &rule_source, 0))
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
    ImGui::BeginDisabled(state.assessment_running || !state.listener.is_agent_connected());
    if (ImGui::Button("Run Assessment", ImVec2(200, 45))) start_assessment(state);
    ImGui::EndDisabled();
    
    if (!state.listener.is_agent_connected()) {
        ImGui::SameLine();
        ImGui::TextDisabled("(Agent not connected)");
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
    
    // Save report - directly below the generated report
    ImGui::Spacing();
    ImGui::Text("Report file path");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##report_path_assess", state.report_path, sizeof(state.report_path));
    ImGui::Spacing();
    ImGui::BeginDisabled(!state.assessment_result.completed);
    if (ImGui::Button("Save Report (HTML)", ImVec2(200, 40))) {
        std::string error;
        if (cisscanner::save_assessment_report_html(state.assessment_result, state.report_path, error)) {
            state.assessment_status = "Report saved: " + std::string(state.report_path);
        } else {
            state.assessment_status = "Save failed: " + error;
        }
    }
    ImGui::EndDisabled();
    if (!state.assessment_result.completed) {
        ImGui::SameLine();
        ImGui::TextDisabled("Run an assessment first to enable report export.");
    } else {
        ImGui::SameLine();
        ImGui::TextDisabled("Standalone HTML report for documentation.");
    }
}

void render_ui(AppState& state) {
    update_assessment_task(state);
    
    const ImVec2 display_size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(display_size);
    ImGui::Begin("CPlusScanner - CIS Linux Scanner", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    
    ImGui::Text("CPlusScanner");
    ImGui::SameLine();
    ImGui::TextDisabled("— Basic CIS Assessment Scanner");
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
    init_network();
    init_debug_log();
    
    debug_log_message("[SCANNER] Application starting...");
    
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        debug_log_message("[SCANNER] SDL_Init failed");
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
    state.host_ip = get_local_ip();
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
    
    // Cleanup
    state.listener.stop();
    
    if (state.assessment_task.valid()) state.assessment_task.wait();
    
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    
#ifdef _WIN32
    WSACleanup();
#endif
    
    return 0;
}