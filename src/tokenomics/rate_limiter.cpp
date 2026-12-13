// rate_limiter.cpp - token bucket and burst simulation (see rate_limiter.hpp).
#include "tokenomics/rate_limiter.hpp"

#include <algorithm>
#include <atomic>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace tokenomics {

TokenBucket::TokenBucket(int capacity, double refill_per_second, Clock clock)
    : capacity_(capacity),
      refill_per_second_(refill_per_second),
      clock_(std::move(clock)),
      tokens_(capacity) {
    if (capacity_ < 1 || refill_per_second_ < 0.0 || !clock_) {
        throw std::invalid_argument("token bucket needs capacity >= 1, rate >= 0 and a clock");
    }
    last_ = clock_();
}

void TokenBucket::refill_locked() {
    // Lazy refill: instead of a background timer adding tokens, each call adds what was earned
    // since the previous call. No extra thread, and the result does not depend on scheduling.
    const auto now = clock_();
    if (now > last_) {
        const std::chrono::duration<double> elapsed = now - last_;
        tokens_ = std::min(static_cast<double>(capacity_),
                           tokens_ + elapsed.count() * refill_per_second_);
        last_ = now;
    }
}

bool TokenBucket::try_acquire() {
    const std::lock_guard<std::mutex> lock(mutex_);  // unlocked automatically on return
    refill_locked();
    if (tokens_ >= 1.0) {
        tokens_ -= 1.0;
        return true;
    }
    return false;
}

double TokenBucket::available() {
    const std::lock_guard<std::mutex> lock(mutex_);
    refill_locked();
    return tokens_;
}

BurstResult simulate_burst(const Team& team, int requests, int workers) {
    if (requests < 1 || workers < 1) {
        throw std::invalid_argument("requests and workers must be at least 1");
    }
    const double rate = team.rate_limit_rpm / 60.0;
    const auto frozen = std::chrono::steady_clock::time_point{};  // fixed instant, never "now"
    TokenBucket bucket(team.rate_limit_rpm, rate, [frozen] { return frozen; });

    std::atomic<int> admitted{0};
    {
        std::vector<std::jthread> threads;
        threads.reserve(static_cast<std::size_t>(workers));
        for (int w = 0; w < workers; ++w) {
            // Split the requests as evenly as possible: the first (requests % workers) workers
            // send one extra.
            const int share = requests / workers + (w < requests % workers ? 1 : 0);
            threads.emplace_back([&bucket, &admitted, share] {
                for (int i = 0; i < share; ++i) {
                    if (bucket.try_acquire()) {
                        admitted.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            });
        }
    }  // std::jthread joins in its destructor: all workers are finished here

    BurstResult result;
    result.capacity = team.rate_limit_rpm;
    result.refill_per_second = rate;
    result.requests = requests;
    result.workers = workers;
    result.admitted = admitted.load();
    result.throttled = requests - result.admitted;
    return result;
}

}  // namespace tokenomics
