// agent.cpp - implementation of the tool-calling loop described in agent.hpp.
//
// The messages built here follow the OpenAI chat format exactly, because a real model (through
// OpenAiChat) reads them; RuleBasedLlm reads the same shapes back in rule_based_llm.cpp.
#include "agent/agent.hpp"

#include <stdexcept>
#include <string>
#include <utility>

#include "agent/csv.hpp"  // trim()
#include "agent/json_schema.hpp"

namespace agentcore {
namespace {

const char* const kRejectedMessage = "Not executed: a human reviewer did not approve this action.";

Json text_message(const std::string& role, const std::string& content) {
    Json message = Json::object();
    message["role"] = role;
    message["content"] = content;
    return message;
}

/// Re-create the assistant turn in OpenAI format. The API requires this message (with the
/// tool call ids) before the matching tool results, and it expects the arguments as a JSON
/// STRING, not as a nested object.
Json assistant_message(const LlmReply& reply) {
    Json calls = Json::array();
    for (const ToolCall& call : reply.tool_calls) {
        Json function = Json::object();
        function["name"] = call.name;
        function["arguments"] = dump_compact(call.arguments);
        Json entry = Json::object();
        entry["id"] = call.id;
        entry["type"] = "function";
        entry["function"] = std::move(function);
        calls.push_back(std::move(entry));
    }
    Json message = Json::object();
    message["role"] = "assistant";
    message["content"] = reply.content ? Json(*reply.content) : Json(nullptr);
    message["tool_calls"] = std::move(calls);
    return message;
}

/// The tool message carries {"status": .., "output": ..} serialized as a string.
Json tool_message(const std::string& tool_call_id, const Step& step) {
    Json payload = Json::object();
    payload["status"] = step.status;
    payload["output"] = step.output;
    Json message = Json::object();
    message["role"] = "tool";
    message["tool_call_id"] = tool_call_id;
    message["content"] = dump_compact(payload);
    return message;
}

std::string join(const std::vector<std::string>& parts, const std::string& separator) {
    std::string text;
    for (const std::string& part : parts) {
        if (!text.empty()) {
            text += separator;
        }
        text += part;
    }
    return text;
}

}  // namespace

bool deny_all(const std::string& /*tool*/, const Json& /*args*/) {
    return false;
}

Agent::Agent(std::unique_ptr<Llm> llm, std::vector<Tool> tools, std::string system_prompt,
             Approver approver, int max_steps)
    : llm_(std::move(llm)),
      schemas_(Json::array()),
      system_prompt_(std::move(system_prompt)),
      approver_(std::move(approver)),
      max_steps_(max_steps) {
    if (!llm_) {
        throw std::invalid_argument("Agent needs an LLM (got a null pointer)");
    }
    if (!approver_) {
        throw std::invalid_argument("Agent needs an approver (use deny_all to refuse everything)");
    }
    for (Tool& tool : tools) {
        if (tool.name.empty()) {
            throw std::invalid_argument("Tool names must not be empty");
        }
        if (!tool.handler) {
            throw std::invalid_argument("Tool '" + tool.name + "' has no handler");
        }
        // Build the schema before the tool is moved into the map; schemas keep input order.
        schemas_.push_back(tool.schema());
        const std::string name = tool.name;
        if (!tools_.try_emplace(name, std::move(tool)).second) {
            throw std::invalid_argument("Tool names must be unique; duplicate: " + name);
        }
    }
    if (max_steps_ < 1) {
        throw std::invalid_argument("max_steps must be at least 1");
    }
}

void Agent::set_step_logger(StepLogger logger) {
    step_logger_ = std::move(logger);
}

AgentResult Agent::run(const std::string& question) {
    Json messages = Json::array();
    messages.push_back(text_message("system", system_prompt_));
    messages.push_back(text_message("user", question));

    AgentResult result;
    for (int turn = 1; turn <= max_steps_; ++turn) {
        const LlmReply reply = llm_->complete(messages, schemas_);
        if (reply.tool_calls.empty()) {
            result.answer = trim(reply.content.value_or(""));
            result.stop_reason = "answered";
            return result;
        }
        messages.push_back(assistant_message(reply));
        for (const ToolCall& call : reply.tool_calls) {
            Step step = execute(call);
            if (step_logger_) {
                step_logger_(turn, step);
            }
            messages.push_back(tool_message(call.id, step));
            result.steps.push_back(std::move(step));
        }
    }
    result.answer =
        "Stopped after " + std::to_string(max_steps_) + " model turns without a final answer.";
    result.stop_reason = "max_steps";
    return result;
}

Step Agent::execute(const ToolCall& call) const {
    const auto found = tools_.find(call.name);
    if (found == tools_.end()) {
        std::vector<std::string> names;
        for (const auto& entry : tools_) {
            names.push_back(entry.first);  // already sorted: std::map orders its keys
        }
        return Step{call.name, call.arguments, "error",
                    "Unknown tool. Available: " + join(names, ", ")};
    }
    const Tool& tool = found->second;

    const std::vector<std::string> errors = validate(tool.parameters, call.arguments);
    if (!errors.empty()) {
        return Step{call.name, call.arguments, "error", "Invalid arguments: " + join(errors, "; ")};
    }
    if (tool.requires_approval && !approver_(tool.name, call.arguments)) {
        return Step{tool.name, call.arguments, "rejected", kRejectedMessage};
    }
    try {
        return Step{tool.name, call.arguments, "ok", tool.handler(call.arguments)};
    } catch (const ToolError& error) {
        // Expected, user-facing failure: report it to the model. Other exceptions propagate.
        return Step{tool.name, call.arguments, "error", error.what()};
    }
}

}  // namespace agentcore
