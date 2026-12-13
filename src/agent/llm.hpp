// llm.hpp - the contract between the agent loop and "something that decides the next step".
//
// Why it exists: the Agent depends only on Llm::complete(). The offline rule-based planner, the
// OpenAI adapter and the test doubles all implement this one interface, so swapping them needs
// no change to the agent (dependency inversion: the loop depends on an abstraction, not on a
// vendor API).
// How it fits: Agent owns a std::unique_ptr<Llm>; implementations live in rule_based_llm.hpp,
// openai_chat.hpp and the tests.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "agent/json.hpp"

namespace agentcore {

/// The model's request to run one tool with JSON arguments.
struct ToolCall {
    /// Id chosen by the model; the tool result message must quote it as "tool_call_id".
    std::string id;
    /// Name of the tool to run.
    std::string name;
    /// Arguments object (may be {"_invalid_json": raw} if the model sent malformed JSON).
    Json arguments;
};

/// One model turn: tool calls to execute or - when there are none - the final answer.
struct LlmReply {
    /// Text of the turn; std::nullopt when the model only requested tools.
    std::optional<std::string> content;
    /// Tool calls to execute; empty means `content` is the final answer.
    std::vector<ToolCall> tool_calls;
};

/// Anything that can choose the next step of a conversation.
///
/// Polymorphic base class: always owned through std::unique_ptr<Llm>. The virtual destructor
/// makes deleting a derived object through a base pointer well defined.
class Llm {
public:
    virtual ~Llm() = default;

    /// Return the next assistant turn.
    /// @param messages Conversation in OpenAI chat format: an array of
    ///        {"role": "system"|"user"|"assistant"|"tool", ...} objects.
    /// @param tools    Array of tool descriptions (Tool::schema()).
    /// @throws std::runtime_error (or a subclass) if the model cannot be reached.
    /// Thread-safety: implementations are not required to be thread-safe.
    virtual LlmReply complete(const Json& messages, const Json& tools) = 0;

protected:
    // Copy/move only through derived classes; prevents slicing a base-class object by accident.
    Llm() = default;
    Llm(const Llm&) = default;
    Llm(Llm&&) = default;
    Llm& operator=(const Llm&) = default;
    Llm& operator=(Llm&&) = default;
};

}  // namespace agentcore
