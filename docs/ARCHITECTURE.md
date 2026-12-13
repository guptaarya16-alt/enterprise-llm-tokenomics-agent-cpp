# Architecture - Enterprise LLM Tokenomics Agent (C++)

Author: Arya Gupta

## 1. Overview

**Problem.** Teams across a company use LLMs priced per token, with different prices for input,
cached input and output tokens. The AI platform (FinOps-for-AI) team must forecast budgets,
explain spikes, find savings that do not hurt quality, check rate limits and handle budget
increase requests - today mostly by hand.

**Users.** AI platform leads, engineering managers of the consuming teams, and finance partners.

**What the system does**

- Prices every usage row exactly in integer micro-USD and aggregates spend by team, app or model.
- Forecasts month-end spend per team and classifies it (`over_budget`, `projected_over`,
  `warning`, `ok`).
- Flags unusual days with a robust z-score and names the app and token type that drove them.
- Estimates savings from cheaper-model routing (never below an app's quality tier) and from more
  prompt caching.
- Simulates a burst of requests against a thread-safe token bucket.
- Answers plain-English questions through a tool-calling agent, and writes a budget increase
  request only after a human approves it.

**Out of scope.** Real billing APIs, changing budgets in a finance system, judging answer quality
of a model, real-time rate limiting of live traffic.

## 2. System diagram

```mermaid
flowchart LR
    U[Platform lead] -->|question| CLI[tokenomics-agent CLI]
    CLI --> AG[Agent loop - agentcore]
    AG <-->|messages and tool schemas| LLM[LLM - OfflinePlanner or OpenAiChat]
    AG -->|schema-validated call| T[Seven tools]
    T --> DL[Domain logic - money spend anomalies savings rate limiter]
    DL --> S[Store - in memory and read only]
    D[CSV and JSON files in data] -->|load and validate| S
    T -->|request budget increase| AP{Human approval}
    AP -->|approved| O[Budget request JSON in outbox]
    AP -->|denied| X[Rejected step returned to the LLM]
    G[generate-usage] -->|seed 42| D
```

The LLM never reads files or computes money. It can only call tools, and tools call
deterministic, unit-tested functions.

## 3. Request walkthrough

Question: *"Increase the budget for TEAM-03 by 1500 USD."*

```mermaid
sequenceDiagram
    actor Lead
    participant CLI as tokenomics-agent CLI
    participant Agent as Agent loop
    participant LLM as OfflinePlanner
    participant Tools as Tools
    participant Domain as Domain logic
    Lead->>CLI: ask Increase the budget for TEAM-03 by 1500 USD
    CLI->>Agent: run question
    Agent->>LLM: system prompt plus question plus 7 tool schemas
    LLM-->>Agent: call budget status for TEAM-03
    Agent->>Tools: validate arguments and run handler
    Tools->>Domain: forecast team TEAM-03
    Domain-->>Tools: forecast about 110 percent of budget - projected over
    Tools-->>Agent: status ok plus forecast JSON
    Agent->>LLM: conversation plus tool result
    LLM-->>Agent: call request budget increase with 1500 USD and justification
    Agent->>Lead: Approve request budget increase - y or N
    Lead-->>Agent: no
    Agent->>LLM: tool result rejected
    LLM-->>Agent: final answer - needs human approval
    Agent-->>CLI: answer and steps
    CLI-->>Lead: step trace and answer
```

Actual step trace printed by `tokenomics-agent demo` (approval denied):

```text
Question: Increase the budget for TEAM-03 by 1500 USD.
  step 1: budget_status({"team_id":"TEAM-03"}) -> ok
  step 2: request_budget_increase({"team_id":"TEAM-03","amount_usd":1500,"justification":"Forecast as of 2026-12-14: projected month-end spend 13172.98 USD vs budget 12000.00 USD (109.8% of budget, status projected_over)."}) -> rejected
```

With `--approve` the second step is `-> ok`, and the answer ends with "Saved to
outbox/budget-request-TEAM-03.json." The justification is filled by the planner from the
`budget_status` output, so the request carries the forecast that motivated it.

## 4. Components

| Component | File(s) | Responsibility |
|---|---|---|
| Agent loop | `src/agent/agent.hpp/.cpp` - `Agent::run` | Tool calling, schema validation, approval gate, step limit (8), audit trail of steps |
| Tool type and errors | `src/agent/tool.hpp/.cpp` - `Tool`, `ToolError` | Name, description, JSON schema, handler, `requires_approval` |
| JSON Schema subset | `src/agent/json_schema.hpp/.cpp` | Validates tool arguments (types, ranges, patterns, `additionalProperties: false`) |
| LLM interface | `src/agent/llm.hpp`, `rule_based_llm.hpp/.cpp`, `openai_chat.hpp/.cpp`, `curl_transport.hpp/.cpp` | Offline planner base class; optional OpenAI-compatible client over libcurl |
| CSV and dates | `src/agent/csv.hpp/.cpp`, `dates.hpp/.cpp` | RFC 4180 CSV reader, ISO dates with `std::chrono` |
| CLI helpers | `src/agent/cli.hpp/.cpp` | Argument parsing, approver choice, printing step traces |
| Domain types | `src/tokenomics/models.hpp` | `Config`, `Model`, `Team`, `App`, `TokenCounts`, `UsageRow`, `BudgetStatus` |
| Money | `src/tokenomics/money.hpp/.cpp` | `parse_price_micro`, `row_cost_micro`, `divide_round_half_up`, `format_usd`, `share_bp` |
| Data store | `src/tokenomics/data.hpp/.cpp` - `load_store`, `Store` | Loads and validates the five data files; lookups throw `ToolError` for unknown ids |
| Spend and forecast | `src/tokenomics/spend.hpp/.cpp` | `costed_usage`, `spend_by`, `top_consumers`, `daily_spend`, `forecast_budget`, `classify_budget`, `forecast_team` |
| Anomalies | `src/tokenomics/anomalies.hpp/.cpp` | `median`, `median_absolute_deviation`, `robust_score`, `detect_anomalies` with driver attribution |
| Savings | `src/tokenomics/savings.hpp/.cpp` | `cheapest_eligible_model`, `price_usage`, `recommend_savings` (routing and caching) |
| Rate limiter | `src/tokenomics/rate_limiter.hpp/.cpp` | `TokenBucket` (mutex, injected clock), `simulate_burst` with `std::jthread` |
| Usage generator | `src/tokenomics/generator.hpp/.cpp`, `tools/generate_usage.cpp` | `SplitMix64`, `scenario_profiles`, `generate_usage`, `usage_csv`; the `generate-usage` program |
| Tools | `src/tokenomics/tools.hpp/.cpp` - `build_tools` | Seven tools with hand-written schemas; the budget request re-checks its limit and writes the outbox file |
| Planner | `src/tokenomics/planner.hpp/.cpp` - `OfflinePlanner` | Regex keyword rules, answer templates filled only from tool outputs, help text |
| Wiring | `src/tokenomics/app.hpp/.cpp`, `src/main.cpp` | Demo questions, building the agent, `ask` and `demo` commands |

## 5. Data model and planted scenarios

All data is synthetic and lives in `data/`.

| File | Rows | Columns |
|---|---|---|
| `tokenomics.json` | 1 object | organization "Acme Corp", as_of 2026-12-14, month_start 2026-12-01, days_in_month 31, anomaly_window_days 7, anomaly_robust_z 3.5, budget_warning_ratio 0.90, max_increase_ratio 0.50, target_cache_ratio 0.50 |
| `models.csv` | 4 | model_id, provider, input_usd_per_1m, cached_input_usd_per_1m, output_usd_per_1m, quality_tier, context_window |
| `teams.csv` | 6 | team_id, name, cost_center, monthly_budget_usd, rate_limit_rpm |
| `apps.csv` | 11 | app_id, team_id, name, model_id, min_quality_tier, cache_eligible |
| `usage.csv` | 143 | date, app_id, requests, input_tokens, cached_input_tokens, output_tokens (11 apps x 13 days) |

Models (USD per 1M tokens: input / cached input / output, quality tier):

| Model | Provider | Prices | Tier |
|---|---|---|---|
| atlas-large | Atlas Labs | 5.00 / 0.50 / 15.00 | 3 premium |
| nova-pro | Nova AI | 3.00 / 0.30 / 12.00 | 3 premium |
| atlas-mini | Atlas Labs | 0.40 / 0.10 / 1.60 | 2 standard |
| nova-lite | Nova AI | 0.15 / 0.04 / 0.60 | 1 basic |

Relationships: an app belongs to one team and runs on one model; a usage row belongs to one app
and one day. The loader checks that ids are unique, that every app's team and model exist, that
prices have at most 6 decimals, that `cached_input_tokens <= input_tokens`, that each date lies in
the budget month and not after `as_of`, and that no app has two rows for one day. Ratios from the
JSON are converted to basis points (0.90 -> 9000) so later comparisons stay in integers.

`usage.csv` is produced by `generate-usage` from `scenario_profiles()` in `generator.cpp` with
seed 42. The planted scenarios, each asserted in `tests/tokenomics/test_scenarios.cpp` (and the
anomaly days also in `test_anomalies.cpp`):

| Team | Scenario | Result in the data |
|---|---|---|
| TEAM-01 Customer Support | APP-11 support-chat has a retry-loop bug: 6x output tokens on 2026-12-09 and 2026-12-10 | Anomalies on exactly those days (z = 37.9 and 50.4), driver APP-11 output tokens; `projected_over` (9533.32 vs 8000 USD) |
| TEAM-02 Sales Copilot | APP-21 email-drafter needs tier 1 but runs on atlas-large | Largest routing saving (to nova-lite: 3296.21 USD so far, 7860.19 USD per month); already `over_budget` (3972.36 vs 3500 USD) |
| TEAM-03 Engineering Assistants | Both apps grow by 2% of first-day traffic per day | `projected_over` at 13172.98 vs 12000 USD (109.8%) - the budget increase demo |
| TEAM-04 Data Science | Steady, modest use | `ok` (projected 1847.15 of 4000 USD, 46.2%) |
| TEAM-05 Marketing Content | APP-51 campaign-writer is cache-eligible but caches about 10% of input | Cached share 9.4%; caching saving 231.09 USD so far, 551.07 USD per month; `warning` (93.2%) |
| TEAM-06 Legal Review | APP-61 contract-review needs tier 3 and runs on nova-pro, the cheapest tier-3 model | No routing recommendation: the quality constraint is respected; `ok` (65.3%) |

## 6. Core algorithms

Notation: n usage rows (143), a apps (11), m models (4), t teams (6), d days elapsed (13),
w anomaly window (7).

**Row cost (money.cpp, `row_cost_micro`).** Prices are parsed from text into micro-USD per 1M
tokens digit by digit (`"0.15"` -> 150000), never through a `double`. A row costs
`round_half_up(((input - cached) x in_price + cached x cached_price + output x out_price) / 1,000,000)`
micro-USD, with `divide_round_half_up(n, d) = (n + d/2) / d`. Overflow guard: each token count is
at most 10^9 and each price at most 10^9 micro-USD (1,000 USD per 1M), so each product is at most
10^18 and the sum at most 3 x 10^18, below INT64_MAX (about 9.22 x 10^18); larger inputs throw
`std::out_of_range`. O(1).

**Aggregation (spend.cpp).** `costed_usage` prices every row once (O(n log a) for the map
lookups); `spend_by` sums into a `std::map` and computes shares in basis points (O(n log g) for
g groups). `top_consumers` uses `std::partial_sort` to order only the top k: O(g log k).

**Budget forecast (spend.cpp, `forecast_budget`).** days_elapsed = days from month_start through
the last usage date (13); remaining = 31 - 13 = 18. MTD = sum of daily spend; trailing average =
round_half_up(sum of the last min(7, elapsed) days / that count); projected = MTD + average x
remaining. Status precedence: `over_budget` (MTD > budget) > `projected_over` (projected >
budget) > `warning` (projected x 10000 >= budget x 9000) > `ok`. Days until exhausted =
ceil((budget - MTD) / average), 0 if already over, none when the average is 0. O(n + d).

**Robust anomaly score (anomalies.cpp).** For each team and each day with 7 earlier days, take
the median and the MAD (median absolute deviation) of those 7 days:
z = 0.6745 x (x - median) / MAD, flagged when z > 3.5. `median` uses `std::nth_element`
(average O(w)); for an even count the other middle value is the largest element of the lower
half. If MAD is 0 (flat baseline), z is undefined (`std::optional` empty) and the day is flagged
when x > 2 x median. Each flagged day is attributed to the app whose spend rose most above its
own median, then to the token type (input, cached input, output) of that app that rose most.
O(t x d x w) for scoring plus O(a x n) per flagged day.

**Routing savings (savings.cpp, `cheapest_eligible_model`).** For each app, price the app's own
token mix on every model with quality_tier >= the app's min tier and keep the cheapest (ties keep
the smaller id). A model below the tier is skipped before it is priced, so it can never be
recommended. Saving = current cost - cheapest cost (only if positive); monthly projection =
saving x 31 / 13, rounded half up. O(a x (n + m x r)) with r rows per app.

