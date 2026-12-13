// test_money.cpp - exact price parsing, cost rounding, overflow guard and formatting.
#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

#include "tokenomics/money.hpp"

namespace {

using namespace tokenomics;

Model priced(std::int64_t in, std::int64_t cached, std::int64_t out) {
    Model model;
    model.model_id = "m";
    model.input_micro_per_1m = in;
    model.cached_input_micro_per_1m = cached;
    model.output_micro_per_1m = out;
    return model;
}

TEST(Money, ParsesPricesToMicroUsdExactly) {
    EXPECT_EQ(parse_price_micro("0.15", "t"), 150'000);
    EXPECT_EQ(parse_price_micro("5.00", "t"), 5'000'000);
    EXPECT_EQ(parse_price_micro("15", "t"), 15'000'000);
    EXPECT_EQ(parse_price_micro("0.000001", "t"), 1);
    EXPECT_EQ(parse_price_micro(" 0.04 ", "t"), 40'000);
    EXPECT_EQ(parse_price_micro("1000", "t"), kMaxPriceMicroPer1M);
}

TEST(Money, RejectsSignsJunkAndMoreThanSixDecimals) {
    for (const char* bad : {"-0.15", "+1", "", "abc", "1.", ".5", "1.2.3", "1,5", "0.1234567",
                            "1000.000001", "5000"}) {
        EXPECT_THROW(static_cast<void>(parse_price_micro(bad, "models.csv line 2")),
                     std::invalid_argument)
            << bad;
    }
    try {
        static_cast<void>(parse_price_micro("-0.15", "models.csv line 2, input_usd_per_1m"));
        FAIL() << "expected an exception";
    } catch (const std::invalid_argument& error) {
        EXPECT_NE(std::string(error.what()).find("models.csv line 2, input_usd_per_1m"),
                  std::string::npos);
    }
}

TEST(Money, RowCostUsesUncachedCachedAndOutputPrices) {
    // atlas-large-like prices: 5.00 / 0.50 / 15.00 USD per 1M tokens.
    const Model model = priced(5'000'000, 500'000, 15'000'000);
    // 600k uncached x 5 + 400k cached x 0.5 + 100k output x 15 = 3.00 + 0.20 + 1.50 USD.
    EXPECT_EQ(row_cost_micro(model, {1'000'000, 400'000, 100'000}), 4'700'000);
    EXPECT_EQ(row_cost_micro(model, {0, 0, 0}), 0);
}

TEST(Money, RowCostRoundsHalfUpToWholeMicroUsd) {
    const Model lite = priced(150'000, 40'000, 600'000);  // 0.15 USD per 1M input tokens
    EXPECT_EQ(row_cost_micro(lite, {10, 0, 0}), 2);  // 1.5 micro-USD -> 2
    EXPECT_EQ(row_cost_micro(lite, {3, 0, 0}), 0);   // 0.45 -> 0
    EXPECT_EQ(row_cost_micro(lite, {4, 0, 0}), 1);   // 0.6 -> 1
    static_assert(divide_round_half_up(5, 10) == 1);
    static_assert(divide_round_half_up(4, 10) == 0);
    static_assert(divide_round_half_up(15, 10) == 2);
}

TEST(Money, RowCostRejectsImpossibleCounts) {
    const Model model = priced(1, 1, 1);
    EXPECT_THROW(static_cast<void>(row_cost_micro(model, {-1, 0, 0})), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(row_cost_micro(model, {10, 11, 0})), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(row_cost_micro(model, {0, 0, -5})), std::invalid_argument);
}

TEST(Money, OverflowGuardAcceptsTheBoundAndRejectsBeyondIt) {
    // Largest legal row: each product is 10^18, the sum 2 x 10^18 < INT64_MAX (~9.22 x 10^18).
    const Model max = priced(kMaxPriceMicroPer1M, kMaxPriceMicroPer1M, kMaxPriceMicroPer1M);
    EXPECT_EQ(row_cost_micro(max, {kMaxTokensPerRow, 0, kMaxTokensPerRow}), 2'000'000'000'000);
    EXPECT_THROW(static_cast<void>(row_cost_micro(max, {kMaxTokensPerRow + 1, 0, 0})),
                 std::out_of_range);
    const Model too_expensive = priced(kMaxPriceMicroPer1M + 1, 0, 0);
    EXPECT_THROW(static_cast<void>(row_cost_micro(too_expensive, {1, 0, 0})), std::out_of_range);
}

TEST(Money, FormatsUsdWithTwoDecimalsRoundedHalfUp) {
    EXPECT_EQ(format_usd(1'234'567'890), "1234.57");
    EXPECT_EQ(format_usd(0), "0.00");
    EXPECT_EQ(format_usd(1'000'000), "1.00");
    EXPECT_EQ(format_usd(5'000), "0.01");  // exactly half a cent rounds up
    EXPECT_EQ(format_usd(4'999), "0.00");
    EXPECT_EQ(format_usd(-1'234'567'890), "-1234.57");
    EXPECT_EQ(format_usd(-4'000), "0.00");  // no "-0.00"
}

TEST(Money, SharesInBasisPointsRoundHalfUp) {
    EXPECT_EQ(share_bp(1, 3), 3'333);
    EXPECT_EQ(share_bp(2, 3), 6'667);
    EXPECT_EQ(share_bp(5, 5), 10'000);
    EXPECT_EQ(share_bp(5, 0), 0);
}

}  // namespace
