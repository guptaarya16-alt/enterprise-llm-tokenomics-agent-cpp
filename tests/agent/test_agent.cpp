// test_agent.cpp - tests for the agent loop (agent.hpp) and Tool::schema() (tool.hpp), using a
// scripted fake LLM: no network, fully deterministic.
#include <gtest/gtest.h>

#include <deque>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "agent/agent.hpp"
#include "agent/json.hpp"
#include "agent/llm.hpp"
#include "agent/tool.hpp"

namespace {

using agentcore::Agent;
using agentcore::Json;
using agentcore::LlmReply;
using agentcore::Tool;
using agentcore::ToolCall;

static_assert(!std::is_copy_constructible_v<Agent>, "Agent owns its LLM, so it must not copy");
static_assert(std::is_move_constructible_v<Agent>, "Agent should be movable");

/// Plays back pre-written replies and records every conversation it was shown.
class ScriptedLlm : public agentcore::Llm {
public:
    explicit ScriptedLlm(std::vector<LlmReply> replies) : replies_(replies.begin(), replies.end()) {}

    LlmReply complete(const Json& messages, const Json& tools) override {
        conversations.push_back(messages);
        tools_seen = tools;
        if (replies_.empty()) {
            throw std::logic_error("ScriptedLlm ran out of replies");
        }
        LlmReply reply = std::move(replies_.front());
        replies_.pop_front();
        return reply;
    }

    std::vector<Json> conversations;  // one entry per complete() call
    Json tools_seen;

private:
    std::deque<LlmReply> replies_;
};

LlmReply call(const std::string& name, Json arguments = Json::object()) {
    LlmReply reply;
    reply.tool_calls.push_back(ToolCall{"id-" + name, name, std::move(arguments)});
    return reply;
}

LlmReply answer(const std::string& text) {
    LlmReply reply;
    reply.content = text;
    return reply;
}

/// Test fixture: four tools covering ok, side effect, expected error and unexpected error.
class AgentTest : public ::testing::Test {
protected:
    std::vector<Tool> tools() {
        const Json two_ints = Json::parse(R"({"type": "object",
            "properties": {"a": {"type": "integer"}, "b": {"type": "integer"}},
            "required": ["a", "b"], "additionalProperties": false})");
        const Json text = Json::parse(R"({"type": "object",
            "properties": {"text": {"type": "string", "minLength": 1}},
            "required": ["text"], "additionalProperties": false})");

        Tool add{"add", "Add two integers.", two_ints, [](const Json& args) {
                     return Json{{"sum", args["a"].get<int>() + args["b"].get<int>()}};
                 }};
        // The handler captures `this` (the fixture), which outlives every Agent in a test.
        Tool save{"save", "Save text (a side effect).", text,
                  [this](const Json& args) {
                      saved.push_back(args["text"].get<std::string>());
                      return Json("saved");
                  },
                  true};
        Tool lookup{"lookup", "Find a record.", text, [](const Json& args) -> Json {
                        throw agentcore::ToolError("No record named " +
                                                   args["text"].get<std::string>());
                    }};
        Tool crash{"crash", "Has a bug.", text,
                   [](const Json&) -> Json { throw std::logic_error("bug in handler"); }};
        return {add, save, lookup, crash};
    }

    /// Build an agent over a ScriptedLlm and keep a non-owning pointer to the LLM, so the test
    /// can inspect what it saw. The pointer stays valid while `agent` (the owner) is alive.
    Agent make_agent(std::vector<LlmReply> replies,
                     agentcore::Approver approver = agentcore::deny_all, int max_steps = 8) {
        auto llm = std::make_unique<ScriptedLlm>(std::move(replies));
        spy = llm.get();
        return Agent(std::move(llm), tools(), "system", std::move(approver), max_steps);
    }

    std::vector<std::string> saved;
    ScriptedLlm* spy = nullptr;
};

