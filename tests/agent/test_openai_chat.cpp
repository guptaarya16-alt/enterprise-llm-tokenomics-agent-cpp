// test_openai_chat.cpp - tests for the OpenAI adapter (openai_chat.hpp) with a fake HTTP
// transport: no network, no real key, and no real waiting between retries.
#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <deque>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "agent/json.hpp"
#include "agent/openai_chat.hpp"

namespace {

using agentcore::HttpResponse;
using agentcore::Json;
using agentcore::OpenAiChat;
using agentcore::OpenAiConfig;
using namespace std::chrono_literals;

const char* const kFakeKey = "sk-test-not-a-real-key";

/// One recorded POST.
struct Request {
    std::string url;
    std::vector<std::string> headers;
    std::string body;
    std::chrono::milliseconds timeout{};
};

/// Returns queued responses and records every request.
class FakeTransport : public agentcore::HttpTransport {
public:
    explicit FakeTransport(std::vector<HttpResponse> responses)
        : responses_(responses.begin(), responses.end()) {}

    HttpResponse post(const std::string& url, const std::vector<std::string>& headers,
                      const std::string& body, std::chrono::milliseconds timeout) override {
        requests.push_back(Request{url, headers, body, timeout});
        if (responses_.empty()) {
            throw std::logic_error("FakeTransport ran out of responses");
        }
        HttpResponse response = std::move(responses_.front());
        responses_.pop_front();
        return response;
    }

    std::vector<Request> requests;

private:
    std::deque<HttpResponse> responses_;
};

std::string text_response(const std::string& content) {
    Json message{{"role", "assistant"}, {"content", content}};
    return Json{{"choices", Json::array({Json{{"index", 0}, {"message", message}}})}}.dump();
}

std::string tool_call_response(const std::string& arguments) {
    const Json message = Json::parse(R"({"role": "assistant", "content": null, "tool_calls": [
        {"id": "c1", "type": "function", "function": {"name": "add", "arguments": ""}}]})");
    Json patched = message;
    patched["tool_calls"][0]["function"]["arguments"] = arguments;
    return Json{{"choices", Json::array({Json{{"message", patched}}})}}.dump();
}

OpenAiConfig test_config() {
    OpenAiConfig config;
    config.api_key = kFakeKey;
    config.base_url = "http://localhost:8080/v1/";
    config.model = "atlas-large";
    config.timeout = 1234ms;
    return config;
}

/// Test fixture: builds an OpenAiChat over a FakeTransport and records requested sleeps.
class OpenAiChatTest : public ::testing::Test {
protected:
    OpenAiChat make_chat(std::vector<HttpResponse> responses, OpenAiConfig config = test_config()) {
        auto transport = std::make_unique<FakeTransport>(std::move(responses));
        spy = transport.get();  // non-owning; valid while the OpenAiChat lives
        return OpenAiChat(std::move(transport), std::move(config),
                          [this](std::chrono::milliseconds delay) { sleeps.push_back(delay); });
    }

    FakeTransport* spy = nullptr;
    std::vector<std::chrono::milliseconds> sleeps;
};

TEST_F(OpenAiChatTest, SendsModelMessagesToolsUrlAndHeaders) {
    OpenAiChat chat = make_chat({{200, text_response("hi")}});
    const Json messages = Json::parse(R"([{"role": "user", "content": "hi"}])");
    const Json tools = Json::parse(R"([{"type": "function"}])");
    static_cast<void>(chat.complete(messages, tools));

    ASSERT_EQ(spy->requests.size(), 1U);
    const Request& request = spy->requests[0];
    EXPECT_EQ(request.url, "http://localhost:8080/v1/chat/completions");
    EXPECT_EQ(request.headers, (std::vector<std::string>{"Authorization: Bearer " +
                                                             std::string(kFakeKey),
                                                         "Content-Type: application/json"}));
    EXPECT_EQ(request.timeout, 1234ms);
    const Json body = Json::parse(request.body);
    EXPECT_EQ(body["model"], "atlas-large");
    EXPECT_EQ(body["messages"], messages);
    EXPECT_EQ(body["tools"], tools);
}

TEST_F(OpenAiChatTest, BuildRequestOmitsAnEmptyToolList) {
    const Json request = OpenAiChat::build_request("m", Json::array(), Json::array());
    EXPECT_FALSE(request.contains("tools"));
    EXPECT_EQ(request["model"], "m");
}

TEST_F(OpenAiChatTest, TextAnswerIsParsed) {
    OpenAiChat chat = make_chat({{200, text_response("Final answer")}});
    const auto reply = chat.complete(Json::array(), Json::array());
    EXPECT_EQ(reply.content.value_or(""), "Final answer");
    EXPECT_TRUE(reply.tool_calls.empty());
}

TEST_F(OpenAiChatTest, ToolCallsAreParsed) {
    OpenAiChat chat = make_chat({{200, tool_call_response(R"({"a": 1})")}});
    const auto reply = chat.complete(Json::array(), Json::array());
    EXPECT_FALSE(reply.content.has_value());
    ASSERT_EQ(reply.tool_calls.size(), 1U);
    EXPECT_EQ(reply.tool_calls[0].id, "c1");
    EXPECT_EQ(reply.tool_calls[0].name, "add");
    EXPECT_EQ(reply.tool_calls[0].arguments, (Json{{"a", 1}}));
}

TEST_F(OpenAiChatTest, MalformedArgumentsAreWrappedNotThrown) {
    const auto reply = OpenAiChat::parse_response(tool_call_response(R"({"a": 1)"));
    EXPECT_EQ(reply.tool_calls.at(0).arguments, (Json{{"_invalid_json", R"({"a": 1)"}}));
}

