// test_cli.cpp - tests for the shared command-line helpers (cli.hpp).
#include <gtest/gtest.h>

#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "agent/agent.hpp"
#include "agent/cli.hpp"
#include "agent/json.hpp"

namespace {

using agentcore::CliOptions;
using agentcore::Json;

/// Calls parse_cli with argv built from `args` (argv[0] is the program name).
CliOptions parse(std::vector<std::string> args) {
    args.insert(args.begin(), "build/my-agent.exe");
    // parse_cli takes char** like main(); the strings in `args` own the characters.
    std::vector<char*> argv;
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    return agentcore::parse_cli(static_cast<int>(argv.size()), argv.data(), "default-data");
}

std::string parse_error(const std::vector<std::string>& args) {
    try {
        static_cast<void>(parse(args));
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    ADD_FAILURE() << "expected std::invalid_argument";
    return "";
}

TEST(ParseCli, AskWithDefaults) {
    const CliOptions options = parse({"ask", "Which claims are pending?"});
    EXPECT_EQ(options.command, "ask");
    EXPECT_EQ(options.question, "Which claims are pending?");
    EXPECT_EQ(options.llm, "offline");
    EXPECT_FALSE(options.approve);
    EXPECT_FALSE(options.verbose);
    EXPECT_EQ(options.data_dir, std::filesystem::path("default-data"));
    EXPECT_EQ(options.outbox, std::filesystem::path("outbox"));
}

TEST(ParseCli, DemoWithAllOptionsBeforeAndAfterTheCommand) {
    const CliOptions options = parse({"--approve", "--llm", "openai", "demo", "--verbose",
                                      "--data-dir=other", "--outbox", "out2"});
    EXPECT_EQ(options.command, "demo");
    EXPECT_TRUE(options.approve);
    EXPECT_TRUE(options.verbose);
    EXPECT_EQ(options.llm, "openai");
    EXPECT_EQ(options.data_dir, std::filesystem::path("other"));
    EXPECT_EQ(options.outbox, std::filesystem::path("out2"));
}

TEST(ParseCli, HelpForms) {
    EXPECT_EQ(parse({"help"}).command, "help");
    EXPECT_EQ(parse({"--help"}).command, "help");
    EXPECT_EQ(parse({"-h", "ask"}).command, "help");
}

TEST(ParseCli, InvalidArgumentsGiveAUsageHint) {
    EXPECT_EQ(parse_error({}), "missing command: use ask, demo or help (run 'my-agent help' for usage)");
    EXPECT_EQ(parse_error({"fly"}), "unknown command 'fly' (run 'my-agent help' for usage)");
    EXPECT_EQ(parse_error({"ask"}),
              "ask needs exactly one non-empty question in quotes (run 'my-agent help' for usage)");
    EXPECT_NE(parse_error({"ask", "   "}).find("non-empty question"), std::string::npos);
    EXPECT_NE(parse_error({"ask", "a", "b"}).find("exactly one"), std::string::npos);
    EXPECT_NE(parse_error({"demo", "extra"}).find("takes no arguments"), std::string::npos);
    EXPECT_NE(parse_error({"--llm", "magic", "demo"}).find("--llm must be"), std::string::npos);
    EXPECT_NE(parse_error({"demo", "--llm"}).find("--llm needs a value"), std::string::npos);
    EXPECT_NE(parse_error({"demo", "--outbox="}).find("--outbox needs a value"), std::string::npos);
    EXPECT_NE(parse_error({"demo", "--approve=yes"}).find("does not take a value"),
              std::string::npos);
    EXPECT_NE(parse_error({"demo", "--fast"}).find("unknown option '--fast'"), std::string::npos);
}

TEST(Usage, MentionsProgramCommandsAndOptions) {
    const std::string text = agentcore::usage("my-agent");
    for (const char* expected : {"my-agent [options] ask", "my-agent [options] demo", "--llm",
                                 "--approve", "--data-dir", "--outbox", "--verbose"}) {
        EXPECT_NE(text.find(expected), std::string::npos) << expected;
    }
}

TEST(Approvers, AutoApproveSaysYes) {
    EXPECT_TRUE(agentcore::make_approver(true)("send", Json::object()));
}

TEST(Approvers, PromptApproverAcceptsYesOnly) {
    std::istringstream in("y\n YES \nno\n\n");
    std::ostringstream out;
    const agentcore::Approver approver = agentcore::make_prompt_approver(in, out);
    const Json args{{"id", "A-1"}};
    EXPECT_TRUE(approver("send", args));
    EXPECT_TRUE(approver("send", args));
    EXPECT_FALSE(approver("send", args));
    EXPECT_FALSE(approver("send", args));
    EXPECT_FALSE(approver("send", args));  // end of input means "no"
    std::string expected;
    for (int i = 0; i < 5; ++i) {
        expected += R"(Approve send {"id":"A-1"}? [y/N] )";
    }
    EXPECT_EQ(out.str(), expected);
}

TEST(StepLogger, EmptyWhenNotVerbose) {
    EXPECT_FALSE(static_cast<bool>(agentcore::make_step_logger(false)));
    EXPECT_TRUE(static_cast<bool>(agentcore::make_step_logger(true)));
}

TEST(PrintResult, MatchesThePythonLayout) {
    agentcore::AgentResult result;
    result.answer = "All done.";
    result.stop_reason = "answered";
    result.steps.push_back({"get_claim", Json{{"claim_id", "CLM-1004"}}, "ok", Json::object()});
    result.steps.push_back({"send", Json{{"to", "queue"}, {"n", 2}}, "rejected", "Not executed"});
    std::ostringstream out;
    agentcore::print_result(out, "Review CLM-1004", result);
    EXPECT_EQ(out.str(),
              "\nQuestion: Review CLM-1004\n"
              "  step 1: get_claim({\"claim_id\":\"CLM-1004\"}) -> ok\n"
              "  step 2: send({\"to\":\"queue\",\"n\":2}) -> rejected\n"
              "\nAll done.\n\n");
}

}  // namespace
