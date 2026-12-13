// dates.hpp - calendar dates without time zones or clocks.
//
// Why it exists: business rules compare dates ("filed more than 90 days after service"). Using
// std::chrono::year_month_day avoids hand-written calendar math, and parsing only "YYYY-MM-DD"
// keeps data files unambiguous.
// How it fits: domain code parses dates from CSV/JSON with parse_date() and compares them with
// days_between() against the fixed `as_of` date from the data config. The real clock is never
// read, so every run and every test is deterministic.
#pragma once

#include <chrono>
#include <string>
#include <string_view>

namespace agentcore {

/// A calendar date (year, month, day) from <chrono>.
using Date = std::chrono::year_month_day;

/// Parse an ISO date such as "2026-03-15".
/// @throws std::invalid_argument if the text is not exactly YYYY-MM-DD or names a day that does
///         not exist (for example 2026-02-30).
[[nodiscard]] Date parse_date(std::string_view iso);

/// Format a date as "YYYY-MM-DD".
[[nodiscard]] std::string to_string(Date date);

/// Number of days from `from` to `to`: positive if `to` is later, negative if earlier.
/// Both dates are converted to std::chrono::sys_days (days since 1970-01-01), so month lengths
/// and leap years are handled by the standard library.
[[nodiscard]] int days_between(Date from, Date to);

}  // namespace agentcore