**Caching savings.** For cache-eligible apps whose month-to-date cached share is below the target
(5000 bp), re-price every row with cached_input = max(cached, input x 50%) on the same model.
O(r) per app.

**Token bucket (rate_limiter.cpp, `TokenBucket`).** Capacity = rate_limit_rpm; refill =
rpm / 60 tokens per second. Each `try_acquire` locks a `std::mutex` with `std::lock_guard`, adds
the tokens earned since the last call (lazy refill, capped at capacity) and takes one if at
least one is available. O(1) per call. `simulate_burst` starts `workers` `std::jthread`s that
share one bucket with a frozen clock and count admissions in a `std::atomic<int>`; because the
clock never moves, admitted = min(capacity, requests) exactly (600 of 2000 for TEAM-01).

**Usage generator (generator.cpp).** `SplitMix64` is the reference splitmix64 PRNG (unsigned
arithmetic wraps modulo 2^64, which is well defined). `std::` distributions are not used because
their output differs between standard libraries; `uniform_int` uses a simple modulo, which is
reproducible everywhere (its tiny bias does not matter for synthetic data). Each row always
draws four numbers, so changing one profile does not shift the others' random streams.
O(days x apps).

## 7. Agent design

- **Loop.** `agentcore::Agent::run` sends the system prompt (`kSystemPrompt` in `tools.hpp`),
  the conversation and the 7 tool schemas to the LLM; runs requested tools; repeats until the LLM
  answers with text or 8 model turns have passed.
