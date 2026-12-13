// openai_chat.cpp - request building, retry loop and response parsing for OpenAiChat.
//
// How it fits: see openai_chat.hpp. All network I/O goes through HttpTransport, so this file
// contains only pure logic that the tests cover with a fake transport.
#include "agent/openai_chat.hpp"

#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace agentcore {
namespace {

/// Value of an environment variable, or "" if it is not set.
std::string env_or_empty(const char* name) {
    const char* value = std::getenv(name);  // pointer into the process environment; copy it now
    return value != nullptr ? std::string(value) : std::string();
}

/// 429 (rate limited) and 5xx (server trouble) are usually temporary, so they are retried.
bool is_retryable(long status) {
    return status == 429 || (status >= 500 && status <= 599);
}

/// "https://host/v1/" + "/chat/completions" without a double slash.
std::string completions_url(std::string base_url) {
    while (!base_url.empty() && base_url.back() == '/') {
        base_url.pop_back();
    }
    return base_url + "/chat/completions";
}

ToolCall parse_tool_call(const Json& call) {
    const Json& function = call.at("function");
    const auto arguments = function.find("arguments");
    const std::string raw =
        (arguments != function.end() && arguments->is_string()) ? arguments->get<std::string>() : "";
    return ToolCall{call.at("id").get<std::string>(), function.at("name").get<std::string>(),
                    parse_tool_arguments(raw)};
}

}  // namespace

OpenAiConfig OpenAiConfig::from_env() {
    OpenAiConfig config;
    config.api_key = env_or_empty("OPENAI_API_KEY");
    if (config.api_key.empty()) {
        throw std::runtime_error(
            "OPENAI_API_KEY is not set. Use --llm offline or set the environment variable.");
    }
    if (std::string base_url = env_or_empty("OPENAI_BASE_URL"); !base_url.empty()) {
        config.base_url = std::move(base_url);
    }
    if (std::string model = env_or_empty("OPENAI_MODEL"); !model.empty()) {
        config.model = std::move(model);
    }
    return config;
}

void default_sleep(std::chrono::milliseconds duration) {
    std::this_thread::sleep_for(duration);
}

Json parse_tool_arguments(std::string_view raw) {
    if (raw.empty()) {
        return Json::object();
    }
    // The non-throwing overload: parse(text, callback = nullptr, allow_exceptions = false)
    // returns a "discarded" value instead of throwing on malformed input.
    Json value = Json::parse(raw, nullptr, false);
    if (value.is_discarded() || !value.is_object()) {
        Json wrapped = Json::object();
        wrapped["_invalid_json"] = std::string(raw);
        return wrapped;
    }
    return value;
}

OpenAiChat::OpenAiChat(std::unique_ptr<HttpTransport> transport, OpenAiConfig config,
                       std::function<void(std::chrono::milliseconds)> sleep)
    : transport_(std::move(transport)), config_(std::move(config)), sleep_(std::move(sleep)) {
    if (!transport_) {
        throw std::invalid_argument("OpenAiChat needs an HTTP transport (got a null pointer)");
    }
    if (config_.api_key.empty()) {
        throw std::invalid_argument("OpenAiChat needs an API key (OPENAI_API_KEY)");
    }
    if (config_.max_retries < 0) {
        throw std::invalid_argument("max_retries must not be negative");
    }
    if (!sleep_) {
        sleep_ = default_sleep;
    }
}

Json OpenAiChat::build_request(const std::string& model, const Json& messages, const Json& tools) {
    Json request = Json::object();
    request["model"] = model;
    request["messages"] = messages;
    if (tools.is_array() && !tools.empty()) {
        request["tools"] = tools;
    }
    return request;
}

LlmReply OpenAiChat::parse_response(const std::string& body) {
    const Json response = Json::parse(body, nullptr, false);
    if (response.is_discarded()) {
        throw std::runtime_error("LLM response is not valid JSON");
    }
    try {
        const Json& message = response.at("choices").at(std::size_t{0}).at("message");
        LlmReply reply;
        const auto content = message.find("content");
        if (content != message.end() && content->is_string()) {
            reply.content = content->get<std::string>();
        }
        const auto calls = message.find("tool_calls");
        if (calls != message.end() && calls->is_array()) {
            for (const Json& call : *calls) {
                reply.tool_calls.push_back(parse_tool_call(call));
            }
        }
        return reply;
    } catch (const Json::exception& error) {
        // nlohmann messages name the missing key or wrong type; they never contain headers.
        throw std::runtime_error(std::string("LLM response has an unexpected shape: ") +
                                 error.what());
    }
}

LlmReply OpenAiChat::complete(const Json& messages, const Json& tools) {
    const std::string url = completions_url(config_.base_url);
    // The headers hold the secret key: they are passed to the transport and nowhere else.
    const std::vector<std::string> headers = {"Authorization: Bearer " + config_.api_key,
                                              "Content-Type: application/json"};
    const std::string body = dump_compact(build_request(config_.model, messages, tools));

    std::chrono::milliseconds backoff{500};
    for (int attempt = 0;; ++attempt) {
        const HttpResponse response = transport_->post(url, headers, body, config_.timeout);
        if (response.status == 200) {
            return parse_response(response.body);
        }
        if (!is_retryable(response.status) || attempt >= config_.max_retries) {
            // Only the status code: the body could echo request details back.
            throw std::runtime_error("LLM request failed with HTTP " +
                                     std::to_string(response.status));
        }
        sleep_(backoff);
        backoff *= 2;  // exponential backoff: 500 ms, 1000 ms, 2000 ms, ...
    }
}

}  // namespace agentcore
