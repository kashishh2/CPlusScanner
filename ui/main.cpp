#include "controller_api.hpp"
#include "assessment_api.hpp"
#include "input_validation.hpp"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlrenderer3.h>
#include <chrono>
#include <iostream>
#include <exception>
#include <future>
#include <string>
#include <utility>
#include <vector>

namespace {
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
    std::string status = "Enter the target VM and SSH key details.";
    int last_exit_code = -1;
    std::future<int> connection_task;
    int selected_profile = 0;
    char rule_pack_path[512] = "";
    char report_path[512] = "CPlusScanner-assessment.html";
    std::string assessment_status = "Choose a rule pack source to begin.";
    bool assessment_running = false;
    bool use_builtin_cis = true;  // Default to built-in CIS Ubuntu 22.04
    cisscanner::AssessmentResult assessment_result;
    std::future<cisscanner::AssessmentResult> assessment_task;
};
bool non_empty(const char* value) { return value != nullptr && value[0] != '\0'; }

bool parse_bounded_decimal(const char* value, int minimum, int maximum, int& result) {
    if (value == nullptr || value[0] == '\0') return false;
    return cisscanner::parse_bounded_decimal(value, minimum, maximum, result);
}

void start_connection(AppState& state) {
    if (!non_empty(state.form.host) || !non_empty(state.form.user) || !non_empty(state.form.identity)) {
        state.connection = ConnectionState::Failed;
        state.status = "Host, SSH username, and private-key path are required.";
        return;
    }
    int port = 0, timeout = 0;
    if (!parse_bounded_decimal(state.form.port, 1, 65535, port) ||
        !parse_bounded_decimal(state.form.timeout, 1, 300, timeout)) {
        state.connection = ConnectionState::Failed;
        state.status = "Port must be 1-65535 and timeout must be 1-300 seconds.";
        return;
    }
    std::vector<std::string> arguments = {
        "cisscanner-controller", "--host", state.form.host, "--user", state.form.user,
        "--identity", state.form.identity, "--port", std::to_string(port),
        "--timeout", std::to_string(timeout)
    };
    if (non_empty(state.form.known_hosts)) {
        arguments.push_back("--known-hosts");
        arguments.emplace_back(state.form.known_hosts);
    }
    state.connection = ConnectionState::Connecting;
    state.status = "Connecting with SSH public-key authentication and strict host-key checking...";
    state.last_exit_code = -1;
    try {
        state.connection_task = std::async(std::launch::async, [arguments = std::move(arguments)]() mutable {
            try {
                std::vector<char*> argv;
                argv.reserve(arguments.size());
                for (auto& argument : arguments) argv.push_back(argument.data());
                return run_controller(static_cast<int>(argv.size()), argv.data());
            } catch (const std::exception& error) {
                std::cerr << "Connection worker failed: " << error.what() << '\n';
                return 70;
            } catch (...) {
                std::cerr << "Connection worker failed with an unknown exception.\n";
                return 70;
            }
        });
    } catch (const std::exception& error) {
        state.connection = ConnectionState::Failed;
        state.status = std::string("Could not start connection worker: ") + error.what();
    }
}
const char* connection_label(ConnectionState state) {
    switch (state) {
        case ConnectionState::Connecting: return "CONNECTING";
        case ConnectionState::Connected: return "CONNECTED";
        case ConnectionState::Failed: return "FAILED";
        default: return "NOT CONNECTED";
    }
}
void render_connection(AppState& state) {
    ImGui::TextUnformatted("TARGET CONNECTION");
    ImGui::Separator();
    ImGui::TextWrapped("Connect to a VM using the existing CPlusScanner SSH controller. Password authentication and automatic host-key acceptance remain disabled.");
    ImGui::Spacing();
    ImGui::TextUnformatted("Target host / IP");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##target_host", "Example: 192.168.1.25", state.form.host, sizeof(state.form.host));
    ImGui::TextUnformatted("SSH username");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##ssh_username", "Account on the target VM", state.form.user, sizeof(state.form.user));
    ImGui::TextUnformatted("Private key path");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##private_key", "Path to your SSH private key", state.form.identity, sizeof(state.form.identity));
    if (ImGui::BeginTable("connection_limits", 2, ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted("SSH port");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted("Timeout (seconds)");
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##ssh_port", state.form.port, sizeof(state.form.port), ImGuiInputTextFlags_CharsDecimal);
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##ssh_timeout", state.form.timeout, sizeof(state.form.timeout), ImGuiInputTextFlags_CharsDecimal);
        ImGui::EndTable();
    }
    ImGui::TextUnformatted("Known hosts file (optional)");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##known_hosts", "Leave blank to use the default known_hosts file", state.form.known_hosts, sizeof(state.form.known_hosts));
    const bool busy = state.connection == ConnectionState::Connecting;
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Connect to target", ImVec2(210, 44))) start_connection(state);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Text("Status: %s", connection_label(state.connection));
    ImGui::TextWrapped("%s", state.status.c_str());
    if (state.last_exit_code >= 0) ImGui::Text("Controller exit code: %d", state.last_exit_code);
}
void start_assessment(AppState& state) {
    if (state.connection != ConnectionState::Connected) {
        state.assessment_status = "Connect to the target before running an assessment.";
        return;
    }
    if (!state.use_builtin_cis && !non_empty(state.rule_pack_path)) {
        state.assessment_status = "Choose a local rule pack or enable the built-in CIS option.";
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
    if (!parse_bounded_decimal(state.form.port, 1, 65535, request.port) ||
        !parse_bounded_decimal(state.form.timeout, 1, 300, request.timeout_seconds)) {
        state.assessment_status = "Enter a valid SSH port and timeout on the Connection tab.";
        return;
    }
    state.assessment_running = true;
    state.assessment_result = {};
    state.assessment_status = state.use_builtin_cis 
        ? "Running built-in CIS Ubuntu 22.04 assessment..." 
        : "Checking target version and collecting read-only evidence...";
    try {
        state.assessment_task = std::async(std::launch::async, [request = std::move(request)]() {
            return cisscanner::run_assessment(request);
        });
    } catch (const std::exception& error) {
        state.assessment_running = false;
        state.assessment_status = std::string("Could not start assessment: ") + error.what();
    }
}

void render_assessment(AppState& state) {
    ImGui::TextUnformatted("CIS ASSESSMENT");
    ImGui::Separator();
    ImGui::TextWrapped("Select a rule source and profile. The built-in option uses CIS Ubuntu Linux 22.04 LTS Benchmark v3.0.0 controls.");
    ImGui::Spacing();
    
    // Rule source selection
    ImGui::TextUnformatted("Rule Source");
    ImGui::RadioButton("Built-in CIS Ubuntu 22.04 LTS v3.0.0", &state.use_builtin_cis, true);
    ImGui::SameLine();
    ImGui::RadioButton("External rule pack file", &state.use_builtin_cis, false);
    ImGui::Spacing();
    
    ImGui::TextUnformatted("Assessment option");
    if (state.use_builtin_cis) {
        ImGui::TextDisabled("CIS Ubuntu Linux 22.04 LTS Benchmark v3.0.0 — built-in controls");
    } else {
        ImGui::TextDisabled("Ubuntu Linux 22.04 LTS — CIS Benchmark metadata v2.0.0 (external rule pack required)");
    }
    
    static const char* profiles[] = {
        cisscanner::kProfileLevel1Server, cisscanner::kProfileLevel2Server,
        cisscanner::kProfileLevel1Workstation, cisscanner::kProfileLevel2Workstation
    };
    ImGui::SetNextItemWidth(360);
    ImGui::Combo("Profile", &state.selected_profile, profiles, IM_ARRAYSIZE(profiles));
    
    if (!state.use_builtin_cis) {
        ImGui::TextUnformatted("External rule pack path");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##external_rule_pack", "Path to local .tsv rule pack",
                                 state.rule_pack_path, sizeof(state.rule_pack_path));
    }
    
    ImGui::TextDisabled("Read-only collectors only; the rule pack cannot execute arbitrary shell commands.");
    ImGui::BeginDisabled(state.assessment_running || state.connection != ConnectionState::Connected);
    if (ImGui::Button("Run assessment", ImVec2(190, 40))) start_assessment(state);
    ImGui::EndDisabled();
    if (state.connection != ConnectionState::Connected) {
        ImGui::SameLine();
        ImGui::TextDisabled("Connect first");
    }
    ImGui::TextWrapped("%s", state.assessment_status.c_str());
    if (!state.assessment_result.completed) return;
    ImGui::Spacing();
    ImGui::Text("Target: %s (%s %s)", state.assessment_result.target_hostname.c_str(),
                state.assessment_result.target_os.c_str(), state.assessment_result.target_version.c_str());
    ImGui::TextWrapped("%s", state.assessment_result.message.c_str());
    ImGui::BeginChild("assessment_findings", ImVec2(0, 235), true);
    if (ImGui::BeginTable("findings", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("Rule ID", ImGuiTableColumnFlags_WidthFixed, 120.0f);
        ImGui::TableSetupColumn("Result", ImGuiTableColumnFlags_WidthFixed, 95.0f);
        ImGui::TableSetupColumn("Check and evidence", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (const auto& finding : state.assessment_result.findings) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(finding.id.c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(cisscanner::assessment_status_name(finding.status));
            ImGui::TableNextColumn(); ImGui::TextWrapped("%s — %s", finding.title.c_str(), finding.evidence.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

void render_reporting(AppState& state) {
    ImGui::TextUnformatted("REPORTING");
    ImGui::Separator();
    ImGui::TextWrapped("Save the latest assessment and collected evidence as a standalone HTML report.");
    ImGui::TextUnformatted("Output file");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##report_output", state.report_path, sizeof(state.report_path));
    ImGui::BeginDisabled(!state.assessment_result.completed);
    if (ImGui::Button("Save assessment report", ImVec2(230, 42))) {
        std::string error;
        if (cisscanner::save_assessment_report_html(state.assessment_result, state.report_path, error))
            state.assessment_status = "Report saved to " + std::string(state.report_path);
        else
            state.assessment_status = error;
    }
    ImGui::EndDisabled();
    if (!state.assessment_result.completed)
        ImGui::TextDisabled("Run an assessment to enable report export.");
    else
        ImGui::TextWrapped("%s %s | %s | %s %s %s",
                           state.assessment_result.pack.benchmark.c_str(),
                           state.assessment_result.pack.version.c_str(),
                           state.assessment_result.selected_profile.c_str(),
                           state.assessment_result.target_hostname.c_str(),
                           state.assessment_result.target_os.c_str(),
                           state.assessment_result.target_version.c_str());
}

void update_assessment_task(AppState& state) {
    if (!state.assessment_running || !state.assessment_task.valid() ||
        state.assessment_task.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
    try {
        state.assessment_result = state.assessment_task.get();
        state.assessment_status = state.assessment_result.message;
    } catch (const std::exception& error) {
        state.assessment_status = std::string("Assessment failed: ") + error.what();
    } catch (...) {
        state.assessment_status = "Assessment failed with an unknown exception.";
    }
    state.assessment_running = false;
}
void render_ui(AppState& state) {
    update_assessment_task(state);
    if (state.connection == ConnectionState::Connecting && state.connection_task.valid() &&
        state.connection_task.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
        try {
            state.last_exit_code = state.connection_task.get();
        } catch (const std::exception& error) {
            state.last_exit_code = 70;
            state.connection = ConnectionState::Failed;
            state.status = std::string("Connection task failed: ") + error.what();
            return;
        } catch (...) {
            state.last_exit_code = 70;
            state.connection = ConnectionState::Failed;
            state.status = "Connection task failed with an unknown exception.";
            return;
        }
        if (state.last_exit_code == 0) {
            state.connection = ConnectionState::Connected;
            state.status = "SSH handshake and agent protocol-v1 ping succeeded.";
        } else {
            state.connection = ConnectionState::Failed;
            state.status = "Connection or agent handshake failed. Check SSH diagnostics and verify host-key trust.";
        }
    }
    const ImVec2 display_size = ImGui::GetIO().DisplaySize;
    const float panel_width = display_size.x < 980.0f ? display_size.x : 900.0f;
    const float panel_height = display_size.y < 700.0f ? display_size.y : 660.0f;
    ImGui::SetNextWindowPos(ImVec2((display_size.x - panel_width) * 0.5f,
                                  (display_size.y - panel_height) * 0.5f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(panel_width, panel_height), ImGuiCond_Always);
    ImGui::Begin("CPlusScanner", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    ImGui::TextUnformatted("CPlusScanner");
    ImGui::TextDisabled("C++17  |  Dear ImGui  |  SDL3");
    ImGui::Separator();
    if (ImGui::BeginTabBar("main_tabs")) {
        if (ImGui::BeginTabItem("Connection")) { render_connection(state); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("CIS Assessment")) { render_assessment(state); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Report")) { render_reporting(state); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void update_renderer_scale(SDL_Window* window, SDL_Renderer* renderer) {
    int window_width = 0;
    int window_height = 0;
    int pixel_width = 0;
    int pixel_height = 0;
    SDL_GetWindowSize(window, &window_width, &window_height);
    SDL_GetWindowSizeInPixels(window, &pixel_width, &pixel_height);
    if (window_width > 0 && window_height > 0 && pixel_width > 0 && pixel_height > 0) {
        SDL_SetRenderScale(renderer,
                          static_cast<float>(pixel_width) / static_cast<float>(window_width),
                          static_cast<float>(pixel_height) / static_cast<float>(window_height));
    }
}
} // namespace

int main(int, char**) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    SDL_Window* window = SDL_CreateWindow("CPlusScanner", 1100, 760,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (window == nullptr) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (renderer == nullptr) {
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
    io.FontGlobalScale = 1.15f;
    ImGui::GetStyle().ScaleAllSizes(1.15f);
    if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer)) {
        SDL_Log("Dear ImGui SDL3 platform backend initialization failed.");
        ImGui::DestroyContext();
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    if (!ImGui_ImplSDLRenderer3_Init(renderer)) {
        SDL_Log("Dear ImGui SDL renderer backend initialization failed.");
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
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window)) running = false;
            if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED && event.window.windowID == SDL_GetWindowID(window))
                update_renderer_scale(window, renderer);
            if (event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED && event.window.windowID == SDL_GetWindowID(window))
                update_renderer_scale(window, renderer);
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        render_ui(state);
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 18, 22, 29, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }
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
