// test_scenarios.cpp - the planted scenarios of docs/ARCHITECTURE.md section 5 hold in data/.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>

#include "fixtures.hpp"
#include "tokenomics/anomalies.hpp"
#include "tokenomics/savings.hpp"
#include "tokenomics/spend.hpp"

namespace {

using namespace tokenomics;
using namespace tokenomics::fixtures;

TEST(Scenarios, DataSetCoversTheFirstThirteenDaysOfDecember) {
    const Store& store = real_store();
    EXPECT_EQ(store.config.organization, "Acme Corp");
    EXPECT_EQ(store.days_elapsed(), 13);
    EXPECT_EQ(store.teams.size(), 6U);
    EXPECT_EQ(store.models.at("nova-lite").input_micro_per_1m, 150'000);
    EXPECT_EQ(store.config.budget_warning_bp, 9'000);
    EXPECT_EQ(store.config.max_increase_bp, 5'000);
}

TEST(Scenarios, BudgetStatusPerTeam) {
    const Store& store = real_store();
    EXPECT_EQ(forecast_team(store, "TEAM-01").status, BudgetStatus::projected_over);
    EXPECT_EQ(forecast_team(store, "TEAM-02").status, BudgetStatus::over_budget);
    EXPECT_EQ(forecast_team(store, "TEAM-04").status, BudgetStatus::ok);
    EXPECT_EQ(forecast_team(store, "TEAM-05").status, BudgetStatus::warning);
    EXPECT_EQ(forecast_team(store, "TEAM-06").status, BudgetStatus::ok);
    EXPECT_LT(forecast_team(store, "TEAM-04").projected_bp, 6'000);  // comfortably under
}

TEST(Scenarios, Team03GrowsSteadilyAndIsProjectedAboutTenPercentOver) {
    const Store& store = real_store();
    const BudgetForecast f = forecast_team(store, "TEAM-03");
    EXPECT_EQ(f.status, BudgetStatus::projected_over);
    EXPECT_GE(f.projected_bp, 10'500);
    EXPECT_LE(f.projected_bp, 11'500);
    // The demo's +1500 USD stays within the 50 % limit.
    EXPECT_LE(1'500 * 10'000, store.team("TEAM-03").monthly_budget_usd * 5'000);
    // Steady growth: the last weekday costs more than the first one.
    const auto daily = daily_spend(costed_usage(store), 13, "TEAM-03");
    EXPECT_GT(daily[10], daily[0]);  // Friday 12-11 vs Tuesday 12-01
}

TEST(Scenarios, OnlyTeam01HasAnomalies) {
    const auto all = detect_anomalies(real_store());
    ASSERT_EQ(all.size(), 2U);
    for (const Anomaly& anomaly : all) {
        EXPECT_EQ(anomaly.team_id, "TEAM-01");
    }
}

TEST(Scenarios, SalesCopilotHasTheLargestRoutingSaving) {
    const SavingsReport report = recommend_savings(real_store());
    ASSERT_FALSE(report.routing.empty());
    EXPECT_EQ(report.routing[0].app_id, "APP-21");
    EXPECT_EQ(report.routing[0].team_id, "TEAM-02");
    EXPECT_EQ(report.routing[0].current_model, "atlas-large");
    EXPECT_EQ(report.routing[0].suggested_model, "nova-lite");
}

TEST(Scenarios, LegalReviewKeepsItsPremiumModel) {
    const SavingsReport report = recommend_savings(real_store(), "TEAM-06");
    EXPECT_TRUE(report.routing.empty());
    EXPECT_EQ(report.already_cheapest, std::vector<std::string>{"APP-61"});
    EXPECT_TRUE(report.caching.empty());  // already caches more than the target
}

TEST(Scenarios, MarketingContentCachesTooLittle) {
    const SavingsReport report = recommend_savings(real_store(), "TEAM-05");
    ASSERT_EQ(report.caching.size(), 1U);
    EXPECT_EQ(report.caching[0].app_id, "APP-51");
    EXPECT_GE(report.caching[0].cached_share_bp, 800);
    EXPECT_LE(report.caching[0].cached_share_bp, 1'200);
    EXPECT_GT(report.caching[0].savings_micro, 0);
}

}  // namespace
