// curl_transport.hpp - HttpTransport implemented with libcurl (optional).
//
// Why it exists: OpenAiChat needs a real HTTPS client to talk to a model. libcurl is mature,
// available on every platform and handles TLS, proxies and timeouts.
// How it fits: only compiled when CMake is configured with -DAGENT_WITH_CURL=ON (which defines
// AGENT_WITH_CURL=1). Executables wrap their use in #if AGENT_WITH_CURL, so the default
// offline build has no network code at all.
#pragma once

#include <chrono>
#include <string>
#include <vector>

#include "agent/openai_chat.hpp"

namespace agentcore {

/// HttpTransport backed by libcurl's "easy" interface.
///
/// Each post() creates and cleans up its own curl handle (RAII), so the object holds no
/// resources and is cheap to create. curl_global_init runs once per process, on first use.
/// Thread-safety: post() may be called from several threads (each call has its own handle).
class CurlTransport : public HttpTransport {
public:
    /// Initializes libcurl globally on first construction.
    /// @throws std::runtime_error if curl_global_init fails.
    CurlTransport();

    /// Send a POST request (see HttpTransport::post). `timeout` limits the whole request; the
    /// connect phase is limited to min(timeout, 10 s).
    /// @throws std::runtime_error with curl_easy_strerror() text if no response was received.
    HttpResponse post(const std::string& url, const std::vector<std::string>& headers,
                      const std::string& body, std::chrono::milliseconds timeout) override;
};

}  // namespace agentcore