- **Offline planner.** `OfflinePlanner` (a `RuleBasedLlm`) matches the question with
  `std::regex` rules: budget words -> `budget_status`; "spike / anomal / why did" + team ->
  `detect_spend_anomalies`; "save / saving / cheaper / optimi" -> `recommend_savings`; "price /
  pricing" + model -> `explain_model_pricing`; "rate limit / burst / throttl" ->
  `simulate_rate_limit`; "spend / cost by / breakdown" -> `spend_summary`; "increase / raise" +
  "budget" + team + amount -> `budget_status` then `request_budget_increase`. When nothing
  matches it returns help text; when the amount or team is missing it asks for it instead of
  guessing. Answers are templates filled only from tool outputs.
- **Real LLM.** With `-DAGENT_WITH_CURL=ON` and `--llm openai`, `OpenAiChat` sends the same
  schemas to an OpenAI-compatible chat completions endpoint. Without curl, `--llm openai` prints
  a clear error.

Guardrails:

| Guardrail | Where |
|---|---|
| Tools are the only access to data; the LLM never sees files | `build_tools` captures the read-only `Store` |
| Every argument is validated against a JSON schema with `additionalProperties: false`, id patterns and ranges | `json_schema.cpp`, schemas in `tools.cpp` |
| Exactly one side-effecting tool, `request_budget_increase`, with `requires_approval = true` | `tools.cpp`; `Tools.SevenToolsAndOnlyTheBudgetRequestNeedsApproval` |
| The default approver denies; a prompt is shown only on an interactive terminal | `deny_all`, `make_approver` in `cli.cpp` |
| The 50% rule is re-checked when the tool runs, not only in the planner | `request_budget_increase` handler; `EndToEnd.IncreaseAboveFiftyPercentIsRefusedEvenWhenApproved` |
| Unknown ids return `ToolError` with the list of known ids, never invented data | `Store::team`, `Store::app`, `Store::model` |
| Step limit of 8 model turns | `Agent` constructor default |
| Every answer that mentions savings says they are estimates; forecasts say they are projections | planner templates |

