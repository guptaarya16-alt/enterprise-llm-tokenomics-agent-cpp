# Tech Stack - Enterprise LLM Tokenomics Agent (C++)

Author: Arya Gupta

The stack is deliberately small: C++20 and its standard library, CMake with Ninja, and two
pinned dependencies fetched at configure time (nlohmann/json and GoogleTest). libcurl is optional
and only needed for `--llm openai`; the offline demo, the tests and the default build run
without it.

## 1. At a glance

| Layer | Technology | Used for | Where in the code |
|---|---|---|---|
| Language | C++20 | Everything | `src/`, `tools/`, `tests/` |
| Standard library | `<chrono>`, `<regex>`, `<thread>`, `<mutex>`, `<atomic>`, `<filesystem>`, ... | Dates, planner rules, burst simulation, file paths | all modules (see section 2.2) |
| Build | CMake 3.24+, `CMakePresets.json`, Ninja | Targets `agent_core`, `tokenomics_lib`, `tokenomics-agent`, `generate-usage`, `tokenomics_tests` | `CMakeLists.txt`, `cmake/` |
| Dependencies | CMake FetchContent (URL + SHA-256) | Downloading pinned libraries | `cmake/Dependencies.cmake` |
| JSON | nlohmann/json 3.12.0 | Tool schemas, arguments, outputs, settings file, request file | `src/agent/json.hpp`, `tools.cpp`, `data.cpp` |
| Agent | Framework-free loop | Tool calling, validation, approval gate, step limit | `src/agent/agent.hpp/.cpp` - `Agent::run` |
| LLM (default) | Offline rule-based planner | Deterministic "LLM" with regex keyword rules | `src/tokenomics/planner.cpp` - `OfflinePlanner` |
| LLM (optional) | OpenAI-compatible client over libcurl | Real model with tool calling | `src/agent/openai_chat.cpp`, `curl_transport.cpp` |
| Data | CSV + JSON files, in-memory `Store` | Synthetic models, teams, apps, usage | `data/`; `src/tokenomics/data.cpp` |
| Money | `std::int64_t` micro-USD | Exact prices and totals | `src/tokenomics/money.cpp` |
| Concurrency | `std::jthread`, `std::mutex`, `std::atomic` | Thread-safe token bucket and burst simulation | `src/tokenomics/rate_limiter.cpp` |
| Synthetic data | splitmix64 PRNG, seed 42 | Reproducible `usage.csv` | `src/tokenomics/generator.cpp`, `tools/generate_usage.cpp` |
| Output | JSON file | Approved budget increase request | `outbox/budget-request-<team>.json` |
| Testing | GoogleTest 1.17.0 + CTest | 148 tests locally, 150 in CI | `tests/` |
| CI | GitHub Actions | GCC and Clang builds, ASan + UBSan job, demo smoke test | `.github/workflows/ci.yml` |
| License | MIT | Open reuse | `LICENSE` |

## 2. Each technology and why it is used

### 2.1 C++20