TEST(ParseToolArguments, CoversEdgeCases) {
    EXPECT_EQ(agentcore::parse_tool_arguments(R"({"a": 1})"), (Json{{"a", 1}}));
    EXPECT_EQ(agentcore::parse_tool_arguments("[1, 2]"), (Json{{"_invalid_json", "[1, 2]"}}));
    EXPECT_EQ(agentcore::parse_tool_arguments(""), Json::object());
}

TEST_F(OpenAiChatTest, ServerErrorIsRetriedThenSucceeds) {
    OpenAiChat chat = make_chat({{500, "oops"}, {200, text_response("recovered")}});
    EXPECT_EQ(chat.complete(Json::array(), Json::array()).content.value_or(""), "recovered");
    EXPECT_EQ(spy->requests.size(), 2U);
    EXPECT_EQ(sleeps, (std::vector<std::chrono::milliseconds>{500ms}));
}

TEST_F(OpenAiChatTest, BackoffDoublesAndGivesUpAfterMaxRetries) {
    OpenAiChat chat = make_chat({{429, ""}, {503, ""}, {502, ""}});
    try {
        static_cast<void>(chat.complete(Json::array(), Json::array()));
        FAIL() << "expected std::runtime_error";
    } catch (const std::runtime_error& error) {
        EXPECT_EQ(std::string(error.what()), "LLM request failed with HTTP 502");
    }
    EXPECT_EQ(spy->requests.size(), 3U);  // 1 attempt + max_retries (2)
    EXPECT_EQ(sleeps, (std::vector<std::chrono::milliseconds>{500ms, 1000ms}));
}

TEST_F(OpenAiChatTest, UnauthorizedIsNotRetriedAndHidesTheKey) {
    OpenAiChat chat = make_chat({{401, R"({"error": "bad key sk-test-not-a-real-key"})"}});
    try {
        static_cast<void>(chat.complete(Json::array(), Json::array()));
        FAIL() << "expected std::runtime_error";
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        EXPECT_EQ(message, "LLM request failed with HTTP 401");
        EXPECT_EQ(message.find(kFakeKey), std::string::npos);
        EXPECT_EQ(message.find("Authorization"), std::string::npos);
    }
    EXPECT_EQ(spy->requests.size(), 1U);
    EXPECT_TRUE(sleeps.empty());
}

TEST_F(OpenAiChatTest, ResponseWithoutChoicesIsAnError) {
    EXPECT_THROW(static_cast<void>(OpenAiChat::parse_response(R"({"id": "x"})")),
                 std::runtime_error);
    EXPECT_THROW(static_cast<void>(OpenAiChat::parse_response("not json")), std::runtime_error);
}

TEST_F(OpenAiChatTest, ConstructorRejectsBadConfiguration) {
    auto no_key = test_config();
    no_key.api_key.clear();
    EXPECT_THROW(static_cast<void>(make_chat({}, no_key)), std::invalid_argument);
    auto negative = test_config();
    negative.max_retries = -1;
    EXPECT_THROW(static_cast<void>(make_chat({}, negative)), std::invalid_argument);
    EXPECT_THROW(OpenAiChat(nullptr, test_config()), std::invalid_argument);
}

/// Sets (or, with std::nullopt, removes) an environment variable for the lifetime of the
/// object and restores the previous value afterwards (RAII), so tests do not leak changes.
class ScopedEnv {
public:
    ScopedEnv(std::string name, const std::optional<std::string>& value) : name_(std::move(name)) {
        if (const char* old = std::getenv(name_.c_str())) {
            old_ = std::string(old);
        }
        set(value);
    }
    ~ScopedEnv() { set(old_); }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    void set(const std::optional<std::string>& value) {
#ifdef _WIN32
        // On Windows, setting a variable to "" removes it.
        _putenv_s(name_.c_str(), value ? value->c_str() : "");
#else
        if (value) {
            setenv(name_.c_str(), value->c_str(), 1);
        } else {
            unsetenv(name_.c_str());
        }
#endif
    }

    std::string name_;
    std::optional<std::string> old_;
};

TEST(OpenAiConfigTest, FromEnvWithoutKeyThrowsWithoutSecrets) {
    const ScopedEnv key("OPENAI_API_KEY", std::nullopt);
    try {
        static_cast<void>(OpenAiConfig::from_env());
        FAIL() << "expected std::runtime_error";
    } catch (const std::runtime_error& error) {
        EXPECT_NE(std::string(error.what()).find("OPENAI_API_KEY is not set"), std::string::npos);
    }
}

TEST(OpenAiConfigTest, FromEnvReadsKeyBaseUrlAndModel) {
    const ScopedEnv key("OPENAI_API_KEY", std::string(kFakeKey));
    const ScopedEnv url("OPENAI_BASE_URL", std::string("http://127.0.0.1:9/v1"));
    const ScopedEnv model("OPENAI_MODEL", std::string("atlas-small"));
    const OpenAiConfig config = OpenAiConfig::from_env();
    EXPECT_EQ(config.api_key, kFakeKey);
    EXPECT_EQ(config.base_url, "http://127.0.0.1:9/v1");
    EXPECT_EQ(config.model, "atlas-small");
}

TEST(OpenAiConfigTest, FromEnvKeepsDefaultsForUnsetOptionalVariables) {
    const ScopedEnv key("OPENAI_API_KEY", std::string(kFakeKey));
    const ScopedEnv url("OPENAI_BASE_URL", std::nullopt);
    const ScopedEnv model("OPENAI_MODEL", std::nullopt);
    const OpenAiConfig config = OpenAiConfig::from_env();
    EXPECT_EQ(config.base_url, "https://api.openai.com/v1");
    EXPECT_EQ(config.model, "gpt-4.1-mini");
    EXPECT_EQ(config.max_retries, 2);
}

}  // namespace