TEST_F(AgentTest, ToolResultIsFedBackAndFinalAnswerReturned) {
    Agent agent = make_agent({call("add", {{"a", 2}, {"b", 3}}), answer("The sum is 5.")});
    const auto result = agent.run("What is 2 + 3?");

    EXPECT_EQ(result.answer, "The sum is 5.");
    EXPECT_EQ(result.stop_reason, "answered");
    ASSERT_EQ(result.steps.size(), 1U);
    EXPECT_EQ(result.steps[0].tool, "add");
    EXPECT_EQ(result.steps[0].status, "ok");
    EXPECT_EQ(result.steps[0].output, (Json{{"sum", 5}}));

    const Json& conversation = spy->conversations.back();
    ASSERT_EQ(conversation.size(), 4U);  // system, user, assistant, tool
    EXPECT_EQ(conversation[0], (Json{{"role", "system"}, {"content", "system"}}));
    EXPECT_EQ(conversation[1], (Json{{"role", "user"}, {"content", "What is 2 + 3?"}}));

    const Json& assistant = conversation[2];
    EXPECT_EQ(assistant["role"], "assistant");
    EXPECT_TRUE(assistant["content"].is_null());
    const Json& tool_call = assistant["tool_calls"][0];
    EXPECT_EQ(tool_call["id"], "id-add");
    EXPECT_EQ(tool_call["type"], "function");
    EXPECT_EQ(tool_call["function"]["name"], "add");
    EXPECT_EQ(tool_call["function"]["arguments"], R"({"a":2,"b":3})");  // a JSON string

    const Json& tool_message = conversation[3];
    EXPECT_EQ(tool_message["role"], "tool");
    EXPECT_EQ(tool_message["tool_call_id"], "id-add");
    EXPECT_EQ(Json::parse(tool_message["content"].get<std::string>()),
              Json::parse(R"({"status": "ok", "output": {"sum": 5}})"));
}

TEST_F(AgentTest, ToolSchemasAreSentToTheModel) {
    Agent agent = make_agent({answer("hi")});
    static_cast<void>(agent.run("q"));
    ASSERT_EQ(spy->tools_seen.size(), 4U);
    EXPECT_EQ(spy->tools_seen[0], tools()[0].schema());
    EXPECT_EQ(spy->tools_seen[3]["function"]["name"], "crash");  // input order is kept
}

TEST_F(AgentTest, UnknownToolIsReportedToTheModel) {
    Agent agent = make_agent({call("delete_everything"), answer("ok")});
    const auto step = agent.run("q").steps.at(0);
    EXPECT_EQ(step.status, "error");
    EXPECT_EQ(step.output, "Unknown tool. Available: add, crash, lookup, save");
}

TEST_F(AgentTest, InvalidArgumentsAreRejectedBeforeTheToolRuns) {
    Agent agent = make_agent({call("add", {{"a", "two"}, {"b", 3}, {"extra", 1}}), answer("ok")});
    const auto step = agent.run("q").steps.at(0);
    EXPECT_EQ(step.status, "error");
    EXPECT_EQ(step.output,
              "Invalid arguments: a: expected integer, got string; extra: is not an allowed "
              "property");
}

TEST_F(AgentTest, SideEffectToolIsBlockedWithoutApproval) {
    Agent agent = make_agent({call("save", {{"text", "hello"}}), answer("done")});
    const auto step = agent.run("q").steps.at(0);
    EXPECT_EQ(step.status, "rejected");
    EXPECT_EQ(step.output, "Not executed: a human reviewer did not approve this action.");
    EXPECT_TRUE(saved.empty());
}

TEST_F(AgentTest, SideEffectToolRunsAfterApproval) {
    std::vector<std::pair<std::string, Json>> requests;
    auto approver = [&requests](const std::string& tool, const Json& args) {
        requests.emplace_back(tool, args);
        return true;
    };
    Agent agent = make_agent({call("save", {{"text", "hello"}}), answer("done")}, approver);
    const auto step = agent.run("q").steps.at(0);
    EXPECT_EQ(step.status, "ok");
    EXPECT_EQ(step.output, "saved");
    EXPECT_EQ(saved, (std::vector<std::string>{"hello"}));
    ASSERT_EQ(requests.size(), 1U);
    EXPECT_EQ(requests[0].first, "save");
    EXPECT_EQ(requests[0].second, (Json{{"text", "hello"}}));
}

TEST_F(AgentTest, ApproverIsNotAskedForInvalidArguments) {
    int asked = 0;
    auto approver = [&asked](const std::string&, const Json&) {
        ++asked;
        return true;
    };
    Agent agent = make_agent({call("save", {{"text", ""}}), answer("done")}, approver);
    EXPECT_EQ(agent.run("q").steps.at(0).status, "error");
    EXPECT_EQ(asked, 0);
}

TEST_F(AgentTest, ToolErrorIsReturnedToTheModel) {
    Agent agent = make_agent({call("lookup", {{"text", "x"}}), answer("not found")});
    const auto result = agent.run("q");
    EXPECT_EQ(result.steps.at(0).status, "error");
    EXPECT_EQ(result.steps.at(0).output, "No record named x");
    EXPECT_EQ(result.answer, "not found");
}

TEST_F(AgentTest, OtherExceptionsPropagate) {
    Agent agent = make_agent({call("crash", {{"text", "x"}}), answer("unreachable")});
    EXPECT_THROW(static_cast<void>(agent.run("q")), std::logic_error);
}

