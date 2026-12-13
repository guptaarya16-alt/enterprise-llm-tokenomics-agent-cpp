// rule_based_llm.hpp - offline, deterministic stand-in for a real LLM.
//
// Why it exists: demos and tests must run without an API key, network access or cost. A domain
// planner derives from RuleBasedLlm and implements next_step() with plain rules (keywords,
// regexes). Because RuleBasedLlm speaks the same OpenAI message format as a real model, the
// Agent cannot tell the difference: the same loop, tools, validation and approval gate run in
// offline demos, tests and real-LLM mode.
// How it fits: RuleBasedLlm implements Llm::complete() by turning the conversation into
// (question, observations) and turning the planner's decision back into an LlmReply.
#pragma once

#include <string>
#include <variant>
#include <vector>

#include "agent/json.hpp"
#include "agent/llm.hpp"

namespace agentcore {

/// A tool call and its result, reconstructed from the conversation history.
struct Observation {
    std::string tool;    ///< tool name
    Json arguments;      ///< arguments the tool was called with
    std::string status;  ///< "ok" | "error" | "rejected"
    Json output;         ///< tool output, or the error message as a JSON string
};

/// The planner's decision to call one tool.
struct ToolRequest {
    std::string name;  ///< tool name
    Json arguments;    ///< arguments object
};

/// Pair every tool result in `messages` with the tool call that requested it.
///
/// Assistant messages carry "tool_calls" (with ids and JSON-string arguments); tool messages
/// carry the matching "tool_call_id" and a JSON-string payload {"status": .., "output": ..}
/// written by the Agent.
/// @param messages Conversation in OpenAI chat format.
/// @returns Observations in conversation order.
/// @throws std::invalid_argument if a tool message refers to an unknown tool_call_id;
///         nlohmann::json exceptions if a payload is not the JSON the Agent writes.
[[nodiscard]] std::vector<Observation> observations(const Json& messages);

/// Base class for offline planners (template method pattern: complete() is fixed, the domain
/// supplies next_step()).
class RuleBasedLlm : public Llm {
public:
    /// Ask next_step() for a decision and wrap it in an LlmReply.
    ///
    /// The question is the content of the FIRST user message. A tool request becomes one
    /// ToolCall with id "call_<number of observations + 1>"; a string becomes the final answer.
    /// @throws std::invalid_argument if the conversation has no user message.
    LlmReply complete(const Json& messages, const Json& tools) override;

    /// Decide the next step.
    /// @param question The user's question.
    /// @param history  Every tool call made so far, with its result.
    /// @returns a ToolRequest to call a tool, or a std::string with the final answer.
    /// Must be deterministic: the same inputs always give the same decision.
    [[nodiscard]] virtual std::variant<ToolRequest, std::string> next_step(
        const std::string& question, const std::vector<Observation>& history) const = 0;
};

}  // namespace agentcore
