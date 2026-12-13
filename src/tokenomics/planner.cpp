// planner.cpp - keyword rules and answer templates of the offline planner (see planner.hpp).
#include "tokenomics/planner.hpp"

#include <cstdint>
#include <iomanip>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <utility>

#include "agent/json.hpp"

namespace tokenomics {
namespace {

using agentcore::Json;
using agentcore::Observation;
using agentcore::ToolRequest;

constexpr auto kIcase = std::regex::ECMAScript | std::regex::icase;

bool contains(const std::string& text, const char* pattern) {
    return std::regex_search(text, std::regex(pattern, kIcase));
}

/// First team id in the text, normalised to upper case ("team-3" is not an id).
std::optional<std::string> find_team(const std::string& text) {
    std::smatch match;
    if (std::regex_search(text, match, std::regex(R"(\bteam-(\d{2})\b)", kIcase))) {
        return "TEAM-" + match[1].str();
    }
    return std::nullopt;
}

/// A model id looks like "atlas-mini": letters/digits, a dash, then a letter.
std::optional<std::string> find_model(const std::string& text) {
    std::string lower = text;
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    std::smatch match;
    if (std::regex_search(lower, match, std::regex(R"(\b([a-z][a-z0-9]*-[a-z][a-z0-9-]*)\b)"))) {
        return match[1].str();
    }
    return std::nullopt;
}

std::optional<int> find_int(const std::string& text, const char* pattern) {
    std::smatch match;
    if (std::regex_search(text, match, std::regex(pattern, kIcase))) {
        std::string digits;
        for (char c : match[1].str()) {
            if (c != ',') {
                digits += c;
            }
        }
        if (!digits.empty() && digits.size() <= 9) {
            return std::stoi(digits);
        }
    }
    return std::nullopt;
}

struct Amount {
    bool found = false;
    bool whole = false;  ///< false for "1500.50" or an absurdly long number
    std::int64_t usd = 0;
};

/// "$1,500", "1500 USD" or "1500 dollars".
Amount find_amount(const std::string& text) {
    std::smatch match;
    const std::regex pattern(
        R"(\$\s*([0-9][0-9,]*(?:\.[0-9]+)?)|\b([0-9][0-9,]*(?:\.[0-9]+)?)\s*(?:usd|dollars?)\b)",
        kIcase);
    if (!std::regex_search(text, match, pattern)) {
        return {};
    }
    const std::string raw = match[1].matched ? match[1].str() : match[2].str();
    Amount amount{true, false, 0};
    std::string digits;
    for (char c : raw) {
        if (c == '.') {
            return amount;  // not whole dollars
        }
        if (c != ',') {
            digits += c;
        }
    }
    if (digits.size() > 12) {
        return amount;
    }
    amount.whole = true;
    amount.usd = std::stoll(digits);
    return amount;
}

bool is_increase_request(const std::string& question) {
    return contains(question, R"(\b(increase|raise)\b)") && contains(question, R"(\bbudget)");
}

struct Plan {
    std::vector<ToolRequest> calls;
    std::vector<std::string> notes;  ///< questions back to the user for missing details
};

Plan make_plan(const std::string& question) {
    Plan plan;
    const std::optional<std::string> team = find_team(question);
    Json team_args = Json::object();
    if (team) {
        team_args["team_id"] = *team;
    }
    if (contains(question, R"(over budget|exceed|budget status)")) {
        plan.calls.push_back({"budget_status", team_args});
    }
    if (contains(question, R"(spike|anomal|why did)")) {
        plan.calls.push_back({"detect_spend_anomalies", team_args});
    }
    if (contains(question, R"(\bsave|saving|cheaper|optimi)")) {
        plan.calls.push_back({"recommend_savings", team_args});
    }
    if (contains(question, R"(\bpric(e|ing))")) {
        if (const auto model = find_model(question)) {
            plan.calls.push_back({"explain_model_pricing", Json{{"model_id", *model}}});
        } else {
            plan.notes.push_back(
                "For pricing, please name a model id, for example the ones shown by 'Show the "
                "spend breakdown by model'.");
        }
    }
    if (contains(question, R"(rate.?limit|burst|throttl)")) {
        if (team) {
            plan.calls.push_back(
                {"simulate_rate_limit",
                 Json{{"team_id", *team},
                      {"requests", find_int(question, R"(([0-9][0-9,]*)\s*requests)").value_or(1000)},
                      {"workers", find_int(question, R"(([0-9]+)\s*(?:workers|threads))").value_or(8)}}});
        } else {
            plan.notes.push_back(
                "For a rate-limit simulation, please name the team, e.g. 'Simulate a burst of "
                "1000 requests for TEAM-01'.");
        }
    }
    if (plan.calls.empty() && plan.notes.empty()) {
        if (contains(question, R"(which teams)")) {
            plan.calls.push_back({"budget_status", team_args});
        } else if (contains(question, R"(spend|cost|breakdown)")) {
            Json args = {{"group_by", contains(question, R"(\bmodels?\b)")  ? "model"
                                      : contains(question, R"(\bapps?\b)") ? "app"
                                                                           : "team"}};
            if (const auto top = find_int(question, R"(\btop\s+([0-9]+))")) {
                args["top"] = *top;
            }
            plan.calls.push_back({"spend_summary", args});
        }
    }
    return plan;
}

// ----- answer templates ----------------------------------------------------------------------

std::string str(const Json& json, const char* key) { return json.at(key).get<std::string>(); }

std::string one_decimal(double value) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(1) << value;
    return out.str();
}

std::string join(const std::vector<std::string>& parts, const std::string& separator) {
    std::string out;
    for (const std::string& part : parts) {
        out += (out.empty() ? "" : separator) + part;
    }
    return out;
}

std::string status_label(const std::string& status) {
    if (status == "over_budget") return "OVER BUDGET";
    if (status == "projected_over") return "projected to go over";
    if (status == "warning") return "warning, forecast close to the budget";
    return "on track";
}

std::string budget_line(const Json& team, int days_remaining) {
    std::string line = "- " + str(team, "team_id") + " " + str(team, "name") + ": " +
                       status_label(str(team, "status")) + ". Spent " + str(team, "mtd_usd") +
                       " of " + str(team, "budget_usd") + " USD; projected month-end " +
                       str(team, "projected_usd") + " USD (" +
                       one_decimal(team.at("projected_pct_of_budget").get<double>()) +
                       "% of budget); ";
    const Json& days = team.at("days_until_exhausted");
    if (days.is_null()) {
        line += "no spend in the last 7 days.";
    } else if (days.get<int>() == 0) {
        line += "the budget is already used up.";
    } else if (days.get<int>() > days_remaining) {
        line += "at the current pace the budget lasts beyond the end of the month.";
    } else {
        line += "at the current pace the budget runs out on " + str(team, "exhaustion_date") +
                ".";
    }
    return line;
}

std::string budget_answer(const Json& out) {
    const Json& teams = out.at("teams");
    std::string text = "Budget forecast as of " + str(out, "as_of") + " (usage through " +
                       str(out, "last_usage_date") + ", " +
                       std::to_string(out.at("days_remaining").get<int>()) +
                       " days left in the month):";
    if (teams.size() > 1) {
        const std::vector<std::pair<std::string, std::string>> groups = {
            {"over_budget", "Already over budget"},
            {"projected_over", "Projected to go over by month end"},
            {"warning", "Close to the budget"},
            {"ok", "On track"}};
        for (const auto& [status, label] : groups) {
            std::vector<std::string> names;
            for (const Json& team : teams) {
                if (str(team, "status") == status) {
                    names.push_back(str(team, "team_id") + " " + str(team, "name"));
                }
            }
            if (!names.empty()) {
                text += "\n" + label + ": " + join(names, ", ") + ".";
            }
        }
    }
    for (const Json& team : teams) {
        text += "\n" + budget_line(team, out.at("days_remaining").get<int>());
    }
    text += "\nForecast = month-to-date spend + 7-day average daily spend x remaining days; it is "
            "a projection, not a certainty.";
    return text;
}

std::string anomaly_answer(const Json& out) {
    const Json& items = out.at("anomalies");
    if (items.empty()) {
        return "No spend anomalies found for " + str(out, "scope") + " (" + str(out, "method") +
               ").";
    }
    std::string text = "Spend anomalies for " + str(out, "scope") + " (" + str(out, "method") +
                       "):";
    bool output_driven = false;
    for (const Json& item : items) {
        const std::string score = item.at("robust_z").is_null()
                                      ? "MAD 0, above 2 x median"
                                      : "z = " + one_decimal(item.at("robust_z").get<double>());
        text += "\n- " + str(item, "team_id") + " on " + str(item, "date") + ": " +
                str(item, "spend_usd") + " USD vs a median of " +
                str(item, "baseline_median_usd") + " USD (" + score + "). Driver: " +
                str(item, "driver_app_id") + " " + str(item, "driver_app_name") + ", " +
                str(item, "driver_token_type") + " tokens (+" + str(item, "driver_increase_usd") +
                " USD).";
        output_driven = output_driven || str(item, "driver_token_type") == "output";
    }
    if (output_driven) {
        text += "\nA sudden jump in output tokens in one app often means a retry loop or runaway "
                "generation; check that app's logs.";
    }
    return text;
}

std::string savings_answer(const Json& out) {
    std::string text = "Savings estimates for " + str(out, "scope") + ":";
    for (const Json& r : out.at("routing")) {
        text += "\n- Route " + str(r, "app_id") + " " + str(r, "app_name") + " from " +
                str(r, "current_model") + " to " + str(r, "suggested_model") + " (tier " +
                std::to_string(r.at("suggested_model_tier").get<int>()) + ", app needs tier " +
                std::to_string(r.at("min_quality_tier").get<int>()) + "): about " +
                str(r, "mtd_savings_usd") + " USD so far this month, about " +
                str(r, "projected_monthly_savings_usd") + " USD per month.";
    }
    for (const Json& c : out.at("caching")) {
        text += "\n- Cache more of " + str(c, "app_id") + " " + str(c, "app_name") +
                "'s prompts (cached share " +
                one_decimal(c.at("cached_share_pct").get<double>()) + "% -> " +
                one_decimal(c.at("target_cached_share_pct").get<double>()) + "%): about " +
                str(c, "mtd_savings_usd") + " USD so far this month, about " +
                str(c, "projected_monthly_savings_usd") + " USD per month.";
    }
    for (const Json& a : out.at("already_cheapest_model")) {
        text += "\n- " + str(a, "app_id") + " " + str(a, "app_name") + " already uses " +
                str(a, "model_id") + ", the cheapest model that meets its required quality tier " +
                std::to_string(a.at("min_quality_tier").get<int>()) +
                "; no routing change recommended.";
    }
    if (out.at("routing").empty() && out.at("caching").empty()) {
        text += "\nNo routing or caching savings found.";
    } else if (!out.at("routing").empty() && !out.at("caching").empty()) {
        text += "\n" + str(out, "note");
    }
    text += "\n" + str(out, "disclaimer");
    return text;
}

std::string pricing_answer(const Json& out) {
    std::vector<std::string> apps;
    for (const Json& app : out.at("used_by_apps")) {
        apps.push_back(app.get<std::string>());
    }
    return str(out, "model_id") + " (" + str(out, "provider") + ", quality tier " +
           std::to_string(out.at("quality_tier").get<int>()) + ", context window " +
           std::to_string(out.at("context_window").get<std::int64_t>()) +
           " tokens) costs, per 1M tokens: input " + str(out, "input_usd_per_1m") +
           " USD, cached input " + str(out, "cached_input_usd_per_1m") + " USD, output " +
           str(out, "output_usd_per_1m") + " USD.\nExample: " + str(out, "example") + " = " +
           str(out, "example_cost_usd") + " USD.\nUsed by: " +
           (apps.empty() ? std::string("no app") : join(apps, ", ")) +
           "; month-to-date spend " + str(out, "mtd_spend_usd") + " USD.";
}

std::string rate_answer(const Json& out) {
    std::ostringstream refill;
    refill << std::fixed << std::setprecision(2) << out.at("refill_per_second").get<double>();
    std::string text =
        "Rate limit for " + str(out, "team_id") + " (" +
        std::to_string(out.at("rate_limit_rpm").get<int>()) + " requests per minute): a burst of " +
        std::to_string(out.at("requests").get<int>()) + " requests from " +
        std::to_string(out.at("workers").get<int>()) + " threads -> " +
        std::to_string(out.at("admitted").get<int>()) + " admitted, " +
        std::to_string(out.at("throttled").get<int>()) + " throttled. The bucket refills at " +
        refill.str() + " requests per second";
    if (out.at("throttled").get<int>() > 0) {
        text += ", so the throttled requests need about " +
                std::to_string(out.at("seconds_to_refill_throttled").get<int>()) +
                " more seconds";
    }
    return text + ".\nAssumption: " + str(out, "assumption");
}

std::string spend_answer(const Json& out) {
    std::string text = "Month-to-date spend by " + str(out, "group_by") + " (" +
                       str(out, "period_from") + " to " + str(out, "period_to") +
                       "): total " + str(out, "total_usd") + " USD.";
    for (const Json& group : out.at("top")) {
        text += "\n- " + str(group, "id") + " " + str(group, "name") + ": " +
                str(group, "spend_usd") + " USD (" +
                one_decimal(group.at("share_pct").get<double>()) + "%)";
    }
    if (out.at("top").size() < out.at("groups_total").get<std::size_t>()) {
        text += "\n- all others: " + str(out, "others_usd") + " USD";
    }
    return text;
}

std::string increase_answer(const Observation& obs) {
    const std::string team = obs.arguments.at("team_id").get<std::string>();
    const std::string amount = std::to_string(obs.arguments.at("amount_usd").get<std::int64_t>());
    if (obs.status == "rejected") {
        return "The budget increase request for " + team + " (+" + amount +
               " USD) was NOT submitted: it needs human approval. Run again with --approve, or "
               "answer 'y' at the prompt, to submit it.";
    }
    const Json& out = obs.output;
    return "Budget increase request submitted for finance review: " + team + " +" + amount +
           " USD (" + std::to_string(out.at("current_budget_usd").get<std::int64_t>()) + " -> " +
           std::to_string(out.at("new_budget_usd").get<std::int64_t>()) +
           " USD). Saved to " + str(out, "saved_to") + ".";
}

std::string error_text(const Observation& obs) {
    const std::string message =
        obs.output.is_string() ? obs.output.get<std::string>() : obs.output.dump();
    if (obs.tool == "request_budget_increase") {
        return "The budget increase request was NOT submitted: " + message;
    }
    return obs.tool + " failed: " + message;
}

std::string section(const Observation& obs) {
    if (obs.tool == "request_budget_increase" && obs.status != "error") {
        return increase_answer(obs);
    }
    if (obs.status != "ok") {
        return error_text(obs);
    }
    if (obs.tool == "budget_status") return budget_answer(obs.output);
    if (obs.tool == "detect_spend_anomalies") return anomaly_answer(obs.output);
    if (obs.tool == "recommend_savings") return savings_answer(obs.output);
    if (obs.tool == "explain_model_pricing") return pricing_answer(obs.output);
    if (obs.tool == "simulate_rate_limit") return rate_answer(obs.output);
    if (obs.tool == "spend_summary") return spend_answer(obs.output);
    return obs.tool + " returned: " + obs.output.dump();
}

std::string compose(const std::vector<Observation>& history,
                    const std::vector<std::string>& notes) {
    std::vector<std::string> parts;
    for (const Observation& obs : history) {
        parts.push_back(section(obs));
    }
    for (const std::string& note : notes) {
        parts.push_back(note);
    }
    return join(parts, "\n\n");
}

/// Justification for the finance team, built only from the budget_status output.
std::string justification(const Json& budget_output) {
    const Json& team = budget_output.at("teams").at(0);
    return "Forecast as of " + str(budget_output, "as_of") + ": projected month-end spend " +
           str(team, "projected_usd") + " USD vs budget " + str(team, "budget_usd") + " USD (" +
           one_decimal(team.at("projected_pct_of_budget").get<double>()) +
           "% of budget, status " + str(team, "status") + ").";
}

std::variant<ToolRequest, std::string> increase_step(const std::string& question,
                                                     const std::vector<Observation>& history) {
    const std::optional<std::string> team = find_team(question);
    const Amount amount = find_amount(question);
    if (!team) {
        return std::string(
            "Please name the team and the amount in whole US dollars, for example: 'Increase "
            "the budget for TEAM-03 by 1500 USD.'");
    }
    if (!amount.found) {
        return "How much should the budget of " + *team +
               " increase? Please give a whole number of US dollars, e.g. '1500 USD'.";
    }
    if (!amount.whole) {
        return std::string("Please give the increase as a whole number of US dollars.");
    }
    if (history.empty()) {
        return ToolRequest{"budget_status", Json{{"team_id", *team}}};
    }
    if (history.size() == 1 && history[0].status == "ok") {
        return ToolRequest{"request_budget_increase",
                           Json{{"team_id", *team},
                                {"amount_usd", amount.usd},
                                {"justification", justification(history[0].output)}}};
    }
    return compose(history, {});
}

}  // namespace

std::vector<ToolRequest> plan_tools(const std::string& question) {
    return make_plan(question).calls;
}

std::string help_text() {
    return "I answer questions about Acme Corp's LLM spend. Try: 'Which teams will go over "
           "budget this month?', 'Why did TEAM-01's spend spike?', 'How can TEAM-02 save "
           "money?', 'Show the spend breakdown by model', 'Explain the pricing of <model id>', "
           "'Simulate a burst of 1000 requests for TEAM-01', or 'Increase the budget for TEAM-03 "
           "by 1500 USD'.";
}

std::variant<ToolRequest, std::string> OfflinePlanner::next_step(
    const std::string& question, const std::vector<Observation>& history) const {
    if (is_increase_request(question)) {
        return increase_step(question, history);
    }
    const Plan plan = make_plan(question);
    if (plan.calls.empty() && plan.notes.empty()) {
        return help_text();
    }
    if (history.size() < plan.calls.size()) {
        return plan.calls[history.size()];
    }
    return compose(history, plan.notes);
}

}  // namespace tokenomics
