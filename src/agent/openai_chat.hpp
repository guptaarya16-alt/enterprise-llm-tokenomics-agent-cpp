// openai_chat.hpp - adapter for the OpenAI Chat Completions API with tool (function) calling.
//
// Why it exists: lets the same Agent run with a real model. The HTTP layer is an interface
// (HttpTransport), so tests use a fake transport (no network) and the real build plugs in
// CurlTransport (curl_transport.hpp, optional).
// How it fits: OpenAiChat implements Llm. It turns the conversation into a request body, POSTs
// it to {base_url}/chat/completions, retries rate limits and server errors, and converts the
// response into an LlmReply.
//
// Security: the API key comes from the OPENAI_API_KEY environment variable, never from code or
// command-line arguments, and it is never included in exception messages or logs.
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "agent/json.hpp"
#include "agent/llm.hpp"

namespace agentcore {

/// Result of one HTTP request.
struct HttpResponse {
    long status = 0;   ///< HTTP status code, e.g. 200
    std::string body;  ///< response body
};

/// Minimal HTTP client interface: just the one POST the adapter needs.
/// Polymorphic base class, owned through std::unique_ptr<HttpTransport>.
class HttpTransport {
public:
    virtual ~HttpTransport() = default;

    /// Send a POST request.
    /// @param url     Full URL.
    /// @param headers Header lines such as "Content-Type: application/json". May contain the
    ///                API key: implementations must never log or echo them.
    /// @param body    Request body.
    /// @param timeout Whole-request timeout.
    /// @returns the status code and body (also for non-2xx statuses).
    /// @throws std::runtime_error if no HTTP response was received (DNS, connect, timeout).
    virtual HttpResponse post(const std::string& url, const std::vector<std::string>& headers,
                              const std::string& body, std::chrono::milliseconds timeout) = 0;

protected:
    // Copy/move only through derived classes; prevents slicing.
    HttpTransport() = default;
    HttpTransport(const HttpTransport&) = default;
    HttpTransport(HttpTransport&&) = default;
    HttpTransport& operator=(const HttpTransport&) = default;
    HttpTransport& operator=(HttpTransport&&) = default;
};

/// Connection settings for OpenAiChat.
struct OpenAiConfig {
    std::string api_key;                             ///< secret; never printed
    std::string base_url = "https://api.openai.com/v1";
    std::string model = "gpt-4.1-mini";
    std::chrono::milliseconds timeout{30000};        ///< per request
    int max_retries = 2;                             ///< extra attempts for 429 and 5xx

    /// Read OPENAI_API_KEY (required), OPENAI_BASE_URL and OPENAI_MODEL (optional; empty values
    /// keep the defaults).
    /// @throws std::runtime_error if OPENAI_API_KEY is missing or empty. The message names the
    ///         variable but never contains any secret.
    [[nodiscard]] static OpenAiConfig from_env();
};

/// Sleeps the current thread; the default way OpenAiChat waits between retries.
void default_sleep(std::chrono::milliseconds duration);

/// Decode a tool call's JSON arguments without ever throwing.
///
/// Models occasionally produce malformed JSON. The raw text is then wrapped as
/// {"_invalid_json": raw}; tool schemas use additionalProperties: false, so the agent sends a
/// validation error back to the model, which can correct itself on the next turn.
/// An empty string means "no arguments" and gives {}. A valid JSON value that is not an object
/// (for example [1, 2]) is also wrapped.
[[nodiscard]] Json parse_tool_arguments(std::string_view raw);

/// Llm implementation backed by an OpenAI-compatible Chat Completions endpoint.
///
/// Ownership: owns its transport (std::unique_ptr). Move-only.
/// Thread-safety: not thread-safe (the transport may not be).
class OpenAiChat : public Llm {
public:
    /// @param transport HTTP client; must not be null.
    /// @param config    Settings; api_key must not be empty, max_retries must be >= 0.
    /// @param sleep     Called with the backoff delay before each retry. Tests inject a
    ///                  recorder so they never actually wait.
    /// @throws std::invalid_argument for a null transport, empty key or negative max_retries.
    OpenAiChat(std::unique_ptr<HttpTransport> transport, OpenAiConfig config,
               std::function<void(std::chrono::milliseconds)> sleep = default_sleep);

    /// POST the conversation and convert the response.
    ///
    /// Retries HTTP 429 and 5xx up to max_retries times with exponential backoff (500 ms,
    /// 1000 ms, ...). Any other non-200 status fails immediately.
    /// @throws std::runtime_error("LLM request failed with HTTP <status>") on failure, or if
    ///         the response body is not the expected JSON shape. Transport exceptions propagate.
    LlmReply complete(const Json& messages, const Json& tools) override;

    /// Build the request body {"model": .., "messages": .., "tools": ..}.
    /// "tools" is omitted when the array is empty, because the API rejects an empty list.
    [[nodiscard]] static Json build_request(const std::string& model, const Json& messages,
                                            const Json& tools);

    /// Convert a Chat Completions response body into an LlmReply (first choice only).
    /// @throws std::runtime_error if the body is not JSON or lacks choices[0].message.
    [[nodiscard]] static LlmReply parse_response(const std::string& body);

private:
    std::unique_ptr<HttpTransport> transport_;
    OpenAiConfig config_;
    std::function<void(std::chrono::milliseconds)> sleep_;
};

}  // namespace agentcore
