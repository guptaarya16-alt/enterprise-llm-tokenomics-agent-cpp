// test_spend.cpp - aggregation, top consumers and the budget forecast arithmetic.
#include <gtest/gtest.h>

#include <numeric>
#include <vector>

#include "fixtures.hpp"
#include "tokenomics/money.hpp"
#include "tokenomics/spend.hpp"

namespace {

using namespace tokenomics;
using namespace tokenomics::fixtures;

constexpr std::int64_t usd(std::int64_t dollars) { return dollars * kMicroPerUsd; }

TEST(Spend, AggregatesByTeamAppAndModelWithShares) {
    const Store store = tiny_store();
    const auto teams = spend_by(store, GroupBy::team);
    ASSERT_EQ(teams.size(), 2U);
    EXPECT_EQ(teams[0].id, "TEAM-01");
    EXPECT_EQ(teams[0].spend_micro, usd(40));  // 4 days x 10 USD
    EXPECT_EQ(teams[1].spend_micro, usd(16));  // 4 days x 4 USD
    EXPECT_EQ(teams[0].share_bp, 7'143);       // 40 / 56 = 71.43 %
    EXPECT_EQ(teams[1].share_bp, 2'857);

    const auto models = spend_by(store, GroupBy::model);
    ASSERT_EQ(models.size(), 3U);  // every model is listed, even with zero spend
    EXPECT_EQ(models[2].id, "m-small");
    EXPECT_EQ(models[2].spend_micro, 0);
    EXPECT_EQ(spend_by(store, GroupBy::app)[1].name, "beta-search");
}

TEST(Spend, TopConsumersAreSortedDescendingWithStableTies) {
    const std::vector<SpendGroup> groups = {
        {"B", "", 5, 0}, {"A", "", 5, 0}, {"C", "", 9, 0}, {"D", "", 1, 0}};
    const auto top = top_consumers(groups, 3);
    ASSERT_EQ(top.size(), 3U);
    EXPECT_EQ(top[0].id, "C");
    EXPECT_EQ(top[1].id, "A");  // tie on spend: smaller id first
    EXPECT_EQ(top[2].id, "B");
    EXPECT_EQ(top_consumers(groups, 10).size(), 4U);
}

TEST(Spend, DailySpendPerTeamAndPerApp) {
    const Store store = tiny_store();
    const auto rows = costed_usage(store);
    EXPECT_EQ(daily_spend(rows, 4, "TEAM-02"), (std::vector<std::int64_t>(4, usd(4))));
    EXPECT_EQ(daily_spend(rows, 5, "", "APP-A"),
              (std::vector<std::int64_t>{usd(10), usd(10), usd(10), usd(10), 0}));
}

TEST(Forecast, ExactArithmeticOnATinyFixture) {
    // 8 days: 10, 20, ..., 80 USD. MTD 360; last 7 days 20..80 = 350, average 50 USD.
    std::vector<std::int64_t> daily;
    for (int d = 1; d <= 8; ++d) {
        daily.push_back(usd(10 * d));
    }
    const BudgetForecast f = forecast_budget(usd(1'000), daily, 31, 9'000);
    EXPECT_EQ(f.days_elapsed, 8);
    EXPECT_EQ(f.days_remaining, 23);
    EXPECT_EQ(f.mtd_micro, usd(360));
    EXPECT_EQ(f.trailing_avg_micro, usd(50));
    EXPECT_EQ(f.projected_micro, usd(360 + 50 * 23));  // 1510 USD
    EXPECT_EQ(f.projected_bp, 15'100);
    EXPECT_EQ(f.status, BudgetStatus::projected_over);
    ASSERT_TRUE(f.days_until_exhausted.has_value());
    EXPECT_EQ(*f.days_until_exhausted, 13);  // 640 USD left / 50 a day = 12.8 -> day 13
}

TEST(Forecast, TrailingAverageRoundsHalfUpAndUsesFewerDaysEarlyInTheMonth) {
    const BudgetForecast f = forecast_budget(usd(100), {1, 2}, 31, 9'000);
    EXPECT_EQ(f.trailing_avg_micro, 2);  // (1 + 2) / 2 = 1.5 micro-USD -> 2
    EXPECT_EQ(f.projected_micro, 3 + 2 * 29);
}

TEST(Forecast, ZeroAverageMeansNoExhaustionDate) {
    const BudgetForecast f = forecast_budget(usd(100), std::vector<std::int64_t>(10, 0), 31, 9'000);
    EXPECT_FALSE(f.days_until_exhausted.has_value());
    EXPECT_EQ(f.status, BudgetStatus::ok);
    const BudgetForecast spent = forecast_budget(usd(100), {usd(150)}, 31, 9'000);
    ASSERT_TRUE(spent.days_until_exhausted.has_value());
    EXPECT_EQ(*spent.days_until_exhausted, 0);
    EXPECT_THROW(static_cast<void>(forecast_budget(usd(1), std::vector<std::int64_t>(32, 0), 31,
                                                   9'000)),
                 std::invalid_argument);
}

TEST(Forecast, StatusPrecedenceAndBoundaries) {
    const std::int64_t budget = usd(100);
    // over_budget wins even though the forecast is also over.
    EXPECT_EQ(classify_budget(budget + 1, budget * 3, budget, 9'000), BudgetStatus::over_budget);
    // Spending exactly the budget is not "over"; a forecast equal to the budget is a warning.
    EXPECT_EQ(classify_budget(budget, budget, budget, 9'000), BudgetStatus::warning);
    EXPECT_EQ(classify_budget(usd(50), budget + 1, budget, 9'000), BudgetStatus::projected_over);
    EXPECT_EQ(classify_budget(usd(50), usd(90), budget, 9'000), BudgetStatus::warning);  // = 90 %
    EXPECT_EQ(classify_budget(usd(50), usd(90) - 1, budget, 9'000), BudgetStatus::ok);
}

TEST(Forecast, TeamForecastFromUsageRows) {
    const Store store = tiny_store();
    const BudgetForecast f = forecast_team(store, "TEAM-01");
    EXPECT_EQ(f.mtd_micro, usd(40));
    EXPECT_EQ(f.trailing_avg_micro, usd(10));
    EXPECT_EQ(f.projected_micro, usd(40 + 10 * 27));
    EXPECT_EQ(f.status, BudgetStatus::projected_over);
    EXPECT_EQ(*f.days_until_exhausted, 6);  // 60 USD left at 10 a day
}

}  // namespace
