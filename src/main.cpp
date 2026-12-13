// main.cpp - command line entry point of tokenomics-agent.
//
//   tokenomics-agent demo                       three demo questions (offline, no API key)
//   tokenomics-agent ask "Which teams will go over budget this month?"
//   tokenomics-agent --approve --outbox out ask "Increase the budget for TEAM-03 by 1500 USD."
//   tokenomics-agent --llm openai ask "..."     real LLM (build with -DAGENT_WITH_CURL=ON)
//
// Exit codes: 0 success, 1 runtime error (for example bad data), 2 command-line mistake.
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "agent/cli.hpp"
#include "tokenomics/app.hpp"
#include "tokenomics/data.hpp"

#if AGENT_WITH_CURL
#include "agent/curl_transport.hpp"
#include "agent/openai_chat.hpp"
#endif

#ifndef DEFAULT_DATA_DIR
#define DEFAULT_DATA_DIR "data"
#endif

namespace {

/// The LLM chosen by --llm. unique_ptr because the Agent takes ownership.
std::unique_ptr<agentcore::Llm> make_llm(const std::string& kind) {
    if (kind == "openai") {
#if AGENT_WITH_CURL
        return std::make_unique<agentcore::OpenAiChat>(std::make_unique<agentcore::CurlTransport>(),
                                                       agentcore::OpenAiConfig::from_env());
#else
        throw std::runtime_error(
            "--llm openai needs HTTP support: rebuild with -DAGENT_WITH_CURL=ON (libcurl).");
#endif
    }
    return tokenomics::make_offline_llm();
}

/// Load the data folder; any problem in the data is a runtime error (exit code 1), not a
/// command-line mistake, even when the parser reports it as std::invalid_argument.
tokenomics::Store load_data(const std::filesystem::path& data_dir) {
    try {
        return tokenomics::load_store(data_dir);
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("cannot load data: ") + error.what());
    }
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const agentcore::CliOptions options = agentcore::parse_cli(argc, argv, DEFAULT_DATA_DIR);
        if (options.command == "help") {
            std::cout << "tokenomics-agent - LLM spend, budgets and savings for Acme Corp's AI "
                         "platform team.\n\n"
                      << agentcore::usage("tokenomics-agent");
            return EXIT_SUCCESS;
        }
        const tokenomics::Store store = load_data(options.data_dir);
        agentcore::Agent agent =
            tokenomics::make_agent(store, make_llm(options.llm), options.outbox,
                                   agentcore::make_approver(options.approve));
        agent.set_step_logger(agentcore::make_step_logger(options.verbose));

        const std::vector<std::string> questions =
            options.command == "ask" ? std::vector<std::string>{options.question}
                                     : tokenomics::demo_questions();
        tokenomics::run_questions(agent, questions, std::cout);
        return EXIT_SUCCESS;
    } catch (const std::invalid_argument& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 2;  // command-line mistake
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
