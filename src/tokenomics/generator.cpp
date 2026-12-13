// generator.cpp - splitmix64 and the scenario usage generator (see generator.hpp).
#include "tokenomics/generator.hpp"

#include <algorithm>
#include <chrono>
#include <sstream>

namespace tokenomics {
namespace {

/// a x b_bp / 10000 in integers (b in basis points).
std::int64_t apply_bp(std::int64_t a, std::int64_t b_bp) { return a * b_bp / 10'000; }

bool is_weekend(Date date) {
    const std::chrono::weekday day{std::chrono::sys_days(date)};
    return day == std::chrono::Saturday || day == std::chrono::Sunday;
}

}  // namespace

std::uint64_t SplitMix64::next() {
    // Reference algorithm (Steele, Lea and Flood, 2014). Unsigned overflow wraps modulo 2^64,
    // which is well defined in C++ and is exactly what the algorithm expects.
    state_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

int SplitMix64::uniform_int(int low, int high) {
    const auto span = static_cast<std::uint64_t>(static_cast<std::int64_t>(high) - low + 1);
    return static_cast<int>(low + static_cast<std::int64_t>(next() % span));
}

std::vector<AppProfile> scenario_profiles() {
    // app, requests, input/req, output/req, cached, growth/day, weekend, noise, spike...
    // The planted scenarios (docs/ARCHITECTURE.md section 5) live in these numbers:
    //  - APP-11 has a retry-loop bug: 6x output tokens on day index 8-9 (2026-12-09 and -10).
    //  - APP-21 is a tier-1 job running on the premium atlas-large model.
    //  - TEAM-03's apps add 2 % of their first-day traffic every day (steady growth).
    //  - APP-51 is cache-eligible but only ~10 % of its input is cached.
    return {
        {"APP-11", 20'000, 3'000, 400, 5'500, 0, 8'000, 300, 8, 2, 6},
        {"APP-12", 15'000, 2'500, 300, 0, 0, 8'000, 300, -1, 0, 1},
        {"APP-21", 12'000, 3'500, 700, 0, 0, 3'000, 300, -1, 0, 1},
        {"APP-22", 2'000, 6'000, 800, 0, 0, 3'000, 300, -1, 0, 1},
        {"APP-31", 16'000, 8'000, 1'000, 6'000, 200, 5'000, 300, -1, 0, 1},
        {"APP-32", 30'000, 5'000, 600, 5'200, 200, 5'000, 300, -1, 0, 1},
        {"APP-41", 20'000, 4'000, 800, 0, 0, 4'000, 300, -1, 0, 1},
        {"APP-42", 30'000, 2'000, 300, 0, 0, 4'000, 300, -1, 0, 1},
        {"APP-51", 5'000, 4'000, 600, 1'000, 0, 4'000, 300, -1, 0, 1},
        {"APP-52", 20'000, 800, 200, 0, 0, 4'000, 300, -1, 0, 1},
        {"APP-61", 1'500, 20'000, 1'500, 6'000, 0, 2'000, 300, -1, 0, 1},
    };
}

std::vector<UsageRow> generate_usage(std::uint64_t seed, Date first_day, int days,
                                     const std::vector<AppProfile>& profiles) {
    SplitMix64 random(seed);
    std::vector<UsageRow> rows;
    rows.reserve(profiles.size() * static_cast<std::size_t>(std::max(days, 0)));
    for (int day = 0; day < days; ++day) {
        const Date date = std::chrono::sys_days(first_day) + std::chrono::days(day);
        for (const AppProfile& p : profiles) {
            // Always draw four numbers per row (see generator.hpp).
            const int traffic_noise = random.uniform_int(-p.noise_bp, p.noise_bp);
            const int input_noise = random.uniform_int(-200, 200);
            const int cache_noise = random.uniform_int(-200, 200);
            const int output_noise = random.uniform_int(-200, 200);

            std::int64_t requests = apply_bp(p.base_requests, 10'000 + p.growth_bp_per_day * day);
            if (is_weekend(date)) {
                requests = apply_bp(requests, p.weekend_bp);
            }
            requests = apply_bp(requests, 10'000 + traffic_noise);

            UsageRow row;
            row.date = date;
            row.app_id = p.app_id;
            row.requests = requests;
            row.tokens.input = apply_bp(requests * p.input_per_request, 10'000 + input_noise);
            const int cached_bp = p.cached_bp == 0 ? 0 : std::clamp(p.cached_bp + cache_noise,
                                                                    0, 10'000);
            row.tokens.cached_input = apply_bp(row.tokens.input, cached_bp);
            row.tokens.output = apply_bp(requests * p.output_per_request, 10'000 + output_noise);
            if (day >= p.spike_first_day && day < p.spike_first_day + p.spike_days) {
                row.tokens.output *= p.spike_output_multiplier;
            }
            rows.push_back(std::move(row));
        }
    }
    return rows;
}

std::vector<UsageRow> generate_scenario_usage(std::uint64_t seed) {
    using namespace std::chrono;
    return generate_usage(seed, year{2026} / December / 1, 13, scenario_profiles());
}

std::string usage_csv(const std::vector<UsageRow>& rows) {
    std::ostringstream out;
    out << "date,app_id,requests,input_tokens,cached_input_tokens,output_tokens\n";
    for (const UsageRow& row : rows) {
        out << agentcore::to_string(row.date) << ',' << row.app_id << ',' << row.requests << ','
            << row.tokens.input << ',' << row.tokens.cached_input << ',' << row.tokens.output
            << '\n';
    }
    return out.str();
}

}  // namespace tokenomics
