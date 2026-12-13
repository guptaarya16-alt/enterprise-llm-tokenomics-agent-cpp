// cli.cpp - command-line parsing, approval prompts and result printing (see cli.hpp).
#include "agent/cli.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <io.h>  // _isatty, _fileno
#else
#include <unistd.h>  // isatty, fileno
#endif

#include "agent/csv.hpp"  // trim()

namespace agentcore {
namespace {

/// Throws std::invalid_argument with a hint that points to the help command.
[[noreturn]] void usage_error(const std::string& program, const std::string& message) {
    throw std::invalid_argument(message + " (run '" + program + " help' for usage)");
}

std::string lower_case(std::string text) {
    // Cast to unsigned char first: passing a negative char to std::tolower is undefined.
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

/// Parses the command line one argument at a time. A small class keeps the shared state
/// (position, program name, result) out of long parameter lists.
class CliParser {
public:
    CliParser(std::vector<std::string> args, std::string program, CliOptions options)
        : args_(std::move(args)), program_(std::move(program)), options_(std::move(options)) {}

    CliOptions parse() {
        std::vector<std::string> positionals;
        while (index_ < args_.size()) {
            const std::string arg = args_[index_++];
            if (arg.size() > 1 && arg.front() == '-') {
                handle_option(arg);
            } else {
                positionals.push_back(arg);
            }
        }
        apply_positionals(positionals);
        return options_;
    }

private:
    void handle_option(const std::string& arg) {
        // Split "--name=value" into name and inline value.
        const std::size_t equals = arg.find('=');
        const std::string name = arg.substr(0, equals);
        std::optional<std::string> inline_value;
        if (equals != std::string::npos) {
            inline_value = arg.substr(equals + 1);
        }

        if (name == "-h" || name == "--help") {
            options_.command = "help";
        } else if (name == "--approve" || name == "--verbose") {
            if (inline_value) {
                usage_error(program_, name + " does not take a value");
            }
            if (name == "--approve") {
                options_.approve = true;
            } else {
                options_.verbose = true;
            }
        } else if (name == "--llm") {
            options_.llm = take_value(name, inline_value);
            if (options_.llm != "offline" && options_.llm != "openai") {
                usage_error(program_, "--llm must be 'offline' or 'openai', got '" + options_.llm +
                                          "'");
            }
        } else if (name == "--data-dir") {
            options_.data_dir = take_value(name, inline_value);
        } else if (name == "--outbox") {
            options_.outbox = take_value(name, inline_value);
        } else {
            usage_error(program_, "unknown option '" + name + "'");
        }
    }

    /// The option's value: either the "=value" part or the next argument.
    std::string take_value(const std::string& name, const std::optional<std::string>& inline_value) {
        if (inline_value) {
            if (inline_value->empty()) {
                usage_error(program_, name + " needs a value");
            }
            return *inline_value;
        }
        if (index_ >= args_.size()) {
            usage_error(program_, name + " needs a value");
        }
        return args_[index_++];
    }

    void apply_positionals(const std::vector<std::string>& positionals) {
        if (options_.command == "help") {
            return;  // --help wins over everything else
        }
        if (positionals.empty()) {
            usage_error(program_, "missing command: use ask, demo or help");
        }
        options_.command = positionals.front();
        if (options_.command == "ask") {
            if (positionals.size() != 2 || trim(positionals[1]).empty()) {
                usage_error(program_, "ask needs exactly one non-empty question in quotes");
            }
            options_.question = positionals[1];
        } else if (options_.command == "demo" || options_.command == "help") {
            if (positionals.size() != 1) {
                usage_error(program_, options_.command + " takes no arguments, got '" +
                                          positionals[1] + "'");
            }
        } else {
            usage_error(program_, "unknown command '" + options_.command + "'");
        }
    }

    std::vector<std::string> args_;
    std::string program_;
    CliOptions options_;
    std::size_t index_ = 0;
};

}  // namespace

std::string usage(std::string_view program) {
    const std::string name(program);
    return "Usage: " + name + " [options] ask \"<question>\"\n" +
           "       " + name + " [options] demo\n" +
           "       " + name + " help\n"
           "\n"
           "Options:\n"
           "  --llm offline|openai  who plans the steps (default: offline)\n"
           "  --approve             approve side-effecting actions without asking\n"
           "  --data-dir <path>     folder with the data files\n"
           "  --outbox <path>       folder for files written by approved actions"
           " (default: outbox)\n"
           "  --verbose             log each agent step to stderr\n";
}

CliOptions parse_cli(int argc, char** argv, std::filesystem::path default_data_dir) {
    std::string program = "agent";
    if (argc > 0 && argv[0] != nullptr) {
        // "build/echo-agent.exe" -> "echo-agent": short and free of local folder names.
        program = std::filesystem::path(argv[0]).stem().string();
    }
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(argv[i]);
    }
    CliOptions defaults;
    defaults.data_dir = std::move(default_data_dir);
    return CliParser(std::move(args), std::move(program), std::move(defaults)).parse();
}

bool stdin_is_terminal() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(fileno(stdin)) != 0;
#endif
}

Approver make_prompt_approver(std::istream& in, std::ostream& out) {
    // The lambda stores references to the streams, not copies (streams cannot be copied);
    // the caller guarantees they outlive the Approver.
    return [&in, &out](const std::string& tool, const Json& args) {
        out << "Approve " << tool << " " << dump_compact(args) << "? [y/N] " << std::flush;
        std::string line;
        if (!std::getline(in, line)) {
            return false;  // end of input: nobody approved
        }
        const std::string reply = lower_case(trim(line));
        return reply == "y" || reply == "yes";
    };
}

Approver make_approver(bool auto_approve) {
    if (auto_approve) {
        return [](const std::string&, const Json&) { return true; };
    }
    if (stdin_is_terminal()) {
        return make_prompt_approver(std::cin, std::cout);
    }
    return deny_all;
}

StepLogger make_step_logger(bool verbose) {
    if (!verbose) {
        return {};
    }
    return [](int turn, const Step& step) {
        // Build the whole line first and write it with one call, so it cannot be interleaved
        // with other output.
        std::ostringstream line;
        line << "INFO agent: turn " << turn << ": " << step.tool << " -> " << step.status << '\n';
        std::cerr << line.str();
    };
}

void print_result(std::ostream& out, const std::string& question, const AgentResult& result) {
    out << "\nQuestion: " << question << '\n';
    int number = 1;
    for (const Step& step : result.steps) {
        out << "  step " << number++ << ": " << step.tool << '(' << dump_compact(step.arguments)
            << ") -> " << step.status << '\n';
    }
    out << '\n' << result.answer << "\n\n";
}

}  // namespace agentcore
