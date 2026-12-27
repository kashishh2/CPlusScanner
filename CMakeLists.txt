cmake_minimum_required(VERSION 3.20)
project(CPlusScanner VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CPLUSSCANNER_BUILD_GUI "Build the SDL3/Dear ImGui desktop application" ON)

find_package(Threads REQUIRED)

add_library(cisscanner-assessment STATIC assessment.cpp)
target_include_directories(cisscanner-assessment PUBLIC include)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_executable(cisscanner-agent agent/main.cpp)
target_include_directories(cisscanner-agent PRIVATE include)

add_executable(cisscanner-controller controller/main.cpp)
target_include_directories(cisscanner-controller PRIVATE include)
target_link_libraries(cisscanner-controller PRIVATE Threads::Threads cisscanner-assessment)

add_library(cisscanner-controller-core STATIC controller/main.cpp)
target_include_directories(cisscanner-controller-core PUBLIC include)
target_compile_definitions(cisscanner-controller-core PRIVATE CPLUSSCANNER_NO_MAIN)
target_link_libraries(cisscanner-controller-core PUBLIC Threads::Threads cisscanner-assessment)

if(CPLUSSCANNER_BUILD_GUI)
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

  add_executable(cisscanner ui/main.cpp)
  target_include_directories(cisscanner PRIVATE include)
  target_link_libraries(cisscanner PRIVATE
    cisscanner-controller-core
    cisscanner-imgui
    SDL3::SDL3
    Threads::Threads)
endif()

if(MSVC)
  set(_project_targets cisscanner-agent cisscanner-controller cisscanner-controller-core cisscanner-assessment)
  if(CPLUSSCANNER_BUILD_GUI)
    list(APPEND _project_targets cisscanner-imgui cisscanner)
  endif()
  foreach(target IN LISTS _project_targets)
    target_compile_options(${target} PRIVATE /W4 /permissive-)
  endforeach()
else()
  set(_project_targets cisscanner-agent cisscanner-controller cisscanner-controller-core cisscanner-assessment)
  if(CPLUSSCANNER_BUILD_GUI)
    list(APPEND _project_targets cisscanner-imgui cisscanner)
  endif()
  foreach(target IN LISTS _project_targets)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endforeach()
endif()

add_executable(cisscanner-validation-tests tests/input_validation.cpp)
target_include_directories(cisscanner-validation-tests PRIVATE include)
if(MSVC)
  target_compile_options(cisscanner-validation-tests PRIVATE /W4 /permissive-)
else()
  target_compile_options(cisscanner-validation-tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(cisscanner-assessment-tests tests/assessment_tests.cpp assessment.cpp)
target_include_directories(cisscanner-assessment-tests PRIVATE include)
if(MSVC)
  target_compile_options(cisscanner-assessment-tests PRIVATE /W4 /permissive-)
else()
  target_compile_options(cisscanner-assessment-tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()
add_test(NAME input_validation COMMAND cisscanner-validation-tests)
add_test(NAME assessment_rule_pack COMMAND cisscanner-assessment-tests)
add_test(NAME assessment_demo_pack
  COMMAND cisscanner-assessment-tests "${CMAKE_CURRENT_SOURCE_DIR}/examples/demo-rule-pack.tsv")
add_test(NAME agent_ping COMMAND cisscanner-agent --ping --request-id cmake-test)
set_tests_properties(agent_ping PROPERTIES
  PASS_REGULAR_EXPRESSION [=["protocol_version":"1".*"status":"ok".*"operation":"ping".*"request_id":"cmake-test"]=])
add_test(NAME agent_system_info COMMAND cisscanner-agent --system-info --request-id cmake-test)
set_tests_properties(agent_system_info PROPERTIES
  PASS_REGULAR_EXPRESSION [=["operation":"system_info".*"system":".*".*"architecture":".*".*"hostname":".*".*"os_id":".*".*"os_version":"]=])

set(_expect_exit_script "${CMAKE_CURRENT_SOURCE_DIR}/tests/expect_exit_code.cmake")
add_test(NAME agent_rejects_invalid_arguments
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-agent>"
          "-DEXPECTED_EXIT_CODE=2" "-DARGUMENTS=--unsupported" -P "${_expect_exit_script}")
add_test(NAME controller_rejects_missing_arguments
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-controller>"
          "-DEXPECTED_EXIT_CODE=2" "-DARGUMENTS=" -P "${_expect_exit_script}")
add_test(NAME controller_rejects_invalid_port
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-controller>"
          "-DEXPECTED_EXIT_CODE=2"
          "-DARGUMENTS=--host;127.0.0.1;--user;scanner;--identity;dummy;--port;0"
          -P "${_expect_exit_script}")
add_test(NAME controller_rejects_option_like_host
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-controller>"
          "-DEXPECTED_EXIT_CODE=2"
          "-DARGUMENTS=--host;--bad;--user;scanner;--identity;dummy"
          -P "${_expect_exit_script}")

add_test(NAME agent_rejects_duplicate_operation
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-agent>"
          "-DEXPECTED_EXIT_CODE=2" "-DARGUMENTS=--ping;--system-info" -P "${_expect_exit_script}")
add_test(NAME agent_rejects_duplicate_request_id
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-agent>"
          "-DEXPECTED_EXIT_CODE=2"
          "-DARGUMENTS=--ping;--request-id;first;--request-id;second"
          -P "${_expect_exit_script}")
add_test(NAME agent_rejects_collector_without_operation
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-agent>"
          "-DEXPECTED_EXIT_CODE=2"
          "-DARGUMENTS=--collector;file_exists;--argument;/etc/os-release"
          -P "${_expect_exit_script}")
add_test(NAME controller_rejects_malformed_port
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-controller>"
          "-DEXPECTED_EXIT_CODE=2"
          "-DARGUMENTS=--host;127.0.0.1;--user;scanner;--identity;dummy;--port;22x"
          -P "${_expect_exit_script}")
add_test(NAME controller_rejects_invalid_timeout
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-controller>"
          "-DEXPECTED_EXIT_CODE=2"
          "-DARGUMENTS=--host;127.0.0.1;--user;scanner;--identity;dummy;--timeout;301"
          -P "${_expect_exit_script}")
add_test(NAME controller_rejects_duplicate_host
  COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:cisscanner-controller>"
          "-DEXPECTED_EXIT_CODE=2"
          "-DARGUMENTS=--host;127.0.0.1;--host;localhost;--user;scanner;--identity;dummy"
          -P "${_expect_exit_script}")
