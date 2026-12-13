# Interview Questions - Enterprise LLM Tokenomics Agent (C++)

Author: Arya Gupta

How to use this guide: practise the answers aloud until they sound like your own words. Run
`ctest --preset default` and `tokenomics-agent demo` before an interview so the numbers are
fresh, and keep the files mentioned in each answer open so you can point to the exact function.
Only claim what is true for you: before the interview, do the hand checks quoted in the answers
yourself (see Q40).

## 1. Elevator pitch (30 seconds)

"I built an LLM tokenomics agent in modern C++ for a fictional company's AI platform team. It
prices every LLM usage row exactly in integer micro-dollars, forecasts which teams will go over
their monthly budget, finds spend spikes with a robust z-score and names the app and token type
behind them, and recommends savings - a cheaper model that still meets each app's quality tier,
or more prompt caching. It also simulates bursts against a thread-safe token bucket. The language
model only chooses tools and explains results; it never does the maths. The one action, a budget
increase request, is written only after a human approves and is refused above 50% of the budget.
It runs offline, has 148 GoogleTest tests and CI with GCC, Clang and sanitizers."

## 2. Two-minute walkthrough

"The project is a CMake build with a reusable agent library, `agent_core`, a domain library,
`tokenomics_lib`, two programs - `tokenomics-agent` and `generate-usage` - and one test binary.

At the bottom, `data.cpp` loads five files from `data/` into a read-only `Store`: settings, four
fictional models with prices, six teams with budgets and rate limits, eleven apps, and 143 daily
usage rows. Prices like `0.15` are parsed digit by digit into micro-USD per million tokens, so
money never touches floating point.

`money.cpp` prices a row: uncached input, cached input and output tokens times their prices,
divided by one million and rounded half up, with a documented overflow bound. `spend.cpp`
aggregates by team, app or model and forecasts each team's month end: month-to-date plus the
7-day average times the remaining days. `anomalies.cpp` compares each day with the median and MAD
of the previous seven days. `savings.cpp` re-prices each app's tokens on every model that meets
its quality tier. `rate_limiter.cpp` has a token bucket protected by a mutex, with an injected
clock so tests are deterministic.

On top, `tools.cpp` wraps these in seven tools with JSON schemas. The agent loop validates every
call against its schema; the budget request is the only tool that needs approval, and it
re-checks the 50% rule when it runs. The default LLM is an offline regex planner, so the demo and
CI need no key; with libcurl it can call an OpenAI-compatible API instead. The usage file itself
is generated with a portable splitmix64 generator and seed 42, and a test proves the committed
file matches the generator byte for byte."

## 3. Live demo script

Build once with the README quick start (`cmake --preset default`, `cmake --build --preset
default`, `ctest --preset default`). Then:

1. `tokenomics-agent demo` - point out:
   - Question 1: TEAM-02 is already over budget (3972.36 of 3500.00 USD); TEAM-01 and TEAM-03
     are projected over; TEAM-05 is a warning at 93.2%. Every number comes from `budget_status`.
   - Question 2: two anomalies for TEAM-01, 2026-12-09 (z = 37.9) and 2026-12-10 (z = 50.4),
     driven by APP-11 support-chat output tokens - a retry-loop pattern. Then the savings: APP-12
     could move to nova-lite, while APP-11 already uses the cheapest tier-3 model.
   - Question 3: `budget_status` then `request_budget_increase ... -> rejected`, and the answer
     "was NOT submitted: it needs human approval."
2. `tokenomics-agent --approve --outbox demo-outbox ask "Increase the budget for TEAM-03 by 1500
   USD."` - the second step is `-> ok` and the answer says "Saved to
   demo-outbox/budget-request-TEAM-03.json". Open the file: current 12000, requested 1500, new
   13500, the forecast under `evidence`, status `submitted_for_finance_review`.
3. `tokenomics-agent --approve ask "Increase the budget for TEAM-03 by 9000 USD."` - even with
   approval the second step ends `-> error` and the answer says "The budget increase request was
   NOT submitted: Requested increase of 9000 USD is more than 50% of TEAM-03's current budget of
   12000 USD; this needs a finance committee review."
4. `tokenomics-agent ask "How can we save money?"` - APP-21 email-drafter from atlas-large to
   nova-lite saves about 7860.19 USD per month; APP-51 caching about 551.07 USD per month.
   TEAM-06's contract-review app is not moved because it needs tier 3.
5. `tokenomics-agent ask "Simulate a burst of 2000 requests for TEAM-01 with 8 workers"` -
   600 admitted, 1400 throttled, refill 10.00 per second.
6. Optional: `tokenomics-agent ask "Why did TEAM-09 spike?"` returns `-> error` and "Unknown team
   TEAM-09. Known teams: TEAM-01, TEAM-02, TEAM-03, TEAM-04, TEAM-05, TEAM-06." - the agent reports the problem instead of
   inventing data.

## 4. Questions and answers

### 4.1 Business and product

**Q1. What problem does this project solve, and for whom?**

**Answer:** Companies that use LLMs pay per token, with different prices per model and per token
type. The AI platform or FinOps-for-AI team must answer the same questions every month: which
teams will exceed their budget, why spend spiked, where to save without hurting quality, whether
rate limits hold, and whether a team should get more budget. The agent answers those questions
from the usage data with exact, explainable numbers, and turns a budget increase into a written
request with the forecast attached - only after a human approves.

**Q2. What is a token, and why are there three prices?**

**Answer:** A token is a small piece of text, roughly three quarters of an English word. Input
tokens are the prompt; output tokens are generated, which costs the provider more compute, so
they are the most expensive (for example 1.60 vs 0.40 USD per million for `atlas-mini`). Cached
input tokens are a repeated prompt prefix the provider has already processed, billed at a
discount (0.10 USD for `atlas-mini`). That is why the cost formula prices uncached input, cached
input and output separately.

**Q3. What does the agent find in the demo data?**

