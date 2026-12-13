// fixtures.hpp - small in-memory data sets and helpers shared by the domain tests.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "tokenomics/data.hpp"

namespace tokenomics::fixtures {

inline Date day(int d) {
    using namespace std::chrono;
    return year{2026} / December / d;
}

inline Model make_model(std::string id, int tier, std::int64_t in, std::int64_t cached,
                        std::int64_t out) {
    Model model;
    model.model_id = std::move(id);
    model.provider = "Test";
    model.quality_tier = tier;
    model.context_window = 100'000;
    model.input_micro_per_1m = in;
    model.cached_input_micro_per_1m = cached;
    model.output_micro_per_1m = out;
    return model;
}

/// Two teams, three models, two apps, four days of flat usage:
///  - APP-A (TEAM-01) runs m-big (10 USD per 1M input), needs only tier 1, cache-eligible:
///    1,000,000 uncached input tokens a day = exactly 10.00 USD a day.
///  - APP-B (TEAM-02) runs m-mid (4 USD per 1M input), needs tier 2: 4.00 USD a day.
inline Store tiny_store() {
    Store store;
    store.config.organization = "Test Org";
    store.config.as_of = day(5);
    store.config.month_start = day(1);
    store.config.days_in_month = 31;
    store.config.anomaly_window_days = 7;
    store.config.anomaly_robust_z = 3.5;
    store.config.budget_warning_bp = 9'000;
    store.config.max_increase_bp = 5'000;
    store.config.target_cache_bp = 5'000;
    for (Model model : {make_model("m-big", 3, 10'000'000, 1'000'000, 20'000'000),
                        make_model("m-mid", 2, 4'000'000, 400'000, 8'000'000),
                        make_model("m-small", 1, 1'000'000, 100'000, 2'000'000)}) {
        store.models.emplace(model.model_id, model);
    }
    store.teams.emplace("TEAM-01", Team{"TEAM-01", "Alpha", "CC-1", 100, 60});
    store.teams.emplace("TEAM-02", Team{"TEAM-02", "Beta", "CC-2", 50, 120});
    store.apps.emplace("APP-A", App{"APP-A", "TEAM-01", "alpha-chat", "m-big", 1, true});
    store.apps.emplace("APP-B", App{"APP-B", "TEAM-02", "beta-search", "m-mid", 2, false});
    for (int d = 1; d <= 4; ++d) {
        store.usage.push_back(UsageRow{day(d), "APP-A", 100, {1'000'000, 0, 0}});
        store.usage.push_back(UsageRow{day(d), "APP-B", 100, {1'000'000, 0, 0}});
    }
    return store;
}

/// The committed data set in data/.
inline const Store& real_store() {
    static const Store store = load_store(TEST_DATA_DIR);
    return store;
}

/// A fresh, empty folder under the system temp directory, removed by the destructor.
class TempDir {
public:
    explicit TempDir(const std::string& name)
        : path_(std::filesystem::temp_directory_path() / ("tokenomics_test_" + name)) {
        std::filesystem::remove_all(path_);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    [[nodiscard]] const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

}  // namespace tokenomics::fixtures