- **What it is:** the 2020 version of the ISO C++ standard.
- **Why this project uses it:** it gives exact integer arithmetic, strong types and RAII, plus
  C++20 library features the domain needs. Features actually used:
  - **Calendar dates** - `std::chrono::year_month_day` (the core's `Date` type), `sys_days` and
    `days` for day arithmetic, `weekday` with `Saturday`/`Sunday` for weekend traffic in the
    generator, the `year{2026} / December / 1` syntax, and `hh_mm_ss` for the request timestamp.
  - **`std::jthread`** - threads that join automatically in their destructor
    (`simulate_burst`).
  - **`contains`** on `std::map` - id checks while loading data.
  - From C++17 and earlier, used throughout: structured bindings (`for (const auto& [id, team] :
    store.teams)`), `std::optional` (`days_until_exhausted`, the robust `z`), `std::variant`
    (the planner returns "tool request or answer"), `std::string_view` parameters,
    `inline constexpr` constants (`kMicroPerUsd`, `kMaxTokensPerRow`), `[[nodiscard]]` and
    `[[noreturn]]`, `if` with an initializer, `std::clamp`, digit separators (`1'000'000`), raw
    string literals for JSON schemas and regexes, lambdas, `std::function`, default member
    initializers, `enum class` (`BudgetStatus`, `GroupBy`), heterogeneous lookup with
    `std::map<std::string, T, std::less<>>`.
- **Where it is used:** every file in `src/`, `tools/` and `tests/`; `CMakeLists.txt` sets
  `CMAKE_CXX_STANDARD 20` with extensions off.
- **Alternatives considered:** C++17 (no calendar types, no `jthread`); Python (the reference
  design of this project family, easier for data work but floating point by default).
- **Trade-offs and limits:** longer build times than Python's zero build; `std::regex` is slow
  (fine for one question at a time).
- **When I would switch:** C++23 for `std::expected` and `std::print` once compilers in CI all
  support them.

### 2.2 Standard-library headers

Every `#include <...>` in `src/`, `tools/` and `tests/` was checked. Grouped by purpose:

| Group | Headers | What they do in this project |
|---|---|---|
| Text | `<string>`, `<string_view>`, `<cctype>`, `<charconv>`, `<sstream>`, `<iomanip>`, `<regex>` | Ids and messages; digit checks in price parsing; number parsing in the CSV reader; building answers and the CSV text; two-decimal dollars; the planner's keyword rules and the schema `pattern` check |
| Containers | `<vector>`, `<map>`, `<set>`, `<array>`, `<deque>` | Rows and results; id-indexed models, teams and apps; the (day, app) duplicate check; the three token types; scripted replies in core tests |
| Vocabulary types | `<optional>`, `<variant>`, `<utility>`, `<functional>`, `<memory>`, `<type_traits>` | Missing values; "tool request or answer"; `std::move`/`std::pair`; tool handlers, approver and the token bucket's clock as `std::function`; `std::unique_ptr` ownership of the LLM; a compile-time check in the core tests |
| Numbers and algorithms | `<algorithm>`, `<numeric>`, `<iterator>`, `<cmath>`, `<cstdint>`, `<cstddef>`, `<cstdlib>` | `nth_element`, `partial_sort`, `sort`, `max_element`, `transform`, `clamp`; `accumulate` for sums; `back_inserter`; `llround`/`abs` for the robust score; `std::int64_t` money; `std::size_t`; `EXIT_SUCCESS` |
| Time and concurrency | `<chrono>`, `<thread>`, `<mutex>`, `<atomic>` | Calendar dates, the injected `steady_clock`, the UTC timestamp; `std::jthread` workers; the bucket's mutex; the admitted counter |
| Files and streams | `<filesystem>`, `<fstream>`, `<iostream>`, `<ostream>`, `<iosfwd>`, `<cstdio>` | Data and outbox paths; reading data and writing the request file and `usage.csv`; CLI output; checking whether stdin is a terminal (core) |
| Errors | `<stdexcept>`, `<exception>`, `<system_error>`, `<new>` | `invalid_argument`, `out_of_range`, `runtime_error` and `ToolError`; catch-all in `main`; `std::error_code` for folder creation; `bad_alloc` in the curl callback (core) |

### 2.3 CMake, presets and Ninja

- **What it is:** CMake generates the build; `CMakePresets.json` stores named configurations;
  Ninja runs the build quickly.
- **Why this project uses it:** CMake is the standard C++ build system. Presets turn long command
  lines into `cmake --preset default`, `cmake --build --preset default` and
  `ctest --preset default`. Presets: `default` (Release), `debug`, `ci` (warnings as errors,
  libcurl on) and `asan` (Debug with AddressSanitizer + UndefinedBehaviorSanitizer).
- **Where it is used:** `CMakeLists.txt` defines `agent_core` (the reusable core),
  `tokenomics_lib` (the domain, linked with `Threads::Threads` for `std::jthread`), the
  `tokenomics-agent` and `generate-usage` executables and `tokenomics_tests`.
  `cmake/CompilerWarnings.cmake` adds `-Wall -Wextra -Wpedantic -Wshadow -Wold-style-cast
  -Wnull-dereference` and more to our targets only (`/W4 /permissive-` on MSVC).
- **Alternatives considered:** Meson, Bazel, plain Makefiles.
- **Trade-offs and limits:** CMake's language is old-fashioned; presets need CMake 3.24+ here.
- **When I would switch:** a large multi-language monorepo might prefer Bazel.

### 2.4 FetchContent

- **What it is:** a CMake module that downloads and builds dependencies during configure.
- **Why this project uses it:** no package manager to install; each download is pinned by URL and
  checked with a SHA-256 hash, so builds are reproducible.
- **Where it is used:** `cmake/Dependencies.cmake`.
- **Alternatives considered:** vcpkg, Conan, git submodules.
- **Trade-offs and limits:** the first configure needs network access.
- **When I would switch:** with many dependencies or a need for binary caching (vcpkg or Conan).

### 2.5 nlohmann/json 3.12.0

- **What it is:** a popular header-only JSON library for modern C++.
- **Why this project uses it:** tool schemas, tool arguments and outputs, `tokenomics.json` and
  the budget request file are all JSON. The core uses `ordered_json` (alias `agentcore::Json`),
  which keeps keys in insertion order so outputs and the request file are stable and readable.
- **Where it is used:** `src/agent/json.hpp`, `tools.cpp`, `data.cpp`, the agent core.
- **Alternatives considered:** RapidJSON, simdjson (faster, but less readable for small data).
- **Trade-offs and limits:** slower and bigger than specialised parsers; irrelevant at this size.
- **When I would switch:** if JSON parsing became a measured bottleneck.

### 2.6 Framework-free agent loop

- **What it is:** `agentcore::Agent`, a small loop: send messages and tool schemas to the LLM,
  validate and run the requested tools, repeat until a text answer or 8 model turns.
- **Why this project uses it:** every safety property is visible in a few hundred lines:
  schema validation before each call, the approval gate (default deny), `ToolError` returned to
  the model, and an audit trail of steps.
- **Where it is used:** `src/agent/agent.hpp/.cpp`; tools are built in `tools.cpp`.
- **Alternatives considered:** LangChain-style frameworks (mainly Python/TypeScript; more hidden
  behaviour and dependencies).
- **Trade-offs and limits:** no streaming, memory or multi-agent features.
- **When I would switch:** if the product needed many agents and a hosted orchestration service.

### 2.7 Offline rule-based planner

- **What it is:** `OfflinePlanner`, a subclass of the core's `RuleBasedLlm` that uses
  `std::regex` keyword rules to choose tools and fills answer templates from tool outputs.
- **Why this project uses it:** the demo, tests and CI are deterministic and need no API key or
  network.
- **Where it is used:** `src/tokenomics/planner.cpp`; `plan_tools()` and `help_text()` are
  exposed for tests.
- **Alternatives considered:** recorded LLM responses; a small local model.
- **Trade-offs and limits:** it understands only the phrasings its rules cover; anything else gets
  help text.
- **When I would switch:** in production, to a real LLM behind the same tools.

### 2.8 libcurl (optional) and the OpenAI adapter

- **What it is:** libcurl is a C library for HTTP(S). `OpenAiChat` speaks the OpenAI-compatible
  chat completions API with tool calling.
- **Why this project uses it:** a real model can replace the planner without changing tools or
  guardrails. It is off by default so the default build has no system dependency.
- **Where it is used:** `src/agent/openai_chat.cpp`, `src/agent/curl_transport.cpp`; enabled with
  `-DAGENT_WITH_CURL=ON` (the `ci` and `asan` presets turn it on). Settings come from
  `OPENAI_API_KEY`, `OPENAI_MODEL` and `OPENAI_BASE_URL`.
- **Alternatives considered:** cpr, Boost.Beast, an official SDK (none for C++).
- **Trade-offs and limits:** needs libcurl development files at build time.
- **When I would switch:** if the platform already standardised on another HTTP client.

### 2.9 CSV/JSON files and an in-memory store

- **What it is:** five small files in `data/` loaded once into a read-only `Store`.
- **Why this project uses it:** the data set is tiny, easy to read and diff, and every row is
  validated on load with file, line and column in the error message.
- **Where it is used:** `src/tokenomics/data.cpp` (`load_store`), the core's CSV reader
  `src/agent/csv.cpp`.
- **Alternatives considered:** SQLite, PostgreSQL.
- **Trade-offs and limits:** everything is in memory; no concurrent writers.
- **When I would switch:** with real usage volumes (millions of rows per day) - a warehouse or a
  time-series database behind the same `Store` functions.

### 2.10 Integer micro-USD money

- **What it is:** every amount is an `std::int64_t` count of micro-USD (1 USD = 1,000,000).
- **Why this project uses it:** binary floating point cannot store 0.15 exactly, and errors add
  up over millions of tokens. Integers make totals exact and reproducible; one function
  (`divide_round_half_up`) does all rounding.
- **Where it is used:** `src/tokenomics/money.hpp/.cpp`, and every module that handles cost.
- **Alternatives considered:** `double`; a decimal library.
- **Trade-offs and limits:** needs an explicit overflow bound (3 x 10^18 per row, documented in
  `money.hpp` and tested); ratios such as the robust z-score still use `double` because they are
  statistics, not money.
- **When I would switch:** never for money totals; possibly 128-bit integers for much larger rows.

### 2.11 splitmix64 for synthetic data

- **What it is:** a tiny, well-known 64-bit pseudo-random generator.
- **Why this project uses it:** `std::uniform_int_distribution` and friends are not specified
  bit-for-bit, so GCC's libstdc++, Clang's libc++ and MSVC's library can produce different
  numbers from the same seed. A hand-written splitmix64 with integer maths gives the same
  `usage.csv` everywhere; `Generator.CommittedUsageFileEqualsTheGeneratorOutput` checks it.
- **Where it is used:** `src/tokenomics/generator.cpp`, `tools/generate_usage.cpp`.
- **Alternatives considered:** `std::mt19937_64` with std distributions (engine is portable, the
  distributions are not).
- **Trade-offs and limits:** not cryptographic; modulo reduction has a negligible bias.
- **When I would switch:** never for test data; use a CSPRNG only for security needs.

### 2.12 GoogleTest 1.17.0 and CTest

- **What it is:** the most widely used C++ unit test framework; CTest runs the tests.
- **Why this project uses it:** clear assertions (`EXPECT_EQ`, `EXPECT_THROW`), one test binary,
  and `gtest_discover_tests` registers each test with CTest.
- **Where it is used:** `tests/agent/` (90 core tests, +2 curl tests in CI) and
  `tests/tokenomics/` (58 domain tests).
- **Alternatives considered:** Catch2, doctest.
- **Trade-offs and limits:** a heavier dependency than header-only frameworks.
- **When I would switch:** no reason to at this size.

### 2.13 GitHub Actions with sanitizers

- **What it is:** CI that runs on every push and pull request.
- **Why this project uses it:** the matrix builds with GCC and Clang using the `ci` preset
  (warnings are errors), runs all tests and the demo; a second job uses the `asan` preset with
  AddressSanitizer and UndefinedBehaviorSanitizer, which also exercises the 8-thread token
  bucket test.
- **Where it is used:** `.github/workflows/ci.yml` (`permissions: contents: read`).
- **Alternatives considered:** Azure Pipelines, GitLab CI.
- **Trade-offs and limits:** Linux only; ThreadSanitizer is not part of the matrix.
- **When I would switch:** if the organisation used another CI system.

### 2.14 MIT license

- **What it is:** a short permissive open-source license.
- **Why this project uses it:** anyone can read, run and reuse the sample.
- **Where it is used:** `LICENSE`.

## 3. What is deliberately not used, and why

| Not used | Why not |
|---|---|
| Boost | The C++20 standard library covers everything needed (dates, threads, filesystem, regex) |
| vcpkg or Conan | Two pinned FetchContent dependencies do not justify a package manager |
| A database | 143 usage rows fit in memory; files are easier to inspect |
| LangChain-style frameworks | A small explicit loop is easier to audit and test |
| Python bindings | The project shows C++ end to end; the Python reference repos already exist |
| `<format>` / `std::print` | Not yet available in every standard library this project targets; `<iomanip>` is enough |
| Floating point for money | Inexact for decimal prices; see section 2.10 |
| `std::` random distributions | Not portable across standard libraries; see section 2.11 |
| A background refill thread in the token bucket | Lazy refill on each call is simpler, deterministic and needs no shutdown logic |

## 4. Dependencies

| Dependency | Version | How it is obtained | Needed for |
|---|---|---|---|
| nlohmann/json | 3.12.0 | FetchContent, URL + SHA-256 | Always |
| GoogleTest | 1.17.0 | FetchContent, URL + SHA-256 | Tests |
| Threads (pthreads or Win32) | system | `find_package(Threads)` | `std::jthread` |
| libcurl | system | `find_package(CURL)` when `AGENT_WITH_CURL=ON` | `--llm openai` only |

## 5. How the pieces fit together

1. `tokenomics-agent` (`src/main.cpp`) parses the command line and calls `load_store`, which
   reads the five data files and parses prices into micro-USD.
2. `main` picks the LLM (`OfflinePlanner` from `make_offline_llm`, or `OpenAiChat`) and the
   approver (prompt, `--approve` or deny); `make_agent` (`app.cpp`) builds the seven tools with
   `build_tools` and creates the `Agent`.
3. `Agent::run` sends the question and the tool schemas to the LLM, validates each requested call
   with the JSON-schema checker and runs the tool.
4. Tools call the domain functions (`forecast_team`, `detect_anomalies`, `recommend_savings`,
   `simulate_burst`, ...) and return JSON built with nlohmann/json.
5. `request_budget_increase` runs only after approval, re-checks the 50% rule and writes the
   request file with `<filesystem>` and `<fstream>`.
6. The planner turns the tool outputs into the final answer; the CLI prints the step trace and
   the answer.
7. Separately, `generate-usage` regenerates `data/usage.csv` from the same library code, and
   GoogleTest checks the result byte for byte.
