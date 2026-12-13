// test_tools.cpp - tool list, schemas and handler outputs.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "agent/json.hpp"
#include "agent/json_schema.hpp"
#include "agent/tool.hpp"
#include "fixtures.hpp"
#include "tokenomics/tools.hpp"

namespace {

using agentcore::Json;
using agentcore::Tool;
using agentcore::ToolError;
using namespace tokenomics;
using namespace tokenomics::fixtures;

/// A copy of the named tool (a copy, so no reference can outlive the vector).
Tool find_tool(const std::vector<Tool>& tools, const std::string& name) {
    const auto found = std::find_if(tools.begin(), tools.end(),
                                    [&name](const Tool& tool) { return tool.name == name; });
    if (found == tools.end()) {
        throw std::runtime_error("no tool " + name);
    }
    return *found;
}

TEST(Tools, SevenToolsAndOnlyTheBudgetRequestNeedsApproval) {
    const auto tools = build_tools(real_store(), "unused-outbox");
    std::vector<std::string> names;
    for (const Tool& tool : tools) {
        names.push_back(tool.name);
        EXPECT_EQ(tool.requires_approval, tool.name == "request_budget_increase") << tool.name;
        EXPECT_FALSE(tool.description.empty());
        EXPECT_EQ(tool.parameters.at("type"), "object");
        EXPECT_EQ(tool.parameters.at("additionalProperties"), false) << tool.name;
    }
    EXPECT_EQ(names, (std::vector<std::string>{"spend_summary", "budget_status",
                                               "detect_spend_anomalies", "recommend_savings",
                                               "explain_model_pricing", "simulate_rate_limit",
                                               "request_budget_increase"}));
}

TEST(Tools, SchemasRejectBadArguments) {
    const auto tools = build_tools(real_store(), "unused-outbox");
    const auto errors = [&tools](const std::string& name, const Json& args) {
        return agentcore::validate(find_tool(tools, name).parameters, args);
    };
    EXPECT_TRUE(errors("spend_summary", Json::object()).empty());
    EXPECT_FALSE(errors("spend_summary", {{"group_by", "region"}}).empty());
    EXPECT_FALSE(errors("spend_summary", {{"top", 21}}).empty());
    EXPECT_FALSE(errors("budget_status", {{"team_id", "team-1"}}).empty());
    EXPECT_FALSE(errors("budget_status", {{"team", "TEAM-01"}}).empty());  // unknown property
    EXPECT_FALSE(errors("simulate_rate_limit", {{"team_id", "TEAM-01"}, {"requests", 10}}).empty());
    EXPECT_FALSE(
        errors("simulate_rate_limit", {{"team_id", "TEAM-01"}, {"requests", 100'001}, {"workers", 2}})
            .empty());
    EXPECT_FALSE(
        errors("simulate_rate_limit", {{"team_id", "TEAM-01"}, {"requests", 10}, {"workers", 17}})
            .empty());
    const Json good = {{"team_id", "TEAM-03"}, {"amount_usd", 1500}, {"justification", "Growth."}};
    EXPECT_FALSE(errors("request_budget_increase", good).empty());  // justification < 10 chars
    Json fixed = good;
    fixed["justification"] = "Steady growth of the code-review bot.";
    EXPECT_TRUE(errors("request_budget_increase", fixed).empty());
    fixed["amount_usd"] = 0;
    EXPECT_FALSE(errors("request_budget_increase", fixed).empty());
    fixed["amount_usd"] = 15.5;
    EXPECT_FALSE(errors("request_budget_increase", fixed).empty());
}

TEST(Tools, SpendSummaryTotalsAndTopN) {
    const Store store = tiny_store();
    const auto tools = build_tools(store, "unused-outbox");
    const Json out = find_tool(tools, "spend_summary").handler({{"group_by", "team"}, {"top", 1}});
    EXPECT_EQ(out.at("total_usd"), "56.00");
    ASSERT_EQ(out.at("top").size(), 1U);
    EXPECT_EQ(out.at("top")[0].at("id"), "TEAM-01");
    EXPECT_EQ(out.at("top")[0].at("spend_usd"), "40.00");
    EXPECT_DOUBLE_EQ(out.at("top")[0].at("share_pct").get<double>(), 71.43);
    EXPECT_EQ(out.at("others_usd"), "16.00");
    EXPECT_EQ(out.at("period_to"), "2026-12-04");
}

TEST(Tools, ExplainModelPricingKeepsExactPrices) {
    const auto tools = build_tools(real_store(), "unused-outbox");
    const Tool tool = find_tool(tools, "explain_model_pricing");
    const Json out = tool.handler({{"model_id", "nova-lite"}});
    EXPECT_EQ(out.at("input_usd_per_1m"), "0.15");
    EXPECT_EQ(out.at("cached_input_usd_per_1m"), "0.04");
    EXPECT_EQ(out.at("output_usd_per_1m"), "0.60");
    EXPECT_EQ(out.at("quality_tier"), 1);
    // 2M input x 0.15 + 0.5M output x 0.60 = 0.30 + 0.30 USD.
    EXPECT_EQ(out.at("example_cost_usd"), "0.60");
    try {
        static_cast<void>(tool.handler({{"model_id", "gpt-unknown"}}));
        FAIL() << "expected ToolError";
    } catch (const ToolError& error) {
        EXPECT_NE(std::string(error.what()).find("atlas-mini"), std::string::npos);  // known ids
    }
}

TEST(Tools, BudgetStatusRejectsUnknownTeamsAndSortsBySeverity) {
    const auto tools = build_tools(real_store(), "unused-outbox");
    const Tool tool = find_tool(tools, "budget_status");
    EXPECT_THROW(static_cast<void>(tool.handler({{"team_id", "TEAM-99"}})), ToolError);
    const Json out = tool.handler(Json::object());
    ASSERT_EQ(out.at("teams").size(), 6U);
    EXPECT_EQ(out.at("teams")[0].at("status"), "over_budget");
    EXPECT_EQ(out.at("teams")[5].at("status"), "ok");
    EXPECT_EQ(out.at("days_elapsed"), 13);
    EXPECT_EQ(out.at("days_remaining"), 18);
}

TEST(Tools, BudgetIncreaseEnforcesTheFiftyPercentLimitAtExecution) {
    const TempDir outbox("limit");
    const auto tools = build_tools(real_store(), outbox.path());
    const Tool tool = find_tool(tools, "request_budget_increase");
    const std::string why = "Steady growth of the code-review bot.";
    // TEAM-03's budget is 12000 USD, so 6000 is exactly 50 % (allowed) and 6001 is not.
    try {
        static_cast<void>(
            tool.handler({{"team_id", "TEAM-03"}, {"amount_usd", 6'001}, {"justification", why}}));
        FAIL() << "expected ToolError";
    } catch (const ToolError& error) {
        EXPECT_NE(std::string(error.what()).find("finance committee review"), std::string::npos);
    }
    EXPECT_FALSE(std::filesystem::exists(outbox.path() / "budget-request-TEAM-03.json"));
    EXPECT_THROW(static_cast<void>(tool.handler(
                     {{"team_id", "TEAM-77"}, {"amount_usd", 10}, {"justification", why}})),
                 ToolError);

    const Json out =
        tool.handler({{"team_id", "TEAM-03"}, {"amount_usd", 6'000}, {"justification", why}});
    EXPECT_EQ(out.at("new_budget_usd"), 18'000);
    const auto file = outbox.path() / "budget-request-TEAM-03.json";
    ASSERT_TRUE(std::filesystem::exists(file));
    std::ifstream in(file);
    const Json saved = Json::parse(in);
    EXPECT_EQ(saved.at("requested_increase_usd"), 6'000);
    EXPECT_EQ(saved.at("evidence").at("status"), "projected_over");
    EXPECT_EQ(saved.at("justification"), why);
}

TEST(Tools, SimulateRateLimitReportsAdmittedAndThrottled) {
    const auto tools = build_tools(real_store(), "unused-outbox");
    const Json out = find_tool(tools, "simulate_rate_limit")
                         .handler({{"team_id", "TEAM-06"}, {"requests", 500}, {"workers", 8}});
    EXPECT_EQ(out.at("bucket_capacity"), 60);
    EXPECT_EQ(out.at("admitted"), 60);
    EXPECT_EQ(out.at("throttled"), 440);
    EXPECT_EQ(out.at("seconds_to_refill_throttled"), 440);  // 1 token per second
}

}  // namespace
