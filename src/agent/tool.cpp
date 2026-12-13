// tool.cpp - builds the OpenAI function-tool description of a Tool.
//
// Why it exists: keeps the wire format in one place; the Agent builds all schemas once.
// How it fits: Agent's constructor calls Tool::schema() for every tool.
#include "agent/tool.hpp"

namespace agentcore {

Json Tool::schema() const {
    Json function = Json::object();
    function["name"] = name;
    function["description"] = description;
    function["parameters"] = parameters;
    return Json{{"type", "function"}, {"function", function}};
}

}  // namespace agentcore
