// test_dates.cpp - tests for date parsing, formatting and differences (dates.hpp).
#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

#include "agent/dates.hpp"

namespace {

using agentcore::days_between;
using agentcore::parse_date;
using namespace std::chrono_literals;

TEST(Dates, ParseValidDate) {
    const agentcore::Date date = parse_date("2026-03-15");
    EXPECT_EQ(date.year(), std::chrono::year{2026});
    EXPECT_EQ(date.month(), std::chrono::March);
    EXPECT_EQ(date.day(), 15d);
}

TEST(Dates, LeapDayExistsOnlyInLeapYears) {
    EXPECT_NO_THROW(static_cast<void>(parse_date("2028-02-29")));
    EXPECT_THROW(static_cast<void>(parse_date("2026-02-29")), std::invalid_argument);
}

TEST(Dates, InvalidDatesAreRejected) {
    for (const char* text : {"2026-02-30", "2026-13-01", "2026-00-10", "2026-04-31", "2026-4-1",
                             "26-04-01", "2026/04/01", "2026-04-01x", "abcd-ef-gh", "", "+026-04-01"}) {
        EXPECT_THROW(static_cast<void>(parse_date(text)), std::invalid_argument) << text;
    }
}

TEST(Dates, ErrorMessageQuotesTheInput) {
    try {
        static_cast<void>(parse_date("2026-02-30"));
        FAIL() << "expected std::invalid_argument";
    } catch (const std::invalid_argument& error) {
        EXPECT_EQ(std::string(error.what()),
                  "invalid date '2026-02-30': expected an existing date as YYYY-MM-DD");
    }
}

TEST(Dates, ToStringRoundTripsWithZeroPadding) {
    EXPECT_EQ(agentcore::to_string(parse_date("2026-01-05")), "2026-01-05");
    EXPECT_EQ(agentcore::to_string(parse_date("0999-12-31")), "0999-12-31");
}

TEST(Dates, DaysBetweenAcrossMonthsAndYears) {
    EXPECT_EQ(days_between(parse_date("2026-01-31"), parse_date("2026-02-01")), 1);
    EXPECT_EQ(days_between(parse_date("2026-02-01"), parse_date("2026-03-01")), 28);
    EXPECT_EQ(days_between(parse_date("2028-02-01"), parse_date("2028-03-01")), 29);
    EXPECT_EQ(days_between(parse_date("2025-12-31"), parse_date("2026-01-01")), 1);
    EXPECT_EQ(days_between(parse_date("2026-01-01"), parse_date("2027-01-01")), 365);
}

TEST(Dates, DaysBetweenIsNegativeWhenGoingBack) {
    EXPECT_EQ(days_between(parse_date("2026-03-10"), parse_date("2026-03-01")), -9);
    EXPECT_EQ(days_between(parse_date("2026-03-10"), parse_date("2026-03-10")), 0);
}

}  // namespace