TEST_F(AgentTest, StepLimitStopsALoopingModel) {
    const LlmReply again = call("add", {{"a", 1}, {"b", 1}});
    Agent agent = make_agent({again, again, again}, agentcore::deny_all, 3);
    const auto result = agent.run("q");
    EXPECT_EQ(result.stop_reason, "max_steps");
    EXPECT_EQ(result.steps.size(), 3U);
    EXPECT_EQ(result.answer, "Stopped after 3 model turns without a final answer.");
}

TEST_F(AgentTest, SeveralToolCallsInOneTurnAreAllExecuted) {
    LlmReply both = call("add", {{"a", 1}, {"b", 2}});
    both.tool_calls.push_back(ToolCall{"id-2", "lookup", Json{{"text", "y"}}});
    Agent agent = make_agent({both, answer("done")});
    const auto result = agent.run("q");
    ASSERT_EQ(result.steps.size(), 2U);
    EXPECT_EQ(result.steps[1].status, "error");
    const Json& conversation = spy->conversations.back();
    ASSERT_EQ(conversation.size(), 5U);  // system, user, assistant, tool, tool
    EXPECT_EQ(conversation[4]["tool_call_id"], "id-2");
}

TEST_F(AgentTest, AnswerIsTrimmedAndMissingContentIsEmpty) {
    Agent trimmed = make_agent({answer("  spaced out \n")});
    EXPECT_EQ(trimmed.run("q").answer, "spaced out");
    Agent empty = make_agent({LlmReply{}});
    EXPECT_EQ(empty.run("q").answer, "");
}

TEST_F(AgentTest, EachRunStartsAFreshConversation) {
    Agent agent = make_agent({answer("one"), answer("two")});
    static_cast<void>(agent.run("first"));
    EXPECT_EQ(agent.run("second").answer, "two");
    EXPECT_EQ(spy->conversations[1].size(), 2U);  // only system + user, no leftovers
}

TEST_F(AgentTest, StepLoggerSeesTurnToolAndStatus) {
    Agent agent = make_agent({call("add", {{"a", 1}, {"b", 1}}), call("lookup", {{"text", "z"}}),
                              answer("done")});
    std::vector<std::string> lines;
    agent.set_step_logger([&lines](int turn, const agentcore::Step& step) {
        lines.push_back(std::to_string(turn) + " " + step.tool + " " + step.status);
    });
    static_cast<void>(agent.run("q"));
    EXPECT_EQ(lines, (std::vector<std::string>{"1 add ok", "2 lookup error"}));
}

TEST_F(AgentTest, ConstructorRejectsConfigurationBugs) {
    auto llm = [] { return std::make_unique<ScriptedLlm>(std::vector<LlmReply>{}); };
    auto with_duplicate = tools();
    with_duplicate.push_back(with_duplicate[0]);
    EXPECT_THROW(Agent(llm(), with_duplicate, "s"), std::invalid_argument);
    EXPECT_THROW(Agent(llm(), tools(), "s", agentcore::deny_all, 0), std::invalid_argument);
    EXPECT_THROW(Agent(nullptr, tools(), "s"), std::invalid_argument);
    EXPECT_THROW(Agent(llm(), tools(), "s", agentcore::Approver{}), std::invalid_argument);
    auto without_handler = tools();
    without_handler[0].handler = nullptr;
    EXPECT_THROW(Agent(llm(), without_handler, "s"), std::invalid_argument);
}

TEST_F(AgentTest, DuplicateNameErrorMentionsTheName) {
    auto with_duplicate = tools();
    with_duplicate.push_back(with_duplicate[1]);
    try {
        Agent agent(std::make_unique<ScriptedLlm>(std::vector<LlmReply>{}), with_duplicate, "s");
        FAIL() << "expected std::invalid_argument";
    } catch (const std::invalid_argument& error) {
        EXPECT_EQ(std::string(error.what()), "Tool names must be unique; duplicate: save");
    }
}

TEST_F(AgentTest, ToolSchemaHasOpenAiFunctionShape) {
    const Json schema = tools()[0].schema();
    EXPECT_EQ(schema["type"], "function");
    const Json& function = schema["function"];
    EXPECT_EQ(function["name"], "add");
    EXPECT_EQ(function["description"], "Add two integers.");
    EXPECT_EQ(function["parameters"]["required"], (Json{"a", "b"}));
    EXPECT_EQ(function["parameters"]["additionalProperties"], false);
}

TEST(DenyAll, AlwaysRefuses) {
    EXPECT_FALSE(agentcore::deny_all("anything", Json::object()));
}

}  // namespace
