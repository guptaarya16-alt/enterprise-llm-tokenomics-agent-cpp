// planner.hpp - the offline, rule-based planner for the tokenomics agent.
//
// Why it exists: the demo and the tests must run without an API key or network. The planner
// reads the question with a few regular expressions, decides which tools to call, and writes the
// final answer from the tool outputs only (it never invents a number).
// How it fits: derives from agentcore::RuleBasedLlm, so the Agent treats it exactly like a real
// LLM (same loop, same schema validation, same approval gate). Selected with --llm offline.
#pragma once

#include <string>
#include <variant>
#include <vector>

#include "agent/rule_based_llm.hpp"

namespace tokenomics {

/// Keyword rules (case-insensitive), in the order the tools are called:
///  - "increase|raise" + team id + whole-dollar amount -> budget_status, request_budget_increase
///  - "over budget|exceed|budget status"               -> budget_status
///  - "spike|anomal|why did"                           -> detect_spend_anomalies
///  - "save|saving|cheaper|optimi"                     -> recommend_savings
///  - "price|pricing" + model id                       -> explain_model_pricing
///  - "rate limit|burst|throttl" + team id             -> simulate_rate_limit
///  - only when nothing above matched: "which teams" -> budget_status,
///    "spend|cost|breakdown" -> spend_summary; otherwise a help text.
class OfflinePlanner : public agentcore::RuleBasedLlm {
public:
    [[nodiscard]] std::variant<agentcore::ToolRequest, std::string> next_step(
        const std::string& question,
        const std::vector<agentcore::Observation>& history) const override;
};

/// The tool calls the planner makes for `question` before it answers, ignoring the special
/// budget-increase flow (exposed for tests).
[[nodiscard]] std::vector<agentcore::ToolRequest> plan_tools(const std::string& question);

/// The text the planner answers with when no rule matches.
[[nodiscard]] std::string help_text();

}  // namespace tokenomics