## 8. Technology choices

| Choice | Why | Alternative considered |
|---|---|---|
| C++20 | `std::chrono` calendar dates and weekdays, `std::jthread`, `contains` on maps; strong typing and deterministic integer maths | C++17 (no calendar types or `jthread`), Python (the original reference design) |
| CMake 3.24+ with presets | One command per step on every platform; presets fix build type, warnings and sanitizers | Hand-written Makefiles, Bazel |
| Ninja | Fast, parallel, same generator everywhere | Visual Studio or Make generators |
| FetchContent with URL + SHA-256 | Reproducible dependencies without a package manager | vcpkg, Conan, git submodules |
| nlohmann/json 3.12.0 | Readable JSON for tool schemas, tool outputs and the request file | RapidJSON (faster but harder to read) |
| GoogleTest 1.17.0 | Standard C++ test framework; `gtest_discover_tests` gives one CTest entry per test | Catch2, doctest |
| libcurl (optional) | HTTPS for the OpenAI-compatible client, only when `AGENT_WITH_CURL=ON` | cpr, Boost.Beast |
| Framework-free agent loop | Under 300 lines (`agent.hpp/.cpp`) that are easy to read, test and explain; full control of approval and validation | LangChain-style frameworks (not available for C++ in the same way, and more hidden behaviour) |
| Offline rule-based planner | Deterministic demo, tests and CI without an API key or network | Recorded LLM responses |
| CSV/JSON files + in-memory `Store` | Tiny data set, easy to inspect and diff, loaded and validated once | SQLite or PostgreSQL |
| Integer micro-USD money | Exact prices (0.04 USD per 1M) and reproducible totals | `double` (rounding drift), decimal libraries |
| GitHub Actions: GCC + Clang + ASan/UBSan | Catches compiler-specific issues and undefined behaviour, including in the threaded test | Local-only testing |

