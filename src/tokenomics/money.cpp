// money.cpp - price parsing, row costs and dollar formatting (see money.hpp).
#include "tokenomics/money.hpp"

#include <cctype>
#include <iomanip>
#include <sstream>
#include <stdexcept>

#include "agent/csv.hpp"  // agentcore::trim

namespace tokenomics {
namespace {

[[noreturn]] void bad_price(std::string_view context, std::string_view text,
                            const std::string& problem) {
    throw std::invalid_argument(std::string(context) + ": '" + std::string(text) + "' " +
                                problem);
}

bool is_digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

void check_tokens(std::int64_t count, const char* what) {
    if (count < 0) {
        throw std::invalid_argument(std::string(what) + " tokens must not be negative");
    }
    if (count > kMaxTokensPerRow) {
        throw std::out_of_range(std::string(what) + " tokens exceed the overflow-safe bound");
    }
}

void check_price(std::int64_t price) {
    if (price < 0 || price > kMaxPriceMicroPer1M) {
        throw std::out_of_range("price is outside the overflow-safe bound");
    }
}

}  // namespace

std::int64_t parse_price_micro(std::string_view text, std::string_view context) {
    const std::string cleaned = agentcore::trim(text);
    if (cleaned.empty()) {
        bad_price(context, text, "is not a price");
    }
    // Read "<whole>[.<fraction>]" digit by digit. The value can never overflow before the range
    // check below because we stop as soon as it passes kMaxPriceMicroPer1M.
    std::int64_t micro = 0;
    std::size_t pos = 0;
    while (pos < cleaned.size() && is_digit(cleaned[pos])) {
        micro = micro * 10 + (cleaned[pos] - '0') * kMicroPerUsd;
        if (micro > kMaxPriceMicroPer1M) {
            bad_price(context, text, "is above the largest supported price (1000 USD per 1M)");
        }
        ++pos;
    }
    if (pos == 0) {
        bad_price(context, text, "must start with a digit (negative prices are not allowed)");
    }
    if (pos < cleaned.size()) {
        if (cleaned[pos] != '.' || pos + 1 == cleaned.size()) {
            bad_price(context, text, "is not a price");
        }
        ++pos;
        std::int64_t place = kMicroPerUsd / 10;  // value of the first decimal digit in micro-USD
        int decimals = 0;
        for (; pos < cleaned.size(); ++pos) {
            if (!is_digit(cleaned[pos])) {
                bad_price(context, text, "is not a price");
            }
            if (++decimals > 6) {
                bad_price(context, text, "has more than 6 decimals (finer than 1 micro-USD)");
            }
            micro += (cleaned[pos] - '0') * place;
            place /= 10;
        }
    }
    if (micro > kMaxPriceMicroPer1M) {
        bad_price(context, text, "is above the largest supported price (1000 USD per 1M)");
    }
    return micro;
}

std::int64_t row_cost_micro(const Model& model, const TokenCounts& tokens) {
    check_tokens(tokens.input, "input");
    check_tokens(tokens.cached_input, "cached input");
    check_tokens(tokens.output, "output");
    if (tokens.cached_input > tokens.input) {
        throw std::invalid_argument("cached input tokens must not exceed input tokens");
    }
    check_price(model.input_micro_per_1m);
    check_price(model.cached_input_micro_per_1m);
    check_price(model.output_micro_per_1m);
    // Each product is <= 10^18 and the sum <= 3 x 10^18 (see kMaxTokensPerRow in money.hpp).
    const std::int64_t numerator =
        (tokens.input - tokens.cached_input) * model.input_micro_per_1m +
        tokens.cached_input * model.cached_input_micro_per_1m +
        tokens.output * model.output_micro_per_1m;
    return divide_round_half_up(numerator, 1'000'000);  // prices are per 1M tokens
}

std::string format_usd(std::int64_t micro) {
    const bool negative = micro < 0;
    // Work with the magnitude so rounding is symmetric. (INT64_MIN has no positive twin, but
    // amounts that large cannot occur within the overflow guard.)
    const std::int64_t magnitude = negative ? -micro : micro;
    const std::int64_t cents = divide_round_half_up(magnitude, 10'000);
    std::ostringstream out;
    if (negative && cents != 0) {
        out << '-';
    }
    out << cents / 100 << '.' << std::setw(2) << std::setfill('0') << cents % 100;
    return out.str();
}

std::int64_t share_bp(std::int64_t part, std::int64_t whole) {
    if (whole <= 0) {
        return 0;
    }
    return divide_round_half_up(part * 10'000, whole);
}

}  // namespace tokenomics
