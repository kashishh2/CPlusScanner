#include "controller_api.hpp"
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
void render_assessment(const AppState& state) {
    ImGui::TextUnformatted("CIS ASSESSMENT");
    ImGui::Separator();
    ImGui::TextWrapped("The benchmark catalogue is present in the repository, but individual licensed benchmark recommendations and tested collection rules have not yet been authored.");
    ImGui::Spacing();
    ImGui::BeginDisabled(true);
    ImGui::SetNextItemWidth(300);
    static int selected_benchmark = 0;
    const char* benchmark_options[] = {"Select benchmark after remote inventory"};
    ImGui::Combo("Benchmark / profile", &selected_benchmark, benchmark_options, IM_ARRAYSIZE(benchmark_options));
    ImGui::Spacing();
    ImGui::Button("Run selected CIS assessment", ImVec2(240, 38));
    ImGui::EndDisabled();
    ImGui::Spacing();
    ImGui::TextUnformatted("CONTROL CATALOGUE");
    ImGui::Separator();
    ImGui::TextDisabled("No automated controls are loaded yet.");
    ImGui::TextWrapped("A real assessment must only show Pass or Fail after collecting and evaluating evidence. Manual, Not Applicable, and Error outcomes will remain distinct; missing evidence will never count as a pass.");
    if (state.connection != ConnectionState::Connected)
        ImGui::TextDisabled("Connect to a target before starting an assessment.");
    else
        ImGui::TextDisabled("Connection verified. Remote system inventory and CIS rule implementation are the next required steps.");
}
void render_reporting() {
    ImGui::TextUnformatted("REPORTING");
    ImGui::Separator();
    ImGui::TextWrapped("PDF export will be enabled after the assessment result model and evidence records are implemented. No placeholder report will be generated.");
    ImGui::BeginDisabled(true);
    ImGui::Button("Generate PDF report", ImVec2(190, 38));
    ImGui::EndDisabled();
}
void render_ui(AppState& state) {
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
        if (ImGui::BeginTabItem("Report")) { render_reporting(); ImGui::EndTabItem(); }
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
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
