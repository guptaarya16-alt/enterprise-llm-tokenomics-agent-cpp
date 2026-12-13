# Top-level build file.
#
# Purpose: builds the shared agent core (static library `agent_core`), the tokenomics domain
# library (`tokenomics_lib`), the agent executable (`tokenomics-agent`), the data generator
# (`generate-usage`) and one test executable (`tokenomics_tests`).
# Why it exists: one place that lists every target and the options that change the build.
# How it fits: dependencies come from cmake/Dependencies.cmake, warning flags from
# cmake/CompilerWarnings.cmake, and CMakePresets.json selects the options for each build type.

cmake_minimum_required(VERSION 3.24)

project(enterprise_llm_tokenomics VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF) # plain -std=c++20, no GNU extensions

option(AGENT_WITH_CURL "Build the libcurl HTTP transport (needed for --llm openai)" OFF)
option(WARNINGS_AS_ERRORS "Treat compiler warnings in our own targets as errors" OFF)
option(ENABLE_SANITIZERS "Build everything with AddressSanitizer and UBSan (GCC/Clang)" OFF)

# Sanitizers are applied to EVERY target (including the fetched dependencies) on purpose:
# mixing instrumented and non-instrumented code can hide bugs or produce false reports.
# -fno-sanitize-recover makes UBSan findings fail the test run instead of only printing.
if(ENABLE_SANITIZERS)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined -fno-sanitize-recover=all)
endif()

include(cmake/CompilerWarnings.cmake)
include(cmake/Dependencies.cmake)

# ---------------------------------------------------------------------------------------------
# agent_core: the reusable, domain-free agent library.
# ---------------------------------------------------------------------------------------------
add_library(agent_core STATIC
  src/agent/agent.cpp
  src/agent/cli.cpp
  src/agent/csv.cpp
  src/agent/dates.cpp
  src/agent/json_schema.cpp
  src/agent/openai_chat.cpp
  src/agent/rule_based_llm.cpp
  src/agent/tool.cpp
)
# Consumers write #include "agent/agent.hpp", so the include root is src/.
target_include_directories(agent_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(agent_core PUBLIC nlohmann_json::nlohmann_json)
agent_set_project_warnings(agent_core)

if(AGENT_WITH_CURL)
  find_package(CURL REQUIRED)
  target_sources(agent_core PRIVATE src/agent/curl_transport.cpp)
  target_link_libraries(agent_core PUBLIC CURL::libcurl)
  # PUBLIC so executables can check #if AGENT_WITH_CURL before using CurlTransport.
  target_compile_definitions(agent_core PUBLIC AGENT_WITH_CURL=1)
endif()

# ---------------------------------------------------------------------------------------------
# tokenomics_lib: the domain logic and the tools (everything except main), so tests can use it.
# ---------------------------------------------------------------------------------------------
find_package(Threads REQUIRED) # std::jthread in the rate-limit simulation

add_library(tokenomics_lib STATIC
  src/tokenomics/anomalies.cpp
  src/tokenomics/app.cpp
  src/tokenomics/data.cpp
  src/tokenomics/generator.cpp
  src/tokenomics/money.cpp
  src/tokenomics/planner.cpp
  src/tokenomics/rate_limiter.cpp
  src/tokenomics/savings.cpp
  src/tokenomics/spend.cpp
  src/tokenomics/tools.cpp
)
target_link_libraries(tokenomics_lib PUBLIC agent_core Threads::Threads)
agent_set_project_warnings(tokenomics_lib)

add_executable(tokenomics-agent src/main.cpp)
target_link_libraries(tokenomics-agent PRIVATE tokenomics_lib)
# Default --data-dir: the repository's data folder, so the program works from any directory.
target_compile_definitions(tokenomics-agent PRIVATE DEFAULT_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
agent_set_project_warnings(tokenomics-agent)

add_executable(generate-usage tools/generate_usage.cpp)
target_link_libraries(generate-usage PRIVATE tokenomics_lib)
agent_set_project_warnings(generate-usage)

# ---------------------------------------------------------------------------------------------
# Tests: the core tests and the domain tests in one executable.
# ---------------------------------------------------------------------------------------------
enable_testing()
include(GoogleTest)

set(TEST_SOURCES
  tests/agent/test_agent.cpp
  tests/agent/test_cli.cpp
  tests/agent/test_csv.cpp
  tests/agent/test_dates.cpp
  tests/agent/test_json_schema.cpp
  tests/agent/test_openai_chat.cpp
  tests/agent/test_rule_based_llm.cpp
  tests/tokenomics/test_anomalies.cpp
  tests/tokenomics/test_end_to_end.cpp
  tests/tokenomics/test_generator.cpp
  tests/tokenomics/test_money.cpp
  tests/tokenomics/test_rate_limiter.cpp
  tests/tokenomics/test_savings.cpp
  tests/tokenomics/test_scenarios.cpp
  tests/tokenomics/test_spend.cpp
  tests/tokenomics/test_tools.cpp
)
if(AGENT_WITH_CURL)
  list(APPEND TEST_SOURCES tests/agent/test_curl_transport.cpp)
endif()

add_executable(tokenomics_tests ${TEST_SOURCES})
target_link_libraries(tokenomics_tests PRIVATE tokenomics_lib GTest::gtest_main)
target_compile_definitions(tokenomics_tests PRIVATE TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
agent_set_project_warnings(tokenomics_tests)
# PRE_TEST: list the tests when ctest runs, not right after linking. The executable may need
# runtime DLLs (MinGW, libcurl) that are only on PATH in the shell that runs the tests.
gtest_discover_tests(tokenomics_tests DISCOVERY_MODE PRE_TEST)