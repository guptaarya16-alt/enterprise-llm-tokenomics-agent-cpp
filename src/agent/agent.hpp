// agent.hpp - a small, framework-free tool-calling agent loop.
//
// The loop:
//   1. Send the conversation plus the JSON schemas of all tools to the LLM.
//   2. If the LLM requests tool calls: validate the arguments, run the tools (asking a human
//      first for tools that change something), append the results, and repeat.
//   3. If the LLM answers with text, that is the final answer.
//   4. Stop after max_steps model turns, so a confused model can never loop forever.
//
// Safety properties:
//   * Tools are the only way to read data or act; the LLM never touches data directly.
//   * Every argument object is validated against the tool's JSON Schema before the tool runs.
//   * Side-effecting tools run only after the Approver returns true (the default denies).
//   * Expected failures (ToolError) go back to the model as errors it can react to.
//     Unexpected exceptions propagate: hiding a bug would be worse than crashing.
//   * Every tool call is recorded in AgentResult::steps, so each answer can be audited.
//
// How it fits: domain code builds the tools and an Llm (offline planner or OpenAiChat), then
// calls Agent::run() once per question. The CLI helpers in cli.hpp print the result.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "agent/json.hpp"
#include "agent/llm.hpp"
#include "agent/tool.hpp"

namespace agentcore {

/// Decides whether a side-effecting tool may run: approver(tool_name, arguments) -> bool.
using Approver = std::function<bool(const std::string& tool, const Json& args)>;

/// Default approver: refuses everything, so nothing changes until a human says yes.
/// @returns always false.
bool deny_all(const std::string& tool, const Json& args);

/// Audit record of one tool call.
struct Step {
    std::string tool;    ///< tool name as requested by the model
    Json arguments;      ///< arguments as requested by the model
    std::string status;  ///< "ok" | "error" | "rejected"
    Json output;         ///< tool output, or an error message (JSON string)
};

/// The final answer plus the trace of tool calls that produced it.
struct AgentResult {
    std::string answer;         ///< final answer text (trimmed)
    std::vector<Step> steps;    ///< every tool call, in order
    std::string stop_reason;    ///< "answered" | "max_steps"
};

/// Optional observer called after every tool call with the model turn number (1-based).
/// Used for --verbose logging. Implementations should log the tool name and status only:
/// arguments may contain sensitive values.
using StepLogger = std::function<void(int turn, const Step& step)>;

/// Runs the tool loop for one question at a time.
///
/// Ownership: the Agent OWNS its Llm (std::unique_ptr), so an Agent is move-only. Tools are
/// copied in; any data their handlers capture by reference must outlive the Agent.
/// The agent keeps no memory between run() calls: each question starts a fresh conversation,
/// which keeps runs independent and easy to test.
/// Thread-safety: not thread-safe; use one Agent per thread.
class Agent {
public:
    /// Create an agent.
    /// @param llm           Decides each step; must not be null. Ownership moves into the Agent.
    /// @param tools         Tools the model may call; names must be unique.
    /// @param system_prompt First message of every conversation.
    /// @param approver      Asked before every tool with requires_approval; must not be empty.
    /// @param max_steps     Maximum number of model turns per question; must be >= 1.
    /// @throws std::invalid_argument for a null llm, duplicate or empty tool names, a tool
    ///         without a handler, an empty approver or max_steps < 1 (configuration bugs).
    Agent(std::unique_ptr<Llm> llm, std::vector<Tool> tools, std::string system_prompt,
          Approver approver = deny_all, int max_steps = 8);

    Agent(const Agent&) = delete;
    Agent& operator=(const Agent&) = delete;
    Agent(Agent&&) = default;
    Agent& operator=(Agent&&) = default;
    ~Agent() = default;

    /// Answer one question, calling tools as the LLM requests.
    /// @returns the answer, the step trace and why the loop stopped.
    /// @throws whatever the Llm throws (for example a network error) and any exception a tool
    ///         handler throws that is not a ToolError.
    AgentResult run(const std::string& question);

    /// Install (or, with an empty function, remove) a per-step observer for logging.
    void set_step_logger(StepLogger logger);

private:
    /// Validate, approve and run one tool call. Never throws for expected problems.
    Step execute(const ToolCall& call) const;

    std::unique_ptr<Llm> llm_;
    // std::map keeps names sorted, which gives a stable "Available: a, b" list for free.
    std::map<std::string, Tool, std::less<>> tools_;
    Json schemas_;  // built once in the constructor, reused every turn
    std::string system_prompt_;
    Approver approver_;
    int max_steps_;
    StepLogger step_logger_;
};

}  // namespace agentcore
