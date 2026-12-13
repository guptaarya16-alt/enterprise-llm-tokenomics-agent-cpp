// rule_based_llm.cpp - conversation <-> (question, observations) translation for offline planners.
//
// How it fits: see rule_based_llm.hpp. The message shapes read here are exactly the ones the
// Agent writes in agent.cpp.
#include "agent/rule_based_llm.hpp"

#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace agentcore {
namespace {

/// The string stored under `key`, or "" if the key is missing or is not a string.
std::string string_field(const Json& message, const char* key) {
    const auto found = message.find(key);
    if (found == message.end() || !found->is_string()) {
        return {};
    }
    return found->get<std::string>();
}

/// Content of the first user message: the question the agent is answering.
std::string first_user_question(const Json& messages) {
    for (const Json& message : messages) {
        if (string_field(message, "role") == "user") {
            return string_field(message, "content");
        }
    }
    throw std::invalid_argument("The conversation has no user message.");
}

}  // namespace

std::vector<Observation> observations(const Json& messages) {
    // Tool calls are requested in an assistant message and answered later in separate tool
    // messages; the map remembers each request by id until its result arrives.
    std::map<std::string, ToolRequest> requested;
    std::vector<Observation> result;
    for (const Json& message : messages) {
        const std::string role = string_field(message, "role");
        if (role == "assistant") {
            const auto calls = message.find("tool_calls");
            if (calls == message.end() || !calls->is_array()) {
                continue;  // a plain text assistant turn carries no tool calls
            }
            for (const Json& call : *calls) {
                const Json& function = call.at("function");
                requested[call.at("id").get<std::string>()] = ToolRequest{
                    function.at("name").get<std::string>(),
                    Json::parse(function.at("arguments").get<std::string>())};
            }
        } else if (role == "tool") {
            const std::string id = message.at("tool_call_id").get<std::string>();
            const auto request = requested.find(id);
            if (request == requested.end()) {
                throw std::invalid_argument("Tool result for unknown tool_call_id: " + id);
            }
            const Json payload = Json::parse(message.at("content").get<std::string>());
            result.push_back(Observation{request->second.name, request->second.arguments,
                                         payload.at("status").get<std::string>(),
                                         payload.at("output")});
        }
    }
    return result;
}

LlmReply RuleBasedLlm::complete(const Json& messages, const Json& /*tools*/) {
    const std::string question = first_user_question(messages);
    const std::vector<Observation> history = observations(messages);
    auto decision = next_step(question, history);

    LlmReply reply;
    if (auto* answer = std::get_if<std::string>(&decision)) {
        reply.content = std::move(*answer);
        return reply;
    }
    auto& request = std::get<ToolRequest>(decision);
    reply.tool_calls.push_back(ToolCall{"call_" + std::to_string(history.size() + 1),
                                        std::move(request.name), std::move(request.arguments)});
    return reply;
}

}  // namespace agentcore