**Answer:** Six planted scenarios, each asserted in `test_scenarios.cpp`: TEAM-01 has a
retry-loop spike on 2026-12-09 and -10 and is projected over budget; TEAM-02 runs a tier-1 app on
the premium `atlas-large` model, is already over budget and has the largest routing saving
(7860.19 USD per month); TEAM-03 grows steadily and is projected at 109.8% of its budget, which
drives the budget-increase demo; TEAM-04 is comfortably under budget; TEAM-05 caches only 9.4% of
a cache-eligible app's input; TEAM-06 needs tier 3 and already uses the cheapest tier-3 model, so
the agent recommends nothing - showing that quality is respected.

**Q4. Why do you call the savings "estimates"?**

**Answer:** They re-price this month's token counts on another model or with a higher cached
share. Real savings depend on things the data does not show: another model tokenizes text
differently, answer quality might need longer prompts, and caches have minimum prefix lengths and
lifetimes. So every savings output ends with "Savings are estimates from re-pricing month-to-date
token usage; they are not guaranteed." It is a ranked list of where to look, not a promise.

**Q5. Why does a budget increase need approval and a 50% limit?**

**Answer:** Money changes should never be made by a model alone. The tool is marked
`requires_approval`, and the default approver denies, so nothing is written without a human. The
50% limit (`max_increase_ratio` in `tokenomics.json`) models a common finance rule: small top-ups
can be approved by the platform lead, large ones need a committee. The check runs inside the tool
at execution time, so even an approved request for 9000 USD on a 12000 USD budget is refused.

### 4.2 Architecture and design

**Q6. Walk me through the architecture.**

**Answer:** Four layers. Data: `load_store` validates the files into a read-only `Store`. Domain:
pure functions in `money`, `spend`, `anomalies`, `savings`, `rate_limiter` and `generator`, all
unit-tested and unaware of the agent. Tools: `build_tools` wraps them with JSON schemas and turns
results into JSON. Agent: `agentcore::Agent` runs the tool-calling loop with an LLM - the
`OfflinePlanner` by default or `OpenAiChat`. `main.cpp` and `app.cpp` wire it together for `ask`
and `demo`. Dependencies point downwards only: the domain does not know the agent exists.

**Q7. Why is the LLM not allowed to do the maths?**

**Answer:** LLMs are good at choosing steps and writing explanations, but they can get arithmetic
wrong and they are not deterministic. Budgets and savings must be exact and reproducible, and a
finance partner must be able to check them. So the model can only call tools; every number in an
answer is copied from a tool output, and the planner's templates contain no maths at all.

**Q8. How do you validate the input data?**

**Answer:** In `data.cpp`, on load: unique ids; quality tiers 1 to 3; prices non-negative with at
most six decimals; apps refer to existing teams and models; usage dates lie inside the budget
month and not after `as_of`; `cached_input_tokens <= input_tokens`; and only one row per app per
day. Each error names the file, the line and the column, and `main` exits with code 1. Bad data
fails loudly at start-up instead of producing a wrong forecast later.

**Q9. How would you add a new tool, for example "cost per request by app"?**

**Answer:** Write a domain function in `spend.cpp` with a unit test on the tiny fixture; add a
`Tool` in `build_tools` with a schema (`additionalProperties: false`, an id pattern); add a
planner rule and an answer template in `planner.cpp`; then add an end-to-end test. Nothing in the
agent core changes, which is the point of keeping the loop generic.

**Q10. Why micro-dollars and not cents?**

**Answer:** Token prices are tiny: `nova-lite` costs 0.04 USD per million cached tokens, so a
single row can cost a fraction of a cent. Cents would round most rows to zero. Micro-USD makes
every price in the data an exact integer, rows round to the nearest micro-dollar, and only the
final display rounds to cents with `format_usd`.

### 4.3 AI agent and LLM

**Q11. How does the agent loop work?**

**Answer:** `Agent::run` sends the system prompt, the conversation and the seven tool schemas to
the LLM. If the LLM asks for tool calls, the agent validates the arguments against the schema,
asks the approver for side-effecting tools, runs the handler, records a `Step` and appends the
result to the conversation. If the LLM replies with text, that is the answer. It stops after 8
model turns at most, so a confused model cannot loop forever.

**Q12. What guardrails are there?**

**Answer:** Tools are the only access to data; schemas with `additionalProperties: false`,
patterns like `^TEAM-\d{2}$` and ranges (requests 1-100000, workers 1-16, justification 10-300
characters) are checked before any code runs; only `request_budget_increase` has side effects and
it needs approval; the default approver denies; the 50% rule is re-checked at execution; unknown
ids produce a `ToolError` listing the known ids; every call is recorded in the step trace; and
`--verbose` logs only tool names and statuses, not arguments.

**Q13. How does the offline planner work, and what are its limits?**

**Answer:** `OfflinePlanner` derives from the core's `RuleBasedLlm`. It matches the question
case-insensitively with `std::regex` rules, in order: budget words, "spike / anomal / why did", "save /
cheaper / optimi", "price / pricing" plus a model id, "rate limit / burst / throttl", and "spend /
breakdown". A budget increase needs "increase" or "raise", the word budget, a team and an amount;
if the amount is missing it asks "How much", and decimals are rejected because budgets are whole
dollars. Its limit is obvious: it only understands phrasings its rules cover, and anything else
gets help text instead of a guess.

**Q14. What does the model see when the human says no?**

**Answer:** The step gets status `rejected` and the output "Not executed: a human reviewer did
not approve this action." That goes back to the LLM like any tool result, so it can explain the
situation. The planner's answer then says the request "was NOT submitted: it needs human
approval" and how to approve. The test `EndToEnd.BudgetIncreaseIsNotSubmittedWithoutApproval`
also checks that no file was written.

**Q15. How would you evaluate a real LLM with these tools?**

**Answer:** Build a set of questions with the expected tool calls and arguments - the demo
questions are a start - and run them against the model, comparing the step traces. Then check
answers for numbers that do not appear in tool outputs (a hallucination check), test refusal
cases such as unknown teams and amounts above 50%, and track cost and latency per question. The
offline planner gives a deterministic baseline to compare with.

