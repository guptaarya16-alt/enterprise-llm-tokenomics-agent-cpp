// test_rate_limiter.cpp - token bucket capacity, lazy refill with a manual clock, and no
// over-admission when many threads share one bucket.
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>
#include <vector>

#include "tokenomics/rate_limiter.hpp"

namespace {

using namespace tokenomics;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

TEST(TokenBucket, AdmitsUpToCapacityWhenTimeStandsStill) {
    const Clock::time_point frozen{};
    TokenBucket bucket(5, 1.0, [frozen] { return frozen; });
    for (int i = 0; i < 5; ++i) {
        EXPECT_TRUE(bucket.try_acquire()) << i;
    }
    EXPECT_FALSE(bucket.try_acquire());
    EXPECT_DOUBLE_EQ(bucket.available(), 0.0);
}

TEST(TokenBucket, RefillsLazilyFromTheInjectedClock) {
    Clock::time_point now{};
    TokenBucket bucket(10, 2.0, [&now] { return now; });  // 120 rpm
    for (int i = 0; i < 10; ++i) {
        ASSERT_TRUE(bucket.try_acquire());
    }
    now += 250ms;  // 0.5 tokens: not enough for a request
    EXPECT_FALSE(bucket.try_acquire());
    now += 250ms;  // 1 token
    EXPECT_TRUE(bucket.try_acquire());
    EXPECT_FALSE(bucket.try_acquire());
    now += 1s;  // 2 tokens
    EXPECT_DOUBLE_EQ(bucket.available(), 2.0);
    now += 100s;  // never more than the capacity
    EXPECT_DOUBLE_EQ(bucket.available(), 10.0);
}

TEST(TokenBucket, RejectsInvalidConfiguration) {
    const auto clock = [] { return Clock::time_point{}; };
    EXPECT_THROW(TokenBucket(0, 1.0, clock), std::invalid_argument);
    EXPECT_THROW(TokenBucket(1, -1.0, clock), std::invalid_argument);
    EXPECT_THROW(TokenBucket(1, 1.0, nullptr), std::invalid_argument);
}

TEST(TokenBucket, EightThreadsNeverOverAdmit) {
    const Clock::time_point frozen{};
    TokenBucket bucket(600, 10.0, [frozen] { return frozen; });
    std::atomic<int> admitted{0};
    {
        std::vector<std::jthread> workers;
        for (int w = 0; w < 8; ++w) {
            workers.emplace_back([&bucket, &admitted] {
                for (int i = 0; i < 1'000; ++i) {
                    if (bucket.try_acquire()) {
                        admitted.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            });
        }
    }  // jthreads join here
    EXPECT_EQ(admitted.load(), 600);  // min(capacity, 8 x 1000 attempts)
}

TEST(TokenBucket, SimulateBurstAdmitsExactlyMinOfCapacityAndRequests) {
    Team team;
    team.team_id = "TEAM-01";
    team.rate_limit_rpm = 600;
    const BurstResult big = simulate_burst(team, 8'000, 8);
    EXPECT_EQ(big.capacity, 600);
    EXPECT_DOUBLE_EQ(big.refill_per_second, 10.0);
    EXPECT_EQ(big.admitted, 600);
    EXPECT_EQ(big.throttled, 7'400);
    const BurstResult small = simulate_burst(team, 250, 16);
    EXPECT_EQ(small.admitted, 250);
    EXPECT_EQ(small.throttled, 0);
    const BurstResult odd = simulate_burst(team, 7, 3);  // 7 requests over 3 workers
    EXPECT_EQ(odd.admitted, 7);
    EXPECT_THROW(static_cast<void>(simulate_burst(team, 0, 1)), std::invalid_argument);
}

}  // namespace
