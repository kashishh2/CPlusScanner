cmake_minimum_required(VERSION 3.20)
project(CPlusScanner VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Assessment library (used by tests and the unified app)
add_library(cisscanner-assessment STATIC assessment.cpp)
target_include_directories(cisscanner-assessment PUBLIC include)

# ============================================================
# Unified CIS Scanner - Single executable with UI
# ============================================================
include(FetchContent)

set(SDL_SHARED OFF CACHE BOOL "Build SDL3 statically" FORCE)
set(SDL_STATIC ON CACHE BOOL "Build SDL3 statically" FORCE)
set(SDL_TESTS OFF CACHE BOOL "Disable SDL3 tests" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "Disable SDL3 examples" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "Disable SDL3 test library" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "Disable SDL3 install targets" FORCE)

FetchContent_Declare(SDL3
  GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
  GIT_TAG release-3.2.10
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(SDL3)

FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.91.9b
  GIT_SHALLOW TRUE)
FetchContent_GetProperties(imgui)
if(NOT imgui_POPULATED)
  FetchContent_Populate(imgui)
endif()

add_library(cisscanner-imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
target_include_directories(cisscanner-imgui PUBLIC
  ${imgui_SOURCE_DIR}
  ${imgui_SOURCE_DIR}/backends)
target_link_libraries(cisscanner-imgui PUBLIC SDL3::SDL3)

# Main unified executable
add_executable(cisscanner-scanner cisscanner.cpp)
target_include_directories(cisscanner-scanner PRIVATE include)
target_link_libraries(cisscanner-scanner PRIVATE
  cisscanner-assessment
  cisscanner-imgui
  SDL3::SDL3
  Threads::Threads)

# Windows: link Winsock and IP helper API
if(WIN32)
  target_link_libraries(cisscanner-scanner PRIVATE ws2_32 iphlpapi)
endif()

if(MSVC)
  target_compile_options(cisscanner-scanner PRIVATE /W4 /permissive-)
else()
  target_compile_options(cisscanner-scanner PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ============================================================
# Tests
# ============================================================
add_executable(cisscanner-validation-tests tests/input_validation.cpp)
target_include_directories(cisscanner-validation-tests PRIVATE include)

add_executable(cisscanner-assessment-tests tests/assessment_tests.cpp assessment.cpp)
target_include_directories(cisscanner-assessment-tests PRIVATE include)

if(MSVC)
  target_compile_options(cisscanner-validation-tests PRIVATE /W4 /permissive-)
  target_compile_options(cisscanner-assessment-tests PRIVATE /W4 /permissive-)
else()
  target_compile_options(cisscanner-validation-tests PRIVATE -Wall -Wextra -Wpedantic)
  target_compile_options(cisscanner-assessment-tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()
add_test(NAME input_validation COMMAND cisscanner-validation-tests)
add_test(NAME assessment_rule_pack COMMAND cisscanner-assessment-tests)
add_test(NAME assessment_demo_pack
  COMMAND cisscanner-assessment-tests "${CMAKE_CURRENT_SOURCE_DIR}/examples/demo-rule-pack.tsv")

# ============================================================
# Install rules
# ============================================================
install(TARGETS cisscanner-scanner RUNTIME DESTINATION bin)
install(FILES agent/cisscanner-agent.sh DESTINATION bin
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)