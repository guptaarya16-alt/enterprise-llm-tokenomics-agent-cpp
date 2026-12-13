// generator.hpp - the synthetic usage generator behind data/usage.csv.
//
// Why it exists: usage.csv has 156 rows of daily token counts. Writing them by hand would hide
// the planted scenarios in a wall of numbers; generating them from a few readable "app profiles"
// (base traffic, growth, weekend dip, cache share, one planted spike) documents how the data was
// made, and a test regenerates the file to prove the committed data matches the code.
// Portability: the std:: random distributions are NOT specified bit-for-bit, so the same seed
// can give different numbers with GCC, Clang and MSVC. This generator therefore uses its own
// splitmix64 generator and integer-only arithmetic: the output is identical everywhere.
// How it fits: tools/generate_usage.cpp is a thin command-line wrapper; tests call the
// functions directly.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "tokenomics/models.hpp"

namespace tokenomics {

/// The seed used for the committed data/usage.csv.
inline constexpr std::uint64_t kUsageSeed = 42;

/// splitmix64: a tiny, fast, well-tested 64-bit pseudo-random generator (one 64-bit state,
/// add a constant, then mix the bits). Fully specified, so it is portable across compilers.
class SplitMix64 {
public:
    explicit SplitMix64(std::uint64_t seed) : state_(seed) {}

    /// Next 64 random bits.
    [[nodiscard]] std::uint64_t next();

    /// Integer in [low, high] (inclusive). Uses modulo: the bias is at most
    /// (high - low + 1) / 2^64, far too small to matter for synthetic data.
    [[nodiscard]] int uniform_int(int low, int high);

private:
    std::uint64_t state_;
};

/// How one app's daily usage is generated. Percentages are basis points (10000 = 100 %).
struct AppProfile {
    std::string app_id;
    std::int64_t base_requests = 0;       ///< weekday requests on the first day
    std::int64_t input_per_request = 0;   ///< average input tokens per request
    std::int64_t output_per_request = 0;  ///< average output tokens per request
    int cached_bp = 0;                    ///< share of input tokens served from the cache
    int growth_bp_per_day = 0;            ///< linear traffic growth per day
    int weekend_bp = 10'000;              ///< traffic on Saturday and Sunday
    int noise_bp = 0;                     ///< +/- random variation of traffic
    int spike_first_day = -1;             ///< 0-based day of a planted output spike (-1: none)
    int spike_days = 0;
    int spike_output_multiplier = 1;
};

/// The app profiles of the Acme Corp scenario (one per row of apps.csv).
[[nodiscard]] std::vector<AppProfile> scenario_profiles();

/// Rows for `days` days starting at `first_day`, one row per profile and day, in date order.
/// Each row draws exactly four random numbers, whatever its profile says, so editing one
/// profile's numbers never changes the random numbers used by the other rows.
[[nodiscard]] std::vector<UsageRow> generate_usage(std::uint64_t seed, Date first_day, int days,
                                                   const std::vector<AppProfile>& profiles);

/// The committed data set: seed 42, 2026-12-01 .. 2026-12-13, scenario_profiles().
[[nodiscard]] std::vector<UsageRow> generate_scenario_usage(std::uint64_t seed = kUsageSeed);

/// Rows as CSV text with a header and "\n" line endings (the usage.csv format).
[[nodiscard]] std::string usage_csv(const std::vector<UsageRow>& rows);

}  // namespace tokenomics
