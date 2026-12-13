// app.cpp - see app.hpp.
#include "tokenomics/app.hpp"

#include <utility>

#include "agent/cli.hpp"
#include "tokenomics/planner.hpp"
#include "tokenomics/tools.hpp"

namespace tokenomics {

const std::vector<std::string>& demo_questions() {
    static const std::vector<std::string> questions = {
        "Which teams will go over budget this month?",
        "Why did TEAM-01's spend spike, and how can it save money?",
        "Increase the budget for TEAM-03 by 1500 USD.",
    };
    return questions;
}

std::unique_ptr<agentcore::Llm> make_offline_llm() {
    return std::make_unique<OfflinePlanner>();
}

agentcore::Agent make_agent(const Store& store, std::unique_ptr<agentcore::Llm> llm,
                            std::filesystem::path outbox, agentcore::Approver approver) {
    return agentcore::Agent(std::move(llm), build_tools(store, std::move(outbox)), kSystemPrompt,
                            std::move(approver));
}

void run_questions(agentcore::Agent& agent, const std::vector<std::string>& questions,
                   std::ostream& out) {
    for (const std::string& question : questions) {
        agentcore::print_result(out, question, agent.run(question));
    }
}

}  // namespace tokenomics
