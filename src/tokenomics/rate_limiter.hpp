// rate_limiter.hpp - a thread-safe token-bucket rate limiter and a burst simulation.
//
// Why it exists: every team has a requests-per-minute limit at the LLM gateway. A token bucket
// is the standard way to enforce it: the bucket holds up to `capacity` tokens, each request takes
// one, and tokens flow back at a steady rate. Short bursts up to the capacity pass; longer floods
// are throttled. "Will our rate limit hold under a burst?" is answered by simulating it.
// How it fits: the simulate_rate_limit tool calls simulate_burst(). The clock is injected, so
// tests (and the simulation) control time exactly instead of sleeping.
#pragma once

#include <chrono>
#include <functional>
#include <mutex>

#include "tokenomics/models.hpp"

namespace tokenomics {

/// Token bucket with lazy refill.
///
/// Thread-safety: try_acquire() and available() may be called from many threads at once; a
/// std::mutex protects the state and std::lock_guard releases it on every path (RAII).
/// Not copyable or movable (it owns a mutex).
class TokenBucket {
public:
    using Clock = std::function<std::chrono::steady_clock::time_point()>;

    /// @param capacity          maximum tokens (the largest burst that passes at once); >= 1
    /// @param refill_per_second tokens added per second; >= 0
    /// @param clock             returns "now"; called on every operation
    /// @throws std::invalid_argument for a bad capacity or rate or an empty clock.
    /// The bucket starts full.
    TokenBucket(int capacity, double refill_per_second, Clock clock);

    TokenBucket(const TokenBucket&) = delete;
    TokenBucket& operator=(const TokenBucket&) = delete;

    /// Take one token if available. @returns true if the request is admitted.
    [[nodiscard]] bool try_acquire();

    /// Tokens available now (after refilling).
    [[nodiscard]] double available();

private:
    /// Add the tokens earned since the last call. Caller must hold mutex_.
    void refill_locked();

    const int capacity_;
    const double refill_per_second_;
    const Clock clock_;
    std::mutex mutex_;
    double tokens_;                                    // guarded by mutex_
    std::chrono::steady_clock::time_point last_;       // guarded by mutex_
};

/// Outcome of simulate_burst().
struct BurstResult {
    int capacity = 0;
    double refill_per_second = 0;
    int requests = 0;
    int workers = 0;
    int admitted = 0;
    int throttled = 0;
};

/// Fire `requests` requests from `workers` threads (std::jthread) at one bucket sized for the
/// team (capacity = rate_limit_rpm, refill = rpm / 60 per second). The clock is frozen, so the
/// burst arrives "in the same instant" and admitted == min(capacity, requests) exactly - any
/// other result would mean the bucket over-admitted under contention.
/// @throws std::invalid_argument for requests < 1 or workers < 1.
[[nodiscard]] BurstResult simulate_burst(const Team& team, int requests, int workers);

}  // namespace tokenomics