## 9. Key design decisions

1. **Money is `std::int64_t` micro-USD.** Prices like 0.04 USD per 1M tokens need sub-cent
   precision; micro-USD makes every price an integer, and one rounding rule (half up) is applied
   in one function.
2. **The LLM never calculates.** All numbers come from domain functions with unit tests; the
   planner only copies values from tool outputs into templates.
3. **Robust statistics for anomalies.** Median and MAD are not pulled up by the outlier itself,
   unlike mean and standard deviation, so a single huge day does not hide the next one.
4. **The forecast uses a 7-day average.** It reacts to recent growth (TEAM-03) instead of
   averaging from the month start. The trade-off is that recent spikes raise it (TEAM-01).
5. **Quality tier is a hard filter.** Cheaper models below the tier are skipped before pricing,
   so no cost saving can outweigh quality.
6. **Approval at execution time.** The budget request checks the team and the 50% rule inside
   the tool, so neither the planner nor a real LLM can bypass it.
7. **Injected clock for the token bucket.** Tests use a manual clock, so refill behaviour and the
   8-thread test are deterministic.
8. **Portable PRNG.** splitmix64 plus integer arithmetic produce identical `usage.csv` bytes with
   any conforming compiler and standard library; a test proves the committed file equals the generator output.

## 10. Security and reliability

