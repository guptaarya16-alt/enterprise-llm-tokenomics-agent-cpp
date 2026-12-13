// cli.hpp - shared command-line helpers for every agent executable.
//
// Why it exists: each domain executable offers the same interface - `ask "<question>"`,
// `demo`, `help` and the options --llm, --approve, --verbose, --data-dir, --outbox - and prints
// results in the same format. Keeping that here means main.cpp only wires the domain together.
// How it fits: main() calls parse_cli(), builds the Agent with make_approver() (and
// make_step_logger() for --verbose), runs the questions and prints them with print_result().
#pragma once

#include <filesystem>
#include <iosfwd>
#include <string>
#include <string_view>

#include "agent/agent.hpp"

namespace agentcore {

/// Parsed command line.
struct CliOptions {
    std::string command;                     ///< "ask" | "demo" | "help"
    std::string question;                    ///< only for "ask"
    std::string llm = "offline";             ///< "offline" | "openai"
    bool approve = false;                    ///< --approve: approve actions without asking
    bool verbose = false;                    ///< --verbose: log each step to stderr
    std::filesystem::path data_dir;          ///< --data-dir, default from the caller
    std::filesystem::path outbox = "outbox"; ///< --outbox: where approved actions write files
};

/// Usage text for `program` (the executable name), ending with a newline.
[[nodiscard]] std::string usage(std::string_view program);

/// Parse the command line.
///
/// Grammar: `[options] ask "<question>"`, `[options] demo`, `help` (also -h / --help).
/// Options may appear before or after the command; values can be given as `--llm openai` or
/// `--llm=openai`.
/// @param argc, argv       As passed to main(); argv[0] is the program name.
/// @param default_data_dir Used when --data-dir is not given.
/// @throws std::invalid_argument with a message that ends in a usage hint, for unknown
///         options or commands, missing values, a missing or empty question, or an --llm value
///         other than offline/openai.
[[nodiscard]] CliOptions parse_cli(int argc, char** argv, std::filesystem::path default_data_dir);

/// True if standard input is an interactive terminal (not a pipe, file or /dev/null).
[[nodiscard]] bool stdin_is_terminal();

/// Choose how side-effecting actions get approved.
/// @param auto_approve true (from --approve): approve everything.
/// @returns always-true if auto_approve; otherwise an interactive console prompt if stdin is a
///          terminal; otherwise deny_all (nobody is there to say yes).
[[nodiscard]] Approver make_approver(bool auto_approve);

/// Approver that asks on `out` with "Approve <tool> <args>? [y/N] " and reads one line from
/// `in`; "y" or "yes" (any case) approves, anything else (including end of input) denies.
/// Ownership: the streams are captured by reference and must outlive the returned Approver.
[[nodiscard]] Approver make_prompt_approver(std::istream& in, std::ostream& out);

/// Step logger for --verbose: writes "INFO agent: turn N: <tool> -> <status>" to std::cerr.
/// Arguments are deliberately not logged (they may contain sensitive values).
/// @returns an empty StepLogger (no logging) when `verbose` is false.
[[nodiscard]] StepLogger make_step_logger(bool verbose);

/// Print the question, every tool call with its status, and the final answer:
///   "\nQuestion: <q>\n", then "  step N: <tool>(<compact args json>) -> <status>\n" per step,
///   then "\n<answer>\n\n".
void print_result(std::ostream& out, const std::string& question, const AgentResult& result);

}  // namespace agentcore
