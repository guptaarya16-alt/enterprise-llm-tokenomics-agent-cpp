// test_rule_based_llm.cpp - tests for the offline planner base class and observations()
// (rule_based_llm.hpp), including a full round trip through the real Agent.
#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include "agent/agent.hpp"
#include "agent/json.hpp"
#include "agent/rule_based_llm.hpp"

namespace {

using agentcore::Json;
using agentcore::Observation;

/// Smallest possible offline planner: call "echo" once, then answer.
class EchoPlanner : public agentcore::RuleBasedLlm {
public:
    std::variant<agentcore::ToolRequest, std::string> next_step(
        const std::string& question, const std::vector<Observation>& history) const override {
        if (history.empty()) {
            return agentcore::ToolRequest{"echo", Json{{"text", question}}};
        }
        return "echo said " + history[0].output.get<std::string>();
    }
};

TEST(RuleBasedLlm, RoundTripThroughOpenAiMessages) {
    EchoPlanner planner;
    Json messages = Json::array({Json{{"role", "user"}, {"content", "hello"}}});

    const auto first = planner.complete(messages, Json::array());
    ASSERT_EQ(first.tool_calls.size(), 1U);
    EXPECT_FALSE(first.content.has_value());
    const auto& call = first.tool_calls[0];
    EXPECT_EQ(call.id, "call_1");
    EXPECT_EQ(call.name, "echo");
    EXPECT_EQ(call.arguments, (Json{{"text", "hello"}}));

    // Append the messages exactly as the Agent writes them.
    Json function{{"name", call.name}, {"arguments", call.arguments.dump()}};
    Json tool_call{{"id", call.id}, {"type", "function"}, {"function", function}};
    messages.push_back(
        Json{{"role", "assistant"}, {"content", nullptr}, {"tool_calls", Json::array({tool_call})}});
    const Json payload{{"status", "ok"}, {"output", "hello"}};
    messages.push_back(Json{{"role", "tool"}, {"tool_call_id", call.id}, {"content", payload.dump()}});

    const auto history = agentcore::observations(messages);
    ASSERT_EQ(history.size(), 1U);
    EXPECT_EQ(history[0].tool, "echo");
    EXPECT_EQ(history[0].arguments, (Json{{"text", "hello"}}));
    EXPECT_EQ(history[0].status, "ok");
    EXPECT_EQ(history[0].output, "hello");

    const auto second = planner.complete(messages, Json::array());
    EXPECT_TRUE(second.tool_calls.empty());
    EXPECT_EQ(second.content.value_or(""), "echo said hello");
}

TEST(RuleBasedLlm, QuestionIsTheFirstUserMessage) {
    EchoPlanner planner;
    const Json messages = Json::parse(R"([
        {"role": "system", "content": "be brief"},
        {"role": "user", "content": "first"},
        {"role": "user", "content": "second"}])");
    EXPECT_EQ(planner.complete(messages, Json::array()).tool_calls.at(0).arguments["text"], "first");
}

TEST(RuleBasedLlm, NoUserMessageIsAnError) {
    EchoPlanner planner;
    const Json messages = Json::parse(R"([{"role": "system", "content": "x"}])");
    EXPECT_THROW(static_cast<void>(planner.complete(messages, Json::array())),
                 std::invalid_argument);
}

TEST(Observations, IgnoresPlainMessagesAndKeepsOrder) {
    const Json messages = Json::parse(R"([
        {"role": "system", "content": "s"},
        {"role": "user", "content": "q"},
        {"role": "assistant", "content": null, "tool_calls": [
            {"id": "a", "type": "function", "function": {"name": "t1", "arguments": "{\"x\":1}"}},
            {"id": "b", "type": "function", "function": {"name": "t2", "arguments": "{}"}}]},
        {"role": "tool", "tool_call_id": "b", "content": "{\"status\":\"error\",\"output\":\"no\"}"},
        {"role": "tool", "tool_call_id": "a", "content": "{\"status\":\"ok\",\"output\":[1,2]}"},
        {"role": "assistant", "content": "thinking"}])");
    const auto history = agentcore::observations(messages);
    ASSERT_EQ(history.size(), 2U);
    EXPECT_EQ(history[0].tool, "t2");  // order of the tool RESULTS
    EXPECT_EQ(history[0].status, "error");
    EXPECT_EQ(history[1].tool, "t1");
    EXPECT_EQ(history[1].arguments, (Json{{"x", 1}}));
    EXPECT_EQ(history[1].output, Json::parse("[1,2]"));
}

TEST(Observations, UnknownToolCallIdIsAnError) {
    const Json messages = Json::parse(
        R"([{"role": "tool", "tool_call_id": "zz", "content": "{\"status\":\"ok\",\"output\":1}"}])");
    EXPECT_THROW(static_cast<void>(agentcore::observations(messages)), std::invalid_argument);
}

TEST(RuleBasedLlm, DrivesTheRealAgentEndToEnd) {
    agentcore::Tool echo{"echo", "Echo text.",
                         Json::parse(R"({"type": "object",
                             "properties": {"text": {"type": "string"}},
                             "required": ["text"], "additionalProperties": false})"),
                         [](const Json& args) { return args.at("text"); }};
    agentcore::Agent agent(std::make_unique<EchoPlanner>(), {echo}, "system");
    const auto result = agent.run("ping");
    EXPECT_EQ(result.answer, "echo said ping");
    ASSERT_EQ(result.steps.size(), 1U);
    EXPECT_EQ(result.steps[0].status, "ok");
}

}  // namespace
