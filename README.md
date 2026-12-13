# Enterprise LLM Tokenomics Agent (C++)

[![CI](https://github.com/guptaarya16-alt/enterprise-llm-tokenomics-agent-cpp/actions/workflows/ci.yml/badge.svg)](https://github.com/guptaarya16-alt/enterprise-llm-tokenomics-agent-cpp/actions/workflows/ci.yml)

A C++20 AI agent that helps an AI platform (FinOps-for-AI) team understand the economics of LLM
tokens inside a company: which teams will go over their monthly budget, why spend spiked, where
money can be saved by routing to a cheaper model or caching prompts, whether a team's rate limit
holds under a burst, and how to request a budget increase. All money maths is deterministic
integer arithmetic, and a budget increase request is written only after a human approves it.

**Author:** Arya Gupta

> **Synthetic data.** "Acme Corp", its teams, apps and the models `atlas-large`, `atlas-mini`,
> `nova-pro` and `nova-lite` are fictional. Prices and usage are invented for the demo. Savings
> are estimates, never guarantees.

## What it does

- Prices every usage row in **integer micro-USD** (no floating point on the money path) and
  shows month-to-date spend by team, app or model with shares.
- **Forecasts** each team's month-end spend (month-to-date + 7-day average x remaining days) and
  gives a status: `over_budget`, `projected_over`, `warning` or `ok`.
- Finds **spend anomalies** with a robust z-score (median and MAD of the previous 7 days) and
  names the app and token type that drove each spike.
- Recommends **savings**: the cheapest model that still meets each app's quality tier, and more
  prompt caching for cache-eligible apps. It never recommends a model below the required tier.
- Simulates a **burst** against a thread-safe token bucket rate limiter (`std::jthread`,
  `std::mutex`, `std::atomic`).
- Writes a **budget increase request** to `outbox/` only after human approval, and refuses
  increases above 50% of the current budget ("needs a finance committee review").
- Answers plain-English questions through a small tool-calling agent. The default "LLM" is an
  offline rule-based planner, so the demo, tests and CI need no API key or network.

## Demo

`tokenomics-agent demo` runs three questions. This is the real output (nothing is approved in
the demo, so the budget request is not written):

```text
Question: Which teams will go over budget this month?
  step 1: budget_status({}) -> ok

Budget forecast as of 2026-12-14 (usage through 2026-12-13, 18 days left in the month):
Already over budget: TEAM-02 Sales Copilot.
Projected to go over by month end: TEAM-01 Customer Support, TEAM-03 Engineering Assistants.
Close to the budget: TEAM-05 Marketing Content.
On track: TEAM-06 Legal Review, TEAM-04 Data Science.
- TEAM-02 Sales Copilot: OVER BUDGET. Spent 3972.36 of 3500.00 USD; projected month-end 9602.15 USD (274.4% of budget); the budget is already used up.
- TEAM-01 Customer Support: projected to go over. Spent 3518.58 of 8000.00 USD; projected month-end 9533.32 USD (119.2% of budget); at the current pace the budget runs out on 2026-12-27.
- TEAM-03 Engineering Assistants: projected to go over. Spent 5321.18 of 12000.00 USD; projected month-end 13172.98 USD (109.8% of budget); at the current pace the budget runs out on 2026-12-29.
- TEAM-05 Marketing Content: warning, forecast close to the budget. Spent 1010.25 of 2600.00 USD; projected month-end 2423.06 USD (93.2% of budget); at the current pace the budget lasts beyond the end of the month.
- TEAM-06 Legal Review: on track. Spent 671.65 of 2500.00 USD; projected month-end 1633.03 USD (65.3% of budget); at the current pace the budget lasts beyond the end of the month.
- TEAM-04 Data Science: on track. Spent 771.46 of 4000.00 USD; projected month-end 1847.15 USD (46.2% of budget); at the current pace the budget lasts beyond the end of the month.
Forecast = month-to-date spend + 7-day average daily spend x remaining days; it is a projection, not a certainty.


Question: Why did TEAM-01's spend spike, and how can it save money?
  step 1: detect_spend_anomalies({"team_id":"TEAM-01"}) -> ok
  step 2: recommend_savings({"team_id":"TEAM-01"}) -> ok

Spend anomalies for TEAM-01 (robust z = 0.6745 x (spend - median) / MAD over the previous 7 days; flagged when z > 3.5):
- TEAM-01 on 2026-12-09: 680.79 USD vs a median of 206.35 USD (z = 37.9). Driver: APP-11 support-chat, output tokens (+475.46 USD).
- TEAM-01 on 2026-12-10: 681.59 USD vs a median of 210.75 USD (z = 50.4). Driver: APP-11 support-chat, output tokens (+470.47 USD).
A sudden jump in output tokens in one app often means a retry loop or runaway generation; check that app's logs.

Savings estimates for TEAM-01:
- Route APP-12 ticket-summarizer from atlas-mini to nova-lite (tier 1, app needs tier 1): about 169.82 USD so far this month, about 404.94 USD per month.
- APP-11 support-chat already uses nova-pro, the cheapest model that meets its required quality tier 3; no routing change recommended.
Savings are estimates from re-pricing month-to-date token usage; they are not guaranteed.


Question: Increase the budget for TEAM-03 by 1500 USD.
  step 1: budget_status({"team_id":"TEAM-03"}) -> ok
  step 2: request_budget_increase({"team_id":"TEAM-03","amount_usd":1500,"justification":"Forecast as of 2026-12-14: projected month-end spend 13172.98 USD vs budget 12000.00 USD (109.8% of budget, status projected_over)."}) -> rejected

Budget forecast as of 2026-12-14 (usage through 2026-12-13, 18 days left in the month):
- TEAM-03 Engineering Assistants: projected to go over. Spent 5321.18 of 12000.00 USD; projected month-end 13172.98 USD (109.8% of budget); at the current pace the budget runs out on 2026-12-29.
Forecast = month-to-date spend + 7-day average daily spend x remaining days; it is a projection, not a certainty.

The budget increase request for TEAM-03 (+1500 USD) was NOT submitted: it needs human approval. Run again with --approve, or answer 'y' at the prompt, to submit it.
```

With approval (`--approve`, or answering `y` at the prompt) the last step returns `ok`:

```text
Budget increase request submitted for finance review: TEAM-03 +1500 USD (12000 -> 13500 USD). Saved to outbox/budget-request-TEAM-03.json.
```

## How it works

- `data/` holds the synthetic company: settings, 4 models, 6 teams, 11 apps and 143 daily
  usage rows. The loader validates every row and parses prices into integer micro-USD.
- Domain functions in `src/tokenomics/` do all the maths: cost, aggregation, forecast,
  anomalies, savings and the rate limiter. They are deterministic and unit tested.
- Seven **tools** wrap those functions with JSON schemas. The agent loop sends the question and
  the schemas to the LLM, validates each tool call against its schema and runs the tool.
- The LLM only chooses tools and writes the answer; it never does the arithmetic.
- `request_budget_increase` is marked `requires_approval`. The loop asks a human first; if the
  answer is no, the step is `rejected` and nothing is written.

```mermaid
flowchart LR
    U[Platform lead] -->|question| CLI[tokenomics-agent CLI]
    CLI --> AG[Agent loop]
    AG <-->|tool schemas and results| LLM[Offline planner or OpenAI]
    AG -->|validated call| T[Seven tools]
    T --> D[Domain logic - cost forecast anomalies savings]
    D --> S[In-memory store from CSV and JSON]
    T -->|budget request| H{Human approval}
    H -->|yes| O[Outbox JSON file]
    H -->|no| R[Step rejected]
```

## Quick start

Requires a C++20 compiler (GCC or Clang), CMake 3.24+ and Ninja. The first configure downloads
nlohmann/json and GoogleTest with CMake FetchContent.

```powershell
# Windows PowerShell (for example with a WinLibs MinGW-w64 GCC toolchain, CMake and Ninja on PATH)
git clone https://github.com/guptaarya16-alt/enterprise-llm-tokenomics-agent-cpp.git
cd enterprise-llm-tokenomics-agent-cpp
cmake --preset default
cmake --build --preset default
ctest --preset default
.\build\default\tokenomics-agent.exe demo
```

```bash
# macOS / Linux
git clone https://github.com/guptaarya16-alt/enterprise-llm-tokenomics-agent-cpp.git
cd enterprise-llm-tokenomics-agent-cpp
cmake --preset default
cmake --build --preset default
ctest --preset default
./build/default/tokenomics-agent demo
```

Ask your own questions. You are prompted before a budget request is written; `--approve`
approves automatically and `--outbox` chooses the folder for the request file:

```bash
./build/default/tokenomics-agent ask "How can we save money?"
./build/default/tokenomics-agent ask "Simulate a burst of 2000 requests for TEAM-01 with 8 workers"
./build/default/tokenomics-agent --approve --outbox outbox ask "Increase the budget for TEAM-03 by 1500 USD."
./build/default/tokenomics-agent --verbose ask "Show spend by model"
```
Regenerate the synthetic usage file (fixed seed 42, so the output is identical every time):

```bash
./build/default/generate-usage data/usage.csv
```

Other questions to try: "Show spend by model", "Explain the pricing of atlas-mini",
"Why did TEAM-01's spend spike?".

## Use a real LLM (optional)

The offline planner is the default. To let a real OpenAI-compatible model choose the tools,
build with libcurl (Linux: `sudo apt-get install libcurl4-openssl-dev`) and set environment
variables (see `.env.example`):

```bash
cmake --preset default -DAGENT_WITH_CURL=ON
cmake --build --preset default
export OPENAI_API_KEY=...            # never commit a key
export OPENAI_MODEL=gpt-4.1-mini     # optional
export OPENAI_BASE_URL=https://...   # optional, any OpenAI-compatible endpoint
./build/default/tokenomics-agent --llm openai ask "Which teams will go over budget this month?"
```

The same tools, schema validation, step limit and approval gate apply; the model never sees the
files and never does the money maths.

## Project structure

```text
.
|-- CMakeLists.txt, CMakePresets.json    build targets and presets (default, debug, ci, asan)
|-- cmake/                               compiler warnings and FetchContent dependencies
|-- data/                                tokenomics.json, models.csv, teams.csv, apps.csv, usage.csv
|-- src/
|   |-- agent/                           reusable agent core: loop, tools, schemas, CSV, dates, LLMs, CLI
|   |-- tokenomics/                      domain: money, data, spend, anomalies, savings,
|   |                                    rate_limiter, generator, tools, planner, app
|   `-- main.cpp                         tokenomics-agent entry point
|-- tools/generate_usage.cpp             generate-usage entry point
|-- tests/
|   |-- agent/                           tests for the agent core
|   `-- tokenomics/                      domain, scenario, tool and end-to-end tests
|-- docs/                                business problem, architecture, tech stack, interview guide
`-- .github/workflows/ci.yml             GCC, Clang and sanitizer builds
```

## Testing

```bash
ctest --preset default
```

148 GoogleTest tests run locally: 90 for the agent core and 58 for this domain (money parsing
and rounding, the overflow guard, aggregation, forecast arithmetic, status boundaries,
median/MAD, anomalies, routing and caching savings, generator reproducibility against the
committed CSV, the token bucket under 8 threads, tool schemas, the planted scenarios, the
planner, the approval gate, the 50% limit and the CLI demo). CI also builds with libcurl (2 more
tests, 150 in total), with both GCC and Clang, and runs everything under AddressSanitizer and
UndefinedBehaviorSanitizer.

## Documentation

- [Business problem](docs/BUSINESS_PROBLEM.md) - who has the problem, why it matters and how the agent helps
- [Architecture](docs/ARCHITECTURE.md) - design, data model, algorithms and key decisions
- [Tech stack](docs/TECH_STACK.md) - every technology used and why it was chosen
- [Interview questions](docs/INTERVIEW_QUESTIONS.md) - questions, model answers and coding practice for this project

## License

MIT - see [LICENSE](LICENSE).
