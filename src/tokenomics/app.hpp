// app.hpp - wiring shared by the executable and the tests.
//
// Why it exists: main.cpp should only parse the command line and pick the LLM; building the
// agent and running the demo questions lives here so the end-to-end tests run exactly the same
// code as the program (with a temporary outbox and a scripted approver).
// How it fits: main.cpp -> make_agent() -> agentcore::Agent with build_tools() and a planner.
#pragma once

#include <filesystem>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "agent/agent.hpp"
#include "agent/llm.hpp"
#include "tokenomics/data.hpp"

namespace tokenomics {

/// The three questions `tokenomics-agent demo` asks.
[[nodiscard]] const std::vector<std::string>& demo_questions();

/// A new offline planner, owned by the caller (the Agent).
[[nodiscard]] std::unique_ptr<agentcore::Llm> make_offline_llm();

/// Agent with the seven tokenomics tools. `store` must outlive the returned Agent.
[[nodiscard]] agentcore::Agent make_agent(const Store& store, std::unique_ptr<agentcore::Llm> llm,
                                          std::filesystem::path outbox,
                                          agentcore::Approver approver);

/// Run each question and print it with its steps and answer (agentcore::print_result format).
void run_questions(agentcore::Agent& agent, const std::vector<std::string>& questions,
                   std::ostream& out);

}  // namespace tokenomics
