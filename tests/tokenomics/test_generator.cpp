// test_generator.cpp - the portable PRNG and the reproducible usage file.
#include <gtest/gtest.h>

#include <fstream>
#include <sstream>
#include <string>

#include "fixtures.hpp"
#include "tokenomics/generator.hpp"

namespace {

using namespace tokenomics;
using namespace tokenomics::fixtures;

TEST(Generator, SplitMix64MatchesTheReferenceSequence) {
    SplitMix64 random(0);
    EXPECT_EQ(random.next(), 0xE220A8397B1DCDAFULL);  // published first output for seed 0
    SplitMix64 a(42);
    SplitMix64 b(42);
    for (int i = 0; i < 100; ++i) {
        ASSERT_EQ(a.next(), b.next());
    }
}

TEST(Generator, UniformIntStaysInRange) {
    SplitMix64 random(7);
    bool saw_low = false;
    bool saw_high = false;
    for (int i = 0; i < 2'000; ++i) {
        const int value = random.uniform_int(-3, 3);
        ASSERT_GE(value, -3);
        ASSERT_LE(value, 3);
        saw_low = saw_low || value == -3;
        saw_high = saw_high || value == 3;
    }
    EXPECT_TRUE(saw_low);
    EXPECT_TRUE(saw_high);
}

TEST(Generator, SameSeedSameRowsDifferentSeedDifferentRows) {
    const std::string first = usage_csv(generate_scenario_usage());
    EXPECT_EQ(first, usage_csv(generate_scenario_usage(kUsageSeed)));
    EXPECT_NE(first, usage_csv(generate_scenario_usage(7)));
    EXPECT_EQ(generate_scenario_usage().size(), 13U * scenario_profiles().size());
}

TEST(Generator, CommittedUsageFileEqualsTheGeneratorOutput) {
    std::ifstream file(std::string(TEST_DATA_DIR) + "/usage.csv", std::ios::binary);
    ASSERT_TRUE(file.good());
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string committed = buffer.str();
    // A git checkout with autocrlf may add "\r"; the content must still match.
    std::erase(committed, '\r');
    EXPECT_EQ(committed, usage_csv(generate_scenario_usage()))
        << "data/usage.csv is stale: run generate-usage data/usage.csv";
}

TEST(Generator, PlantsTheRetryLoopSpikeInSupportChat) {
    const auto rows = generate_scenario_usage();
    auto output_on = [&rows](int d) {
        for (const UsageRow& row : rows) {
            if (row.app_id == "APP-11" && row.date == day(d)) {
                return row.tokens.output;
            }
        }
        return std::int64_t{0};
    };
    EXPECT_GT(output_on(9), 5 * output_on(8));
    EXPECT_GT(output_on(10), 5 * output_on(11));
    EXPECT_LT(output_on(11), 2 * output_on(8));
}

}  // namespace
