// test_end_to_end.cpp - planner rules and full agent runs (offline planner, real data).
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "agent/agent.hpp"
#include "agent/json.hpp"
#include "fixtures.hpp"
#include "tokenomics/app.hpp"
#include "tokenomics/planner.hpp"

namespace {

using agentcore::AgentResult;
using agentcore::Json;
using namespace tokenomics;
using namespace tokenomics::fixtures;

std::vector<std::string> planned(const std::string& question) {
    std::vector<std::string> names;
    for (const auto& request : plan_tools(question)) {
        names.push_back(request.name);
    }
    return names;
}

std::vector<std::string> tools_called(const AgentResult& result) {
    std::vector<std::string> names;
    for (const auto& step : result.steps) {
        names.push_back(step.tool + ":" + step.status);
    }
    return names;
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

AgentResult ask(const std::string& question, const std::filesystem::path& outbox,
                bool approve = false) {
    agentcore::Agent agent = make_agent(
        real_store(), make_offline_llm(), outbox,
        [approve](const std::string&, const Json&) { return approve; });
    return agent.run(question);
}

TEST(Planner, KeywordRulesPickTheTools) {
    EXPECT_EQ(planned("Which teams will go over budget this month?"),
              std::vector<std::string>{"budget_status"});
    EXPECT_EQ(planned("Why did TEAM-01's spend spike, and how can it save money?"),
              (std::vector<std::string>{"detect_spend_anomalies", "recommend_savings"}));
    EXPECT_EQ(planned("Show the cost breakdown by model"), std::vector<std::string>{"spend_summary"});
    EXPECT_EQ(planned("Explain the pricing of atlas-mini"),
              std::vector<std::string>{"explain_model_pricing"});
    EXPECT_EQ(planned("Can TEAM-01 handle a burst of 900 requests?"),
              std::vector<std::string>{"simulate_rate_limit"});
    EXPECT_EQ(plan_tools("Simulate a burst of 2,000 requests with 4 threads for team-02")[0]
                  .arguments,
              (Json{{"team_id", "TEAM-02"}, {"requests", 2000}, {"workers", 4}}));
    EXPECT_TRUE(planned("What is the weather like?").empty());
}

TEST(EndToEnd, WhichTeamsGoOverBudget) {
    const TempDir outbox("q1");
    const AgentResult result = ask(demo_questions()[0], outbox.path());
    EXPECT_EQ(tools_called(result), std::vector<std::string>{"budget_status:ok"});
    EXPECT_TRUE(has(result.answer, "Already over budget: TEAM-02 Sales Copilot."));
    EXPECT_TRUE(has(result.answer, "Projected to go over by month end: TEAM-01 Customer Support, "
                                   "TEAM-03 Engineering Assistants."));
    EXPECT_TRUE(has(result.answer, "Close to the budget: TEAM-05 Marketing Content."));
    EXPECT_TRUE(has(result.answer, "projection, not a certainty"));
}

TEST(EndToEnd, WhyDidTeam01SpikeAndHowCanItSave) {
    const TempDir outbox("q2");
    const AgentResult result = ask(demo_questions()[1], outbox.path());
    EXPECT_EQ(tools_called(result),
              (std::vector<std::string>{"detect_spend_anomalies:ok", "recommend_savings:ok"}));
    EXPECT_TRUE(has(result.answer, "TEAM-01 on 2026-12-09"));
    EXPECT_TRUE(has(result.answer, "TEAM-01 on 2026-12-10"));
    EXPECT_TRUE(has(result.answer, "APP-11 support-chat, output tokens"));
    EXPECT_TRUE(has(result.answer, "Route APP-12 ticket-summarizer from atlas-mini to nova-lite"));
    EXPECT_TRUE(has(result.answer, "not guaranteed"));
}

TEST(EndToEnd, BudgetIncreaseIsNotSubmittedWithoutApproval) {
    const TempDir outbox("rejected");
    const AgentResult result = ask(demo_questions()[2], outbox.path(), false);
    EXPECT_EQ(tools_called(result), (std::vector<std::string>{"budget_status:ok",
                                                              "request_budget_increase:rejected"}));
    EXPECT_TRUE(has(result.answer, "was NOT submitted: it needs human approval"));
    EXPECT_FALSE(std::filesystem::exists(outbox.path()));
}

TEST(EndToEnd, ApprovedBudgetIncreaseWritesTheRequestWithEvidence) {
    const TempDir outbox("approved");
    const AgentResult result = ask(demo_questions()[2], outbox.path(), true);
    EXPECT_EQ(tools_called(result),
              (std::vector<std::string>{"budget_status:ok", "request_budget_increase:ok"}));
    EXPECT_TRUE(has(result.answer, "TEAM-03 +1500 USD (12000 -> 13500 USD)"));
    std::ifstream in(outbox.path() / "budget-request-TEAM-03.json");
    ASSERT_TRUE(in.good());
    const Json saved = Json::parse(in);
    EXPECT_EQ(saved.at("requested_increase_usd"), 1500);
    EXPECT_EQ(saved.at("evidence").at("status"), "projected_over");
    EXPECT_TRUE(has(saved.at("justification").get<std::string>(), "109.8% of budget"));
}

TEST(EndToEnd, IncreaseAboveFiftyPercentIsRefusedEvenWhenApproved) {
    const TempDir outbox("too-much");
    const AgentResult result =
        ask("Increase the budget for TEAM-03 by 9000 USD.", outbox.path(), true);
    EXPECT_EQ(tools_called(result),
              (std::vector<std::string>{"budget_status:ok", "request_budget_increase:error"}));
    EXPECT_TRUE(has(result.answer, "needs a finance committee review"));
    EXPECT_FALSE(std::filesystem::exists(outbox.path() / "budget-request-TEAM-03.json"));
}

TEST(EndToEnd, AsksBackForMissingOrInvalidDetails) {
    const TempDir outbox("ask-back");
    EXPECT_TRUE(has(ask("Raise the budget for TEAM-03", outbox.path()).answer, "How much"));
    EXPECT_TRUE(has(ask("Increase the budget for TEAM-03 by 1500.50 USD", outbox.path()).answer,
                    "whole number"));
    EXPECT_TRUE(has(ask("Increase our budget by 100 USD", outbox.path()).answer, "name the team"));
    EXPECT_TRUE(has(ask("Simulate a burst", outbox.path()).answer, "please name the team"));
    EXPECT_EQ(ask("Tell me a joke", outbox.path()).answer, help_text());
    const AgentResult unknown = ask("Budget status of TEAM-42?", outbox.path());
    EXPECT_EQ(tools_called(unknown), std::vector<std::string>{"budget_status:error"});
    EXPECT_TRUE(has(unknown.answer, "Known teams"));
}

TEST(EndToEnd, DemoPrintsAllThreeQuestionsAndDeniesTheAction) {
    const TempDir outbox("demo");
    agentcore::Agent agent =
        make_agent(real_store(), make_offline_llm(), outbox.path(), agentcore::deny_all);
    std::ostringstream out;
    run_questions(agent, demo_questions(), out);
    const std::string text = out.str();
    EXPECT_EQ(text.rfind("\nQuestion: Which teams will go over budget this month?\n", 0), 0U);
    EXPECT_TRUE(has(text, "Question: Why did TEAM-01's spend spike, and how can it save money?"));
    EXPECT_TRUE(has(text, "  step 2: request_budget_increase("));
    EXPECT_TRUE(has(text, ") -> rejected"));
    EXPECT_FALSE(std::filesystem::exists(outbox.path()));
}

}  // namespace
