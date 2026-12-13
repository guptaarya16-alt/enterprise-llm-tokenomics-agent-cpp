// dates.cpp - parsing, formatting and differences of calendar dates (see dates.hpp).
#include "agent/dates.hpp"

#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>

namespace agentcore {
namespace {

[[noreturn]] void fail(std::string_view iso) {
    throw std::invalid_argument("invalid date '" + std::string(iso) +
                                "': expected an existing date as YYYY-MM-DD");
}

/// Parse exactly `digits.size()` ASCII digits; anything else is an error.
int parse_digits(std::string_view iso, std::string_view digits) {
    int value = 0;
    for (const char c : digits) {
        if (c < '0' || c > '9') {
            fail(iso);  // rejects signs and spaces too: only plain digits are accepted
        }
        value = value * 10 + (c - '0');
    }
    return value;
}

}  // namespace

Date parse_date(std::string_view iso) {
    if (iso.size() != 10 || iso[4] != '-' || iso[7] != '-') {
        fail(iso);
    }
    const int year = parse_digits(iso, iso.substr(0, 4));
    const int month = parse_digits(iso, iso.substr(5, 2));
    const int day = parse_digits(iso, iso.substr(8, 2));
    const Date date{std::chrono::year{year}, std::chrono::month{static_cast<unsigned>(month)},
                    std::chrono::day{static_cast<unsigned>(day)}};
    // ok() checks the whole date: month 1-12 and a day that exists in that month and year.
    if (!date.ok()) {
        fail(iso);
    }
    return date;
}

std::string to_string(Date date) {
    std::ostringstream out;
    out << std::setfill('0') << std::setw(4) << static_cast<int>(date.year()) << '-'
        << std::setw(2) << static_cast<unsigned>(date.month()) << '-' << std::setw(2)
        << static_cast<unsigned>(date.day());
    return out.str();
}

int days_between(Date from, Date to) {
    const auto difference = std::chrono::sys_days{to} - std::chrono::sys_days{from};
    return static_cast<int>(difference.count());
}

}  // namespace agentcore
