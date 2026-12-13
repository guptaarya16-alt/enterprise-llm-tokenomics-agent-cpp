// money.hpp - exact money maths in integer micro-USD.
//
// Why it exists: binary floating point cannot store most decimal prices exactly (0.15 is really
// 0.1499999...), and small errors add up over millions of tokens. All money in this project is an
// std::int64_t count of micro-USD (1 USD = 1,000,000), prices are parsed from text without ever
// becoming a double, and every division rounds half up in one documented place.
// How it fits: data.cpp parses prices with parse_price_micro(); spend, forecast and savings code
// price usage with row_cost_micro(); tools print amounts with format_usd().
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "tokenomics/models.hpp"

namespace tokenomics {

/// Micro-USD in one dollar.
inline constexpr std::int64_t kMicroPerUsd = 1'000'000;

/// Overflow guard. The cost numerator is tokens x price for three token types. With at most
/// 10^9 tokens of each type in one row and a price of at most 10^9 micro-USD per 1M tokens
/// (1,000 USD), each product is <= 10^18 and the sum is <= 3 x 10^18, safely below
/// INT64_MAX (about 9.22 x 10^18). row_cost_micro() rejects anything larger.
inline constexpr std::int64_t kMaxTokensPerRow = 1'000'000'000;
inline constexpr std::int64_t kMaxPriceMicroPer1M = 1'000'000'000;

/// Parse a price in USD per 1M tokens, such as "0.15", into micro-USD per 1M tokens (150000).
/// Accepts digits with an optional dot and 1-6 decimals; surrounding spaces are ignored.
/// @param context starts the error message, e.g. "models.csv line 3, input_usd_per_1m".
/// @throws std::invalid_argument for a sign, other characters, more than 6 decimals, or a price
///         above kMaxPriceMicroPer1M.
[[nodiscard]] std::int64_t parse_price_micro(std::string_view text, std::string_view context);

/// numerator / denominator rounded half up (0.5 -> 1). Requires numerator >= 0, denominator > 0.
[[nodiscard]] constexpr std::int64_t divide_round_half_up(std::int64_t numerator,
                                                          std::int64_t denominator) {
    return (numerator + denominator / 2) / denominator;
}

/// Cost of one usage row on `model`, in micro-USD:
///   round_half_up(((input - cached) x input_price + cached x cached_price
///                  + output x output_price) / 1,000,000)
/// @throws std::invalid_argument for negative counts or cached_input > input;
///         std::out_of_range when a count or price is above the overflow guard.
[[nodiscard]] std::int64_t row_cost_micro(const Model& model, const TokenCounts& tokens);

/// Format micro-USD as dollars with two decimals, rounding half away from zero:
/// 1234567891 -> "1234.57", -5000 -> "-0.01".
[[nodiscard]] std::string format_usd(std::int64_t micro);

/// part / whole in basis points (1 bp = 0.01 %), rounded half up; 0 when whole is 0.
/// Requires 0 <= part and whole >= 0 and part x 10000 within int64 range.
[[nodiscard]] std::int64_t share_bp(std::int64_t part, std::int64_t whole);

}  // namespace tokenomics