### 4.4 Algorithms and data structures

**Q16. Explain the cost formula and the overflow guard.**

**Answer:** `row_cost_micro` computes `(input - cached) x input_price + cached x cached_price +
output x output_price` with prices in micro-USD per million tokens, then divides by 1,000,000
rounding half up: `(n + 500000) / 1000000`. Signed overflow is undefined behaviour in C++, so the
bound is explicit: at most 10^9 tokens per type and 10^9 micro-USD per million tokens, so each
product is at most 10^18 and the sum at most 3 x 10^18, below INT64_MAX (about 9.22 x 10^18).
Values above the bound throw `std::out_of_range`; `Money.OverflowGuardAcceptsTheBoundAndRejectsBeyondIt`
tests both sides.

**Q17. How does the budget forecast work, and what is its weakness?**

**Answer:** `forecast_budget` takes the team's daily spend: days elapsed is 13 (2026-12-01 to
2026-12-13), so 18 days remain. Projected = month-to-date + the average of the last 7 days x 18.
Status precedence is over_budget, then projected_over, then warning (projected at least 90% of
the budget, compared as `projected x 10000 >= budget x 9000` to stay in integers), then ok. The
weakness: a spike inside the last 7 days raises the average. TEAM-01's 9533.32 USD forecast
includes its two retry-loop days; if the bug is fixed, the real month end will be lower. I would
exclude flagged days from the average as a next step.

**Q18. Why median and MAD instead of mean and standard deviation? Why 0.6745?**

**Answer:** One huge day pulls the mean up and inflates the standard deviation, which can hide
the next spike. The median and the median absolute deviation barely move. For normally
distributed data the MAD is about 0.6745 times the standard deviation, so
`0.6745 x (x - median) / MAD` is on the same scale as a normal z-score, and 3.5 is the usual
cut-off for this "modified z-score". If the MAD is 0 (a perfectly flat week), z would divide by
zero, so the code flags the day when spend is more than twice the median and says so.

**Q19. How do you compute the median with `std::nth_element`?**

**Answer:** `nth_element(begin, middle, end)` partially reorders the vector so that `*middle` is
the element a full sort would put there, with smaller-or-equal elements before it. That is
average O(n) instead of O(n log n). For an odd count that element is the median. For an even
count I also need the largest element of the lower half, which is `*std::max_element(begin,
middle)` because everything before `middle` is already less than or equal to it. `median` takes
the vector by value because `nth_element` reorders it.

**Q20. How do you know which app and token type caused a spike?**

**Answer:** For a flagged day, `attribute` computes each app's own daily series and how far that
day is above the app's median of the previous seven days; the app with the largest rise is the
driver. Then it does the same for the driver app's three token types, using `row_cost_micro` on
single-type token counts so the pricing rule exists only once. For TEAM-01 on 2026-12-09 that is
APP-11 support-chat, output tokens, +475.46 USD.

**Q21. How do you find the cheapest model that meets a quality tier?**

**Answer:** `cheapest_eligible_model` iterates over all models, skips any with
`quality_tier < min_tier` before pricing it, prices the app's own token rows on each remaining
model and keeps the cheapest; ties keep the smaller id because the `std::map` iterates in id
order and only a strictly cheaper model replaces the best. Pricing the app's real token mix
matters, because the cheapest model for an output-heavy app can differ from the cheapest for an
input-heavy one. Cost is O(models x rows of the app). `Savings.CheapestModelNeverGoesBelowTheRequiredTier`
checks the constraint.

**Q22. Why `std::partial_sort` for top consumers?**

**Answer:** The user asks for the top k (default 6), not a full ranking. `partial_sort` orders
only the first k in O(n log k); the rest stay unordered and are dropped with `resize`. The
comparator sorts by spend descending and then by id, so ties always come out in the same order.

**Q23. How does the token bucket work, and why lazy refill?**

