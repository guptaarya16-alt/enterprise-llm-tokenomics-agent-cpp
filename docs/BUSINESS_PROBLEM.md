# Business Problem - Enterprise LLM Tokenomics Agent (C++)

Author: Arya Gupta

> Note: synthetic-data portfolio project; it describes a general industry problem, not a specific
> company. "Acme Corp", its teams and the models `atlas-large`, `atlas-mini`, `nova-pro` and
> `nova-lite` are fictional.

## 1. The problem in one paragraph

Large language models (LLMs) are paid for by the **token** (a token is a small piece of text,
roughly three quarters of a word). Every request has input tokens (the prompt), sometimes cached
input tokens (a repeated prompt prefix that the provider bills at a discount) and output tokens
(the generated answer), and each model has its own price for each kind. When dozens of teams
build LLM features, the monthly bill grows quickly and unevenly. The central AI platform team,
often called FinOps for AI, has to answer the same questions again and again: which teams will
go over budget, why did spend jump yesterday, where could we save money without hurting quality,
will a team's rate limit survive a traffic burst, and should a team get more budget? Today the
answers come from spreadsheets and dashboards that are slow to build, easy to get slightly wrong
and hard to explain.

## 2. Who is affected

| Role | What they need | Pain today |
|---|---|---|
| AI platform / FinOps-for-AI lead | A monthly view of spend and risk across all teams | Builds the forecast by hand in a spreadsheet; numbers differ depending on who built them |
| Team engineering manager | To know early that the team will run out of budget, and why | Finds out at month end, when the provider bill arrives or a quota blocks the product |
| Application developer | To spot a bug that burns tokens (for example a retry loop) | Sees only a bigger bill; has to dig through logs to find which app and which token type |
| Finance partner | Budget requests that come with evidence and follow a clear limit | Receives ad-hoc requests in chat or email, with no shared forecast behind them |
| Platform engineer | Confidence that rate limits protect shared capacity | Has to reason about bursts and limits by hand |

## 3. How the work is done today

A typical monthly review looks like this:

1. Export usage from each provider console or gateway log into a spreadsheet.
2. Multiply token counts by each model's prices (input, cached input, output) to get cost.
3. Sum by team and compare with the team's monthly budget.
4. Guess the month-end spend, often with a straight line from the first day of the month.
5. Look at a chart to find days that "look high" and ask the team what happened.
6. Read model price lists to see whether a cheaper model would be good enough for an app.
7. Collect budget increase requests by email and forward them to finance.

Why this is slow, inconsistent or risky:

- **Slow.** The export, the price lookups and the charts are rebuilt every month.
- **Inaccurate money.** Spreadsheet floating point and inconsistent rounding make totals differ
  by a few cents between reports, which undermines trust in larger numbers too.
- **Misleading forecasts.** A straight line from the month start hides recent growth, and a single
  bad day can either be missed or blow up the forecast.
- **Quality risk.** "Switch to the cheaper model" is easy to say, but an app that needs a premium
  model (for example legal review) must not be moved to a basic one.
- **Weak controls.** Budget increases are approved informally, without a written forecast or a
  clear rule for when a larger committee must review them.

## 4. Why it matters

The impact is described qualitatively; this project does not measure it.

- **Money.** Token spend can be a large and fast-growing line in the IT budget. One bug that
  multiplies output tokens can cost hundreds of dollars a day until someone notices.
- **Predictability.** Finance needs to know before month end, not after, that a team will go over.
- **Quality.** Savings must respect the quality each product needs; otherwise the savings show up
  later as unhappy customers.
- **Governance.** Budget changes should be traceable: who asked, how much, why, and what the
  forecast said at the time.
- **Reliability.** A rate limit that is too small throttles a product during a burst; one that is
  too large lets a single team exhaust shared capacity.

## 5. What this project does

The agent answers plain-English questions over Acme Corp's synthetic data (4 models, 6 teams,
11 apps, 13 days of usage) using seven tools:

| Question | Tool | What the user gets |
|---|---|---|
| "Which teams will go over budget this month?" | `budget_status` | Month-to-date spend, forecast, status and the date the budget runs out, for every team |
| "Why did TEAM-01's spend spike?" | `detect_spend_anomalies` | The unusual days, how unusual (robust z-score), and the app and token type that drove them |
| "How can we save money?" | `recommend_savings` | Cheaper-model routing that respects quality tiers, and prompt caching estimates |
| "Show spend by model" | `spend_summary` | Spend and share by team, app or model |
| "Explain the pricing of atlas-mini" | `explain_model_pricing` | Prices, a worked example, which apps use the model |
| "Simulate a burst of 2000 requests for TEAM-01 with 8 workers" | `simulate_rate_limit` | How many requests the team's token bucket admits and throttles |
| "Increase the budget for TEAM-03 by 1500 USD." | `budget_status` then `request_budget_increase` | A request file with the forecast as evidence, written only after human approval |