- **No secrets in code.** The API key is read from `OPENAI_API_KEY`; `.env` is git-ignored.
- **Input validation.** Every data row is validated on load with the file, line and column in the
  error; every tool argument is validated against its schema.
- **Least privilege.** The only write is one JSON file in the outbox folder, after approval. The
  file name is built from a validated team id (`^TEAM-\d{2}$`), so it cannot escape the folder.
- **No undefined behaviour on the money path.** The overflow guard is enforced and tested at the
  bound; CI runs all tests under AddressSanitizer and UndefinedBehaviorSanitizer.
- **Thread safety.** `TokenBucket` keeps all mutable state behind one mutex; the 8-thread test
  checks that it never admits more than its capacity.
- **Failures are explicit.** `ToolError` goes back to the model as an error step; unexpected
  exceptions are not swallowed. `main` returns exit code 1 for load errors and 2 for usage errors.
- **Logging.** `--verbose` logs only the tool name and status, not arguments.

## 11. Testing

`ctest --preset default` runs 148 tests locally (150 in CI, where libcurl is enabled).

| Area | File | Tests |
|---|---|---|
| Money: parsing, rounding, overflow guard, formatting, shares | `tests/tokenomics/test_money.cpp` | 8 |
| Aggregation, top consumers, forecast arithmetic and status boundaries | `tests/tokenomics/test_spend.cpp` | 8 |
| Median, MAD, robust z, MAD-0 fallback, TEAM-01 anomaly days | `tests/tokenomics/test_anomalies.cpp` | 6 |
| Routing never below the tier, routing and caching estimates | `tests/tokenomics/test_savings.cpp` | 4 |
| Token bucket: capacity, lazy refill, 8 threads x 1,000 attempts, burst | `tests/tokenomics/test_rate_limiter.cpp` | 5 |
| splitmix64 reference values, reproducibility, committed CSV equality | `tests/tokenomics/test_generator.cpp` | 5 |
| Planted scenarios on the real data | `tests/tokenomics/test_scenarios.cpp` | 7 |
| Tool schemas, outputs, 50% limit at execution | `tests/tokenomics/test_tools.cpp` | 7 |
| Planner rules, demo questions, approval denied/approved, CLI demo | `tests/tokenomics/test_end_to_end.cpp` | 8 |
| Agent core (loop, CLI, CSV, dates, JSON schema, OpenAI client, rule-based LLM) | `tests/agent/*.cpp` | 90 (+2 curl tests in CI) |
| **Total** | | **148 local, 150 in CI** |

Tests that need files use `TempDir` (in `tests/tokenomics/fixtures.hpp`), which removes its folder
in the destructor; the real data is found through the `TEST_DATA_DIR` compile definition.

## 12. Limitations and next steps

Limitations:

- The first 7 days of the month cannot be scored for anomalies (no full baseline yet).
- The 7-day forecast is inflated by spikes inside the window and ignores weekly seasonality.
- Savings assume the same token counts on another model; real models tokenize differently.
- Caching estimates assume the cache discount applies to the extra cached share; real providers
  have minimum prefix lengths and cache lifetimes.
- The burst simulation uses a frozen clock; it shows capacity, not real timing.
- One month of data in memory; no persistence or multi-user access.

Next steps:

1. Read usage from a gateway log or billing export, incrementally.
2. Replace the 7-day average with a model that handles weekdays and excludes flagged days.
3. Add evaluation sets for routing (quality checks before switching models).
4. Expose the tools as a service with authentication and role-based approval (requester cannot
   approve their own increase).
5. Send the approved request to the finance system instead of a file.
