// tool.hpp - what a tool is: a named, documented, schema-checked function the agent may call.
//
// Why it exists: tools are the ONLY way the agent reads data or changes anything. Describing
// each tool with a name, a description and a JSON Schema lets the LLM choose tools correctly and
// lets the agent validate arguments before any code runs.
// How it fits: domain code builds a std::vector<Tool>; the Agent (agent.hpp) sends
// Tool::schema() to the LLM and calls Tool::handler when the model requests the tool.
#pragma once

#include <functional>
#include <stdexcept>
#include <string>

#include "agent/json.hpp"

namespace agentcore {

/// An expected, user-facing failure inside a tool handler (for example "Unknown claim id").
///
/// The agent catches ToolError and returns its message to the model as an "error" step, so the
/// model can react (try another id, ask the user). Any OTHER exception is treated as a bug and
/// propagates out of Agent::run: hiding a bug would be worse than crashing.
class ToolError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;  // ToolError("message")
};

/// A function the agent may call, plus the metadata an LLM needs to use it correctly.
///
/// Value type: copyable and cheap to move. The handler is a std::function, so it can be a
/// lambda that captures what it needs (for example a reference to a read-only data store that
/// must outlive the Agent).
struct Tool {
    /// Unique name the model uses to call the tool, e.g. "get_claim".
    std::string name;
    /// One or two sentences telling the model when to use the tool.
    std::string description;
    /// JSON Schema of the arguments object (see json_schema.hpp for the supported subset).
    Json parameters;
    /// Runs the tool with already-validated arguments and returns a JSON result.
    /// May throw ToolError for expected failures.
    std::function<Json(const Json&)> handler;
    /// True for side-effecting tools: they run only after a human approves (see Approver).
    bool requires_approval = false;

    /// Describe the tool in the OpenAI "function tool" format:
    /// {"type":"function","function":{"name":..,"description":..,"parameters":..}}.
    /// @returns a new JSON object; the Tool itself is unchanged.
    [[nodiscard]] Json schema() const;
};

}  // namespace agentcore