What the agent found in the demo data (real output, see the README):

- TEAM-02 Sales Copilot is already over budget (3972.36 of 3500.00 USD), mainly because its
  email-drafter app (needs only tier 1) runs on the premium `atlas-large` model. Routing it to
  `nova-lite` would save about 3296.21 USD so far this month, about 7860.19 USD per month.
- TEAM-01 Customer Support had two anomalous days, 2026-12-09 and 2026-12-10 (z = 37.9 and 50.4),
  driven by output tokens in the support-chat app - the pattern of a retry loop.
- TEAM-03 Engineering Assistants grows steadily and is projected at 13172.98 USD against a budget
  of 12000 USD (109.8%), which motivates the budget increase request.
- TEAM-05 Marketing Content caches only 9.4% of its campaign-writer prompts; reaching 50% would
  save about 551.07 USD per month.
- TEAM-06 Legal Review needs tier 3 and already uses the cheapest tier-3 model, so the agent
  recommends no change - the quality constraint is respected.

## 6. A day in the life

Before: on 2026-12-14 the platform lead exports two weeks of usage, rebuilds the cost formulas,
draws a chart, notices TEAM-01 "looks high" on two days and sends a message to the team. A day
later the TEAM-03 manager emails asking for more budget; the lead forwards it to finance with a
screenshot.

After: the lead asks "Which teams will go over budget this month?" and gets the six teams sorted
by risk in a few seconds. "Why did TEAM-01's spend spike, and how can it save money?" names
APP-11 support-chat and its output tokens on 2026-12-09 and 2026-12-10, and lists the routing
saving for APP-12. The TEAM-03 manager asks "Increase the budget for TEAM-03 by 1500 USD."; the
agent shows the forecast, asks for approval, and only after "y" writes
`outbox/budget-request-TEAM-03.json` with the forecast attached for finance.

## 7. Why an AI agent (and not just a dashboard)

- **Questions vary.** Leads ask in their own words and combine topics ("why did it spike, and how
  can it save money?"). The agent maps each question to one or more tools.
- **The numbers stay exact.** The language model never does arithmetic. It chooses tools and
  explains results; every amount comes from deterministic, unit-tested C++ code using integer
  micro-dollars.
- **Actions are controlled.** The one tool that changes something (a budget request) requires
  human approval and re-checks the 50% limit when it runs, so neither a model nor a user can
  bypass the rule.
- **It works offline.** The default planner is rule based, so the demo runs without an API key;
  a real OpenAI-compatible model can be switched on with `--llm openai`.

## 8. How success would be measured

These are proposed measures for a real deployment; this project does not report them.

| Measure | Why it matters |
|---|---|
| Time to produce the monthly budget review | Shows the manual work that was removed |
| Forecast error at month end (forecast vs actual, per team) | Shows whether the forecast is trustworthy |
| Days between an anomaly and its detection | A retry-loop bug should be caught in a day, not at month end |
| Realised savings from accepted recommendations | Estimates are only useful if some become real savings |
| Share of budget requests with a forecast attached | Measures governance quality |
| Number of quality incidents after a routing change | Must stay at zero; checks that tiers are respected |

## 9. Scope, assumptions and limitations

- **Synthetic data.** All companies, teams, apps, models, prices and usage are invented. The
  usage file is generated with a fixed seed (42), so results are reproducible.
- **One month, daily granularity.** Usage is one row per app per day for 2026-12-01 to
  2026-12-13; the as-of date is 2026-12-14.
- **Simple forecast.** Month-to-date spend plus the 7-day average times the remaining days. It is
  easy to explain, but a spike inside the last 7 days inflates it (TEAM-01's forecast includes
  its two spike days).
- **Estimates, not guarantees.** Savings re-price month-to-date token usage on another model or
  with a higher cached share. They assume the same token counts and do not test answer quality.
- **Quality tiers are given.** Each app's minimum tier is an input; the agent does not judge
  whether a model is good enough for a task.
- **The budget request is a file.** It is written to an outbox folder; it does not change the
  budget or notify anyone.
- **Rate limits are simulated.** The burst simulation uses a frozen clock, so it shows the
  bucket's capacity, not real network timing.

## 10. Next steps for the business

1. Connect real usage exports from the LLM gateway or the providers' billing APIs.
2. Agree the budget rules with finance (warning ratio, the 50% committee limit, who can approve).
3. Validate quality tiers per app with each product owner before acting on routing advice.
4. Run the anomaly check daily and send alerts to the owning team.
5. Track the success measures above for a quarter and compare with the manual process.