**Answer:** The bucket holds up to `capacity` tokens (the team's requests per minute) and refills
at rpm / 60 per second. `try_acquire` locks the mutex, adds the tokens earned since the last call
(capped at capacity), and takes one if at least one is there. Lazy refill means there is no
background thread or timer: the state only changes when someone asks, which is simpler, uses no
CPU when idle and is deterministic with an injected clock. With a frozen clock, a burst admits
exactly min(capacity, requests).

### 4.5 C++ and code quality

**Q24. Where do you use RAII?**

**Answer:** Everywhere a resource is acquired. `std::lock_guard` in `TokenBucket::try_acquire`
unlocks the mutex on every return path. In `simulate_burst` the `std::jthread`s live in an inner
scope and join in their destructors, so the admitted count is read only after all workers
finished. The request file's `std::ofstream` closes when the handler returns or throws. In the
core, curl handles are `std::unique_ptr`s with `curl_easy_cleanup` as deleter, and the tests'
`TempDir` removes its folder in its destructor. There is no raw `new` or `delete`.

**Q25. How do you express ownership with smart pointers?**

**Answer:** Only where something is owned polymorphically: the `Agent` owns its LLM through
`std::unique_ptr<Llm>`, and `OpenAiChat` owns its `std::unique_ptr<HttpTransport>`. Everything
else is a value: `Store` owns its maps and vectors directly. No `shared_ptr` is needed because
every object has exactly one owner. The tool lambdas capture the `Store` by reference, and
`main` keeps the store alive longer than the agent.

**Q26. Where do move semantics matter?**

**Answer:** `Agent` is move-only - copying is deleted because it owns a `unique_ptr`, and the
core tests check that with `static_assert`. `median_absolute_deviation` builds a vector of
deviations and moves it into `median`, which takes its argument by value. `top_consumers` takes
its vector by value, sorts it and returns it, so the caller can move in and nothing is copied.
Anomalies are `push_back(std::move(anomaly))`. `TokenBucket` is neither copyable nor movable,
because it holds a `std::mutex`.

**Q27. How do you use const correctness?**

**Answer:** Read-only inputs are `const T&` or `std::string_view`; `build_tools` takes
`const Store&`; `Store`'s lookups are `const` member functions; constants are `inline constexpr`.
`TokenBucket`'s capacity, rate and clock are `const` members. One honest exception:
`TokenBucket::available()` is not `const`, because reading the level performs the lazy refill
and locks the mutex. I could make the mutex and state `mutable`, but I preferred to show that the
call changes state.

**Q28. When do you use references and when pointers?**

**Answer:** A reference when the object must exist: `Store::team(id)` returns `const Team&` and
throws `ToolError` for an unknown id, so callers never check for null. A pointer when "absent" is
a valid answer: `cheapest_eligible_model` returns `const Model*`, `nullptr` when no model meets
the tier. `Store::apps_of` returns `std::vector<const App*>` - non-owning pointers into the store,
cheaper than copying the apps.

**Q29. Which STL containers and algorithms did you choose, and why?**

**Answer:** `std::map<std::string, T, std::less<>>` for models, teams and apps: sorted iteration
gives stable output and deterministic tie-breaks, and `std::less<>` allows lookup by
`std::string_view` without building a `std::string`. `std::vector` for rows and results,
`std::set` of (day, app) pairs to detect duplicate usage rows, `std::array` for the three token
types. Algorithms: `nth_element` for medians, `partial_sort` for top k, `sort` with an id
tie-break, `accumulate` for sums, `transform` with `back_inserter` for deviations, `clamp` in
the generator.

**Q30. Where do you use `std::function` and lambdas?**

**Answer:** Tool handlers are `std::function`s built from lambdas that capture the store and the
outbox path. The approver is a `std::function<bool(tool, args)>`. The token bucket's clock is a
`std::function<steady_clock::time_point()>`: production code could pass `steady_clock::now`,
`simulate_burst` passes a lambda returning a frozen time, and the tests pass a manual clock they
can advance. Comparators for `sort` and `partial_sort` are lambdas.

**Q31. Where do `std::optional` and `std::variant` fit naturally?**

**Answer:** `BudgetForecast::days_until_exhausted` is `std::optional<int>`: there is no date when
the average spend is 0, and an empty optional says that better than -1. `RobustScore::z` is
empty when the MAD is 0. In the planner, small helpers return `std::optional<int>` for numbers
found in the question and use `value_or(1000)` for defaults. `RuleBasedLlm::next_step` returns
`std::variant<ToolRequest, std::string>`: either call a tool or answer, never both.

**Q32. Exceptions or error codes?**

**Answer:** Exceptions, in three kinds. `ToolError` is for expected user mistakes (unknown team,
amount above 50%); the agent catches it and returns it to the model as an error step. Standard
exceptions such as `std::invalid_argument` are for bad data at load time; `main` turns them into
an error message and exit code 1. Anything else propagates, because hiding a bug is worse than
crashing. I use an error code in one place, `create_directories(outbox, error)`, because a
missing folder is expected and is converted into a clear `ToolError`.

**Q33. Why do some classes have virtual destructors?**

**Answer:** `Llm` and `HttpTransport` are polymorphic bases that are deleted through a base
pointer (`std::unique_ptr<Llm>` holds an `OfflinePlanner`). Without a virtual destructor that
deletion is undefined behaviour. Both declare `virtual ~Llm() = default;` and the build enables
`-Wnon-virtual-dtor` to catch mistakes. Domain types like `Store` or `TokenBucket` are not
polymorphic, so they have no virtual functions at all.

**Q34. What undefined behaviour did you guard against, and how do sanitizers help?**

**Answer:** Signed integer overflow is UB, so the money path has an explicit bound (Q16). The
generator uses `std::uint64_t`, where wrap-around is defined, which is what splitmix64 needs. A
data race is UB, so all mutable bucket state is behind one mutex and the counter is a
`std::atomic<int>`. Out-of-range indexing is avoided with sizes checked before use. CI runs every
test under AddressSanitizer and UndefinedBehaviorSanitizer, including the 8-thread test. I have
not added ThreadSanitizer to CI yet; that would be the next sanitizer for the rate limiter.

**Q35. How are the CMake targets organised?**

**Answer:** `agent_core` is a static library with the reusable loop; it links nlohmann/json
publicly and libcurl only with `AGENT_WITH_CURL=ON`. `tokenomics_lib` contains the domain and
links `agent_core` and `Threads::Threads` publicly, because `std::jthread` needs the thread
library. `tokenomics-agent` and `generate-usage` link `tokenomics_lib` privately;
`tokenomics_tests` links it with `GTest::gtest_main`. Data paths are compile definitions
(`DEFAULT_DATA_DIR`, `TEST_DATA_DIR`), and warnings are applied to our targets only, never to
third-party code.

### 4.6 Testing and reliability

**Q36. How did you test the project?**

**Answer:** 148 GoogleTest tests locally (150 in CI with the curl tests): 90 for the agent core
and 58 for the domain. Unit tests use a tiny hand-made fixture with exact expected numbers, for
example forecast arithmetic and status boundaries. Scenario tests assert the planted outcomes on
the real data. Tool tests check schemas and the 50% rule (6000 USD allowed, 6001 refused for
TEAM-03). End-to-end tests run the planner questions, approval denied and approved with a
temporary outbox, and the CLI demo.

**Q37. How do you test multithreaded code deterministically?**

**Answer:** By removing time from the equation. The bucket takes its clock as a parameter, so
`TokenBucket.RefillsLazilyFromTheInjectedClock` advances a manual clock by exact amounts. For
concurrency, `TokenBucket.EightThreadsNeverOverAdmit` runs 8 threads x 1,000 attempts against one
bucket with a frozen clock: whatever the interleaving, exactly `capacity` attempts must succeed.
A missing lock would show up as over-admission, and ASan/UBSan run the same test in CI.

**Q38. How do you keep the generated data reproducible?**

**Answer:** `std::` random distributions are not specified bit-for-bit, so libstdc++ and libc++
can give different numbers for the same seed. I implemented splitmix64 (a test checks its first
outputs against the reference values) and use only integer arithmetic in the generator. Each row
always draws four numbers, so changing one app's profile does not shift the others.
`Generator.CommittedUsageFileEqualsTheGeneratorOutput` regenerates the rows and compares them
with the committed `usage.csv`, and the file is written in binary mode so line endings never
differ.

**Q39. How do you test the approval gate?**

**Answer:** End-to-end tests build the agent with different approvers. With the default deny,
the second step is `rejected`, the answer says it needs human approval, and the temporary outbox
folder is never created. With an approve-all approver, the step is `ok` and the JSON file contains the
current budget, the increase, the new budget and the forecast as evidence. A third test approves
an increase above 50% and checks that the tool still refuses and writes nothing.

### 4.7 Scaling, production and behaviour

**Q40. Did you use AI tools to build this project?**

**Answer:** Yes, and I am open about it. I built this project with an AI coding assistant, which
generated much of the code and documentation from my requirements, and the commits carry a
"Co-authored-by: Copilot" trailer. What I own is the understanding and the checking: I read every
module, built it, ran the tests and the demo, and verified key results myself. For example, I
checked the `atlas-mini` pricing example by hand: 1000 requests x 2000 input tokens is 2,000,000
tokens at 0.40 USD per million = 0.80 USD, and 1000 x 500 output tokens is 500,000 tokens at
1.60 USD per million = 0.80 USD, so 1.60 USD - matching `explain_model_pricing`. I also checked
the burst simulation: TEAM-01 allows 600 requests per minute, so a frozen-clock burst of 2000
admits 600 and throttles 1400, and the refill rate is 600 / 60 = 10 per second, so the throttled
requests need 1400 / 10 = 140 seconds - exactly what the tool prints. I am happy to change
something live, for example set `budget_warning_ratio` to 0.95 and show TEAM-05 (forecast 93.2%
of its budget) move from `warning` to `ok`, or add a new tool with a test.

**Q41. How would this scale to a real company?**

**Answer:** The algorithms are linear in the number of usage rows. A real gateway produces
millions of rows a day, so I would pre-aggregate to (day, app, model) in a warehouse and keep the
same `Store` interface on top. The tools would run behind an HTTP service with caching per day.
The token bucket would move to a shared store such as Redis for a fleet of gateways; the
in-process version is still the right model for a single instance.

**Q42. What would you need for production?**

**Answer:** Authentication and role-based approval with separation of duties - a team lead
cannot approve their own increase; the request sent to the finance system instead of a file;
real price lists with effective dates; a better forecast that handles weekdays and excludes
flagged days; quality evaluations before acting on a routing recommendation; alerting for
anomalies; and an evaluation set for the LLM's tool choices.

**Q43. What was the hardest part, and what would you do differently?**

**Answer:** Making the planted scenarios true at the same time while keeping the generator
simple: the TEAM-03 budget had to be set so the forecast lands near 110%, and the spike had to be
large enough to be flagged but still realistic. I learned that the 7-day forecast double-counts
a recent spike, which you can see in TEAM-01. Next time I would make the forecast exclude
anomalous days from the start and add ThreadSanitizer to CI.

**Q44. A team lead says your forecast is wrong. What do you do?**

**Answer:** Show the inputs: month-to-date spend, the 7-day average, the 18 remaining days and
the formula printed with every forecast ("it is a projection, not a certainty"). If their spend
pattern explains the gap - for example a fixed bug or a planned launch - that is information the
model does not have, and the right answer is to adjust the forecast method or record an
exception, not to argue. The point of exact, explainable numbers is that the discussion is about
assumptions, not arithmetic.

## 5. Live coding practice

Each solution is a complete C++20 program that uses only the standard library and checks itself
with `assert`. Compile and run, for example:

```text
g++ -std=c++20 -Wall -Wextra -O1 exercise.cpp -o exercise && ./exercise
```

(On older Linux toolchains add `-pthread` for Exercise 5.)

### Exercise 1 - Row cost in integer micro-dollars

**Problem:** Prices are integer micro-USD per 1M tokens. Write `row_cost_micro(prices, input,
cached, output)` that returns
`round_half_up(((input - cached) x in + cached x cached_price + output x out) / 1,000,000)`.
Reject negative counts and `cached > input`. Then write `format_usd(micro)` that prints dollars
with two decimals, rounding half up.

**Example:** `atlas-mini` (400000 / 100000 / 1600000), 2,000,000 input and 500,000 output
tokens -> 1,600,000 micro-USD -> `"1.60"`.

**Hints**
- Rounding half up for non-negative integers: `(n + d / 2) / d`.
- Keep every intermediate value an `std::int64_t`; no `double` anywhere.

**Solution**

```cpp
#include <cassert>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>

struct Prices {
    std::int64_t input;   // micro-USD per 1M uncached input tokens
    std::int64_t cached;  // micro-USD per 1M cached input tokens
    std::int64_t output;  // micro-USD per 1M output tokens
};

std::int64_t divide_round_half_up(std::int64_t n, std::int64_t d) { return (n + d / 2) / d; }

std::int64_t row_cost_micro(const Prices& p, std::int64_t input, std::int64_t cached,
                            std::int64_t output) {
    if (input < 0 || cached < 0 || output < 0 || cached > input) {
        throw std::invalid_argument("bad token counts");
    }
    const std::int64_t numerator =
        (input - cached) * p.input + cached * p.cached + output * p.output;
    return divide_round_half_up(numerator, 1'000'000);
}

std::string format_usd(std::int64_t micro) {
    const std::int64_t cents = divide_round_half_up(micro, 10'000);
    std::ostringstream out;
    out << cents / 100 << '.' << std::setw(2) << std::setfill('0') << cents % 100;
    return out.str();
}

int main() {
    const Prices mini{400'000, 100'000, 1'600'000};
    assert(row_cost_micro(mini, 2'000'000, 0, 500'000) == 1'600'000);
    assert(format_usd(1'600'000) == "1.60");

    const Prices large{5'000'000, 500'000, 15'000'000};
    // 600k uncached x 5 + 400k cached x 0.5 + 100k output x 15 = 3.0 + 0.2 + 1.5 USD
    assert(row_cost_micro(large, 1'000'000, 400'000, 100'000) == 4'700'000);

    const Prices lite{150'000, 40'000, 600'000};
    assert(row_cost_micro(lite, 10, 0, 0) == 2);  // 1.5 micro-USD rounds up
    assert(row_cost_micro(lite, 3, 0, 0) == 0);   // 0.45 rounds down

    assert(format_usd(1'234'567'890) == "1234.57");
    assert(format_usd(5'000) == "0.01");  // exactly half a cent rounds up
    assert(format_usd(4'999) == "0.00");

    bool threw = false;
    try {
        static_cast<void>(row_cost_micro(lite, 10, 11, 0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    assert(threw);
    return 0;
}
```

**Complexity:** O(1) time and memory.

**Common mistakes**
- Converting prices to `double` "just for the multiplication" - the error comes back in totals.
- Forgetting to subtract the cached tokens from the input before pricing them.
- Not stating an overflow bound: with 10^9 tokens and prices up to 10^9 the sum stays below
  3 x 10^18, which fits in `std::int64_t`.

### Exercise 2 - Median, MAD and a robust z-score with `std::nth_element`

**Problem:** Write `median(values)` with `std::nth_element` (handle even counts),
`mad(values)` (the median of absolute deviations from the median), and `is_anomaly(baseline, x)`:
flag when `0.6745 x (x - median) / MAD > 3.5`; if MAD is 0, flag when `x > 2 x median`.

**Example:** baseline 200, 210, 205, 190, 215, 208, 202 -> median 205, MAD 5. Spend 680 gives
z = 0.6745 x 475 / 5 = 64.08 -> anomaly; spend 212 gives z = 0.94 -> normal.

**Hints**
- `nth_element` reorders its input, so take the vector by value.
- For an even count, the other middle value is the maximum of the lower half.

**Solution**

```cpp
#include <algorithm>
#include <cassert>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <vector>

double median(std::vector<double> values) {
    if (values.empty()) {
        throw std::invalid_argument("empty");
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    if (values.size() % 2 == 1) {
        return *middle;
    }
    const double lower = *std::max_element(values.begin(), middle);
    return (lower + *middle) / 2.0;
}

double mad(const std::vector<double>& values) {
    const double center = median(values);
    std::vector<double> deviations;
    std::transform(values.begin(), values.end(), std::back_inserter(deviations),
                   [center](double v) { return std::abs(v - center); });
    return median(std::move(deviations));
}

bool is_anomaly(const std::vector<double>& baseline, double x, double threshold = 3.5) {
    const double m = median(baseline);
    const double spread = mad(baseline);
    if (spread == 0.0) {
        return x > 2.0 * m;  // flat baseline: z would divide by zero
    }
    return 0.6745 * (x - m) / spread > threshold;
}

int main() {
    assert(median({3, 1, 2}) == 2.0);
    assert(median({4, 1, 3, 2}) == 2.5);

    const std::vector<double> week{200, 210, 205, 190, 215, 208, 202};
    assert(median(week) == 205.0);
    assert(mad(week) == 5.0);
    assert(is_anomaly(week, 680));
    assert(!is_anomaly(week, 212));
    assert(!is_anomaly(week, 150));  // drops are not flagged: only z > threshold

    const std::vector<double> flat(7, 100.0);
    assert(mad(flat) == 0.0);
    assert(is_anomaly(flat, 250));
    assert(!is_anomaly(flat, 150));
    return 0;
}
```

**Complexity:** O(n) average time for each median (so O(n) for the score), O(n) extra memory
for the copies.

**Common mistakes**
- Sorting the whole vector (O(n log n)) when only the middle element is needed.
- Returning the upper middle value for an even count instead of the average of both.
- Dividing by a MAD of 0 and getting infinity or NaN.

### Exercise 3 - Month-end budget forecast and status

**Problem:** Given a budget and the daily spends so far (all in micro-USD), compute
month-to-date, the average of the last up to 7 days (rounded half up), the projected month end
(`mtd + average x remaining days`), the status (`over_budget` if mtd > budget, else
`projected_over` if projected > budget, else `warning` if projected >= 90% of budget, else `ok`)
and the days until the budget is used up (`0` if already over, empty if the average is 0).

**Example:** budget 100, ten days of spend 10, 31-day month -> mtd 100, average 10, projected
310, status `projected_over` (mtd is not greater than the budget), days until exhausted 0.

**Hints**
- Compare `projected x 10000 >= budget x 9000` to avoid fractions.
- Use ceiling division for the days left: a partly used day still counts.

**Solution**

```cpp
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <numeric>
#include <optional>
#include <string>
#include <vector>

struct Forecast {
    std::int64_t mtd = 0;
    std::int64_t average = 0;
    std::int64_t projected = 0;
    std::string status;
    std::optional<int> days_until_exhausted;
};

Forecast forecast(std::int64_t budget, const std::vector<std::int64_t>& daily, int days_in_month,
                  int warning_bp = 9'000) {
    Forecast f;
    const int elapsed = static_cast<int>(daily.size());
    f.mtd = std::accumulate(daily.begin(), daily.end(), std::int64_t{0});
    const int window = std::min(7, elapsed);
    if (window > 0) {
        const std::int64_t recent =
            std::accumulate(daily.end() - window, daily.end(), std::int64_t{0});
        f.average = (recent + window / 2) / window;
    }
    f.projected = f.mtd + f.average * (days_in_month - elapsed);
    if (f.mtd > budget) {
        f.status = "over_budget";
    } else if (f.projected > budget) {
        f.status = "projected_over";
    } else if (f.projected * 10'000 >= budget * warning_bp) {
        f.status = "warning";
    } else {
        f.status = "ok";
    }
    if (f.mtd >= budget) {
        f.days_until_exhausted = 0;
    } else if (f.average > 0) {
        f.days_until_exhausted = static_cast<int>((budget - f.mtd + f.average - 1) / f.average);
    }
    return f;
}

int main() {
    const Forecast a = forecast(100, std::vector<std::int64_t>(10, 10), 31);
    assert(a.mtd == 100 && a.average == 10 && a.projected == 310);
    assert(a.status == "projected_over" && a.days_until_exhausted == 0);

    const Forecast b = forecast(1'000, {100, 100}, 10);  // projected exactly 1000
    assert(b.projected == 1'000 && b.status == "warning");
    assert(b.days_until_exhausted == 8);

    assert(forecast(1'112, {100, 100}, 10).status == "ok");  // 1000 / 1112 < 90 %
    assert(forecast(1'000, {600, 600}, 10).status == "over_budget");

    const Forecast c = forecast(1'000, {0, 0, 0}, 30);
    assert(c.status == "ok" && !c.days_until_exhausted.has_value());

    assert(forecast(1'000, {1, 2}, 30).average == 2);  // 1.5 rounds half up
    return 0;
}
```

**Complexity:** O(d) time for d days, O(1) extra memory.

**Common mistakes**
- Checking `projected_over` before `over_budget`, so a team that already overspent is reported
  as merely "projected".
- Using `>` for the warning boundary when the rule says "at least 90%".
- Dividing by a zero average when a team had no spend.

### Exercise 4 - Cheapest model that meets a quality tier

**Problem:** Given models (id, prices, quality tier) and an app's token rows, return the id of
the cheapest model whose tier is at least the app's minimum tier, or nothing if no model
qualifies. Ties go to the smaller id. A model below the tier must never be chosen, however cheap.

**Example:** 1,000,000 input and 200,000 output tokens. `nova-lite` costs 0.27 USD, `atlas-mini`
0.72, `nova-pro` 5.40, `atlas-large` 8.00. Minimum tier 1 -> `nova-lite`; tier 2 ->
`atlas-mini`; tier 3 -> `nova-pro`.

**Hints**
- Filter by tier before comparing prices.
- Price the app's real token mix, not a single "price per token".

**Solution**

```cpp
#include <cassert>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct Model {
    std::string id;
    std::int64_t input, cached, output;  // micro-USD per 1M tokens
    int tier;
};

struct Tokens {
    std::int64_t input, cached, output;
};

std::int64_t cost(const Model& m, const std::vector<Tokens>& rows) {
    std::int64_t total = 0;
    for (const Tokens& t : rows) {
        const std::int64_t n = (t.input - t.cached) * m.input + t.cached * m.cached +
                               t.output * m.output;
        total += (n + 500'000) / 1'000'000;
    }
    return total;
}

std::optional<std::string> cheapest_eligible(const std::vector<Model>& models, int min_tier,
                                             const std::vector<Tokens>& rows) {
    const Model* best = nullptr;
    std::int64_t best_cost = 0;
    for (const Model& m : models) {
        if (m.tier < min_tier) {
            continue;
        }
        const std::int64_t c = cost(m, rows);
        if (best == nullptr || c < best_cost || (c == best_cost && m.id < best->id)) {
            best = &m;
            best_cost = c;
        }
    }
    if (best == nullptr) {
        return std::nullopt;
    }
    return best->id;
}

int main() {
    const std::vector<Model> models{
        {"atlas-large", 5'000'000, 500'000, 15'000'000, 3},
        {"nova-pro", 3'000'000, 300'000, 12'000'000, 3},
        {"atlas-mini", 400'000, 100'000, 1'600'000, 2},
        {"nova-lite", 150'000, 40'000, 600'000, 1},
    };
    const std::vector<Tokens> rows{{1'000'000, 0, 200'000}};
    assert(cost(models[3], rows) == 270'000);
    assert(cost(models[0], rows) == 8'000'000);

    assert(cheapest_eligible(models, 1, rows) == "nova-lite");
    assert(cheapest_eligible(models, 2, rows) == "atlas-mini");
    assert(cheapest_eligible(models, 3, rows) == "nova-pro");
    assert(!cheapest_eligible(models, 4, rows).has_value());

    const std::vector<Model> twins{{"b-model", 100, 10, 100, 1}, {"a-model", 100, 10, 100, 1}};
    assert(cheapest_eligible(twins, 1, rows) == "a-model");
    return 0;
}
```

**Complexity:** O(m x r) time for m models and r rows; O(1) extra memory.

**Common mistakes**
- Choosing the model with the lowest input price - output-heavy apps can rank models
  differently.
- Filtering by tier after picking the cheapest, which can return nothing or a model that is too
  weak.
- Leaving ties to iteration order, so results change when the list is reordered.

### Exercise 5 - Thread-safe token bucket with `std::mutex`

**Problem:** Implement a token bucket with a capacity, a refill rate in tokens per second and an
injected clock. `try_acquire()` refills lazily (tokens earned since the last call, capped at the
capacity) and takes one token if available. It must be safe to call from many threads. Show that
8 threads x 1,000 attempts with a frozen clock admit exactly the capacity.

**Example:** capacity 3, 2 tokens per second: three calls succeed, the fourth fails; after one
second two more succeed.

**Hints**
- Protect all mutable state with one `std::mutex` and `std::lock_guard`.
- Inject the clock as `std::function<steady_clock::time_point()>` so the test controls time.

**Solution**

```cpp
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

using Clock = std::function<std::chrono::steady_clock::time_point()>;

class TokenBucket {
public:
    TokenBucket(int capacity, double per_second, Clock clock)
        : capacity_(capacity), per_second_(per_second), clock_(std::move(clock)),
          tokens_(capacity), last_(clock_()) {}

    bool try_acquire() {
        const std::lock_guard<std::mutex> lock(mutex_);
        const auto now = clock_();
        if (now > last_) {
            const std::chrono::duration<double> elapsed = now - last_;
            tokens_ = std::min(static_cast<double>(capacity_),
                               tokens_ + elapsed.count() * per_second_);
            last_ = now;
        }
        if (tokens_ >= 1.0) {
            tokens_ -= 1.0;
            return true;
        }
        return false;
    }

private:
    const int capacity_;
    const double per_second_;
    const Clock clock_;
    std::mutex mutex_;
    double tokens_;
    std::chrono::steady_clock::time_point last_;
};

int main() {
    using namespace std::chrono;
    steady_clock::time_point now{};
    TokenBucket bucket(3, 2.0, [&now] { return now; });
    assert(bucket.try_acquire() && bucket.try_acquire() && bucket.try_acquire());
    assert(!bucket.try_acquire());
    now += seconds(1);
    assert(bucket.try_acquire() && bucket.try_acquire());
    assert(!bucket.try_acquire());
    now += hours(1);  // refill is capped at the capacity
    int burst = 0;
    while (bucket.try_acquire()) {
        ++burst;
    }
    assert(burst == 3);

    const steady_clock::time_point frozen{};
    TokenBucket shared(600, 10.0, [frozen] { return frozen; });
    std::atomic<int> admitted{0};
    {
        std::vector<std::jthread> workers;
        for (int w = 0; w < 8; ++w) {
            workers.emplace_back([&shared, &admitted] {
                for (int i = 0; i < 1'000; ++i) {
                    if (shared.try_acquire()) {
                        admitted.fetch_add(1);
                    }
                }
            });
        }
    }  // jthreads join here
    assert(admitted.load() == 600);
    return 0;
}
```

**Complexity:** O(1) per call; calls are serialised by the mutex. O(1) memory.

**Common mistakes**
- Reading and updating the token count without the lock - two threads can both take the last
  token.
- Refilling with a background thread that must be stopped and makes tests timing-dependent.
- Forgetting to cap the refill at the capacity, so a long idle period allows a huge burst.

## 6. Key facts to remember

| Fact | Value |
|---|---|
| Organization and dates | Acme Corp; as of 2026-12-14; usage 2026-12-01 to 2026-12-13 (13 days, 18 remaining of 31) |
| Data | 4 models, 6 teams, 11 apps, 143 usage rows (seed 42) |
| Model prices (USD per 1M: input / cached / output) | atlas-large 5.00 / 0.50 / 15.00 (tier 3); nova-pro 3.00 / 0.30 / 12.00 (3); atlas-mini 0.40 / 0.10 / 1.60 (2); nova-lite 0.15 / 0.04 / 0.60 (1) |
| Month-to-date spend | 15265.49 USD; nova-pro 65.2%, atlas-large 22.4%, atlas-mini 11.1%, nova-lite 1.3% |
| Budget status | TEAM-02 over_budget (3972.36 / 3500); TEAM-01 projected_over (9533.32 / 8000); TEAM-03 projected_over (13172.98 / 12000, 109.8%); TEAM-05 warning (93.2%); TEAM-06 ok (65.3%); TEAM-04 ok (46.2%) |
| Anomalies | Only TEAM-01: 2026-12-09 680.79 USD (z 37.9) and 2026-12-10 681.59 USD (z 50.4), APP-11 output tokens |
| Largest routing saving | APP-21 atlas-large -> nova-lite: 3296.21 USD so far, 7860.19 USD per month |
| Caching saving | APP-51 cached 9.4% -> 50%: 231.09 USD so far, 551.07 USD per month |
| Rate limit demo | TEAM-01 600 rpm; 2000 requests from 8 threads -> 600 admitted, 1400 throttled |
| Thresholds | robust z > 3.5 over 7 days; warning at 90%; increase limit 50%; cache target 50% |
| Tools | 7; only `request_budget_increase` needs approval |
| Tests | 148 locally (90 core + 58 domain), 150 in CI |
| Overflow bound | 10^9 tokens and 10^9 micro-USD per 1M -> at most 3 x 10^18 per row |

## 7. Glossary

| Term | Meaning |
|---|---|
| Token | A small piece of text that LLMs read and write; the unit of LLM pricing |
| Input / cached input / output tokens | Prompt tokens; prompt tokens served from the provider's cache at a discount; generated tokens |
| Tokenomics | Here: the economics of LLM token consumption inside an organization |
| FinOps for AI | Financial operations practice for AI spend: visibility, budgets, optimisation |
| Micro-USD | One millionth of a US dollar; the integer unit for all money in this project |
| Basis point (bp) | 0.01%; 10000 bp = 100% |
| MTD | Month to date |
| Trailing average | Mean daily spend over the last 7 days |
| Robust z-score | `0.6745 x (x - median) / MAD`; a z-score that one outlier cannot distort |
| MAD | Median absolute deviation: the median of distances from the median |
| Quality tier | 1 basic, 2 standard, 3 premium; an app's minimum tier is a hard constraint for routing |
| Model routing | Sending an app's requests to a different (cheaper) model |
| Prompt caching | Reusing an already-processed prompt prefix, billed at the cached input price |
| Token bucket | Rate limiter: a bucket of permits that refills at a fixed rate up to a capacity |
| rpm | Requests per minute |
| Lazy refill | Adding earned tokens when the bucket is used instead of on a timer |
| splitmix64 | A small, fast, portable 64-bit pseudo-random number generator |
| RAII | Resource Acquisition Is Initialisation: a destructor releases what the constructor acquired |
| UB | Undefined behaviour: code whose result the C++ standard does not define |
| ASan / UBSan | AddressSanitizer / UndefinedBehaviorSanitizer: compiler instrumentation that detects memory errors and UB at run time |
| Tool calling | An LLM feature where the model asks the program to run a named function with JSON arguments |
| Human in the loop | A person must approve before an action with side effects runs |
