// tools.cpp - schemas and handlers of the seven tools (see tools.hpp).
#include "tokenomics/tools.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "agent/json.hpp"
#include "tokenomics/anomalies.hpp"
#include "tokenomics/money.hpp"
#include "tokenomics/rate_limiter.hpp"
#include "tokenomics/savings.hpp"
#include "tokenomics/spend.hpp"

namespace tokenomics {
namespace {

using agentcore::Json;
using agentcore::Tool;
using agentcore::ToolError;

constexpr const char* kTeamIdSchema =
    R"({"type": "string", "pattern": "^TEAM-\\d{2}$", "description": "Team id, e.g. TEAM-03."})";

// ----- small helpers -------------------------------------------------------------------------

/// The string argument `key`, or "" when it was not given.
std::string optional_string(const Json& args, const char* key) {
    const auto found = args.find(key);
    return found != args.end() && found->is_string() ? found->get<std::string>() : std::string{};
}

/// The integer argument `key`, or `fallback` when it was not given.
int optional_int(const Json& args, const char* key, int fallback) {
    const auto found = args.find(key);
    return found != args.end() && found->is_number_integer() ? found->get<int>() : fallback;
}

/// Basis points as a percentage with two decimals for JSON output (1234 -> 12.34).
double pct(std::int64_t bp) { return static_cast<double>(bp) / 100.0; }

/// A price in micro-USD per 1M tokens as text with 2 to 6 decimals ("0.15", "0.125").
std::string format_price(std::int64_t micro) {
    std::ostringstream fraction;
    fraction << std::setw(6) << std::setfill('0') << micro % kMicroPerUsd;
    std::string digits = fraction.str();
    while (digits.size() > 2 && digits.back() == '0') {
        digits.pop_back();
    }
    return std::to_string(micro / kMicroPerUsd) + "." + digits;
}

Date last_usage_date(const Store& store) {
    return std::chrono::sys_days(store.config.month_start) +
           std::chrono::days(store.days_elapsed() - 1);
}

/// Current UTC time as "YYYY-MM-DDTHH:MM:SSZ". Used ONLY for the audit timestamp of an approved
/// request; no business rule reads the real clock.
std::string utc_timestamp() {
    using namespace std::chrono;
    const auto now = floor<seconds>(system_clock::now());
    const auto today = floor<days>(now);
    const hh_mm_ss time{now - today};
    std::ostringstream out;
    out << agentcore::to_string(year_month_day{today}) << 'T' << std::setfill('0')
        << std::setw(2) << time.hours().count() << ':' << std::setw(2) << time.minutes().count()
        << ':' << std::setw(2) << time.seconds().count() << 'Z';
    return out.str();
}

Json forecast_json(const Store& store, const Team& team, const BudgetForecast& forecast) {
    Json json = {{"team_id", team.team_id},
                 {"name", team.name},
                 {"cost_center", team.cost_center},
                 {"budget_usd", format_usd(forecast.budget_micro)},
                 {"mtd_usd", format_usd(forecast.mtd_micro)},
                 {"trailing_avg_daily_usd", format_usd(forecast.trailing_avg_micro)},
                 {"projected_usd", format_usd(forecast.projected_micro)},
                 {"projected_pct_of_budget", pct(forecast.projected_bp)},
                 {"status", std::string(to_string(forecast.status))},
                 {"days_until_exhausted", nullptr},
                 {"exhaustion_date", nullptr}};
    if (forecast.days_until_exhausted) {
        json["days_until_exhausted"] = *forecast.days_until_exhausted;
        const Date date = std::chrono::sys_days(last_usage_date(store)) +
                          std::chrono::days(*forecast.days_until_exhausted);
        json["exhaustion_date"] = agentcore::to_string(date);
    }
    return json;
}

// ----- handlers ------------------------------------------------------------------------------

Json spend_summary(const Store& store, const Json& args) {
    const std::string group_name = optional_string(args, "group_by").empty()
                                       ? std::string("team")
                                       : optional_string(args, "group_by");
    const GroupBy group_by = group_name == "app"     ? GroupBy::app
                             : group_name == "model" ? GroupBy::model
                                                     : GroupBy::team;
    const std::vector<SpendGroup> groups = spend_by(store, group_by);
    std::int64_t total = 0;
    for (const SpendGroup& group : groups) {
        total += group.spend_micro;
    }
    const auto top = top_consumers(groups, static_cast<std::size_t>(optional_int(args, "top", 6)));
    Json rows = Json::array();
    std::int64_t shown = 0;
    for (const SpendGroup& group : top) {
        rows.push_back({{"id", group.id},
                        {"name", group.name},
                        {"spend_usd", format_usd(group.spend_micro)},
                        {"share_pct", pct(group.share_bp)}});
        shown += group.spend_micro;
    }
    return {{"period_from", agentcore::to_string(store.config.month_start)},
            {"period_to", agentcore::to_string(last_usage_date(store))},
            {"group_by", group_name},
            {"total_usd", format_usd(total)},
            {"groups_total", groups.size()},
            {"top", rows},
            {"others_usd", format_usd(total - shown)}};
}

Json budget_status(const Store& store, const Json& args) {
    const std::string team_id = optional_string(args, "team_id");
    std::vector<std::pair<const Team*, BudgetForecast>> forecasts;
    if (team_id.empty()) {
        for (const auto& [id, team] : store.teams) {
            forecasts.emplace_back(&team, forecast_team(store, id));
        }
    } else {
        const Team& team = store.team(team_id);  // ToolError for an unknown id
        forecasts.emplace_back(&team, forecast_team(store, team_id));
    }
    // Most serious first: status, then how far over the budget the forecast is.
    std::stable_sort(forecasts.begin(), forecasts.end(), [](const auto& a, const auto& b) {
        if (a.second.status != b.second.status) {
            return a.second.status < b.second.status;
        }
        return a.second.projected_bp > b.second.projected_bp;
    });
    Json teams = Json::array();
    for (const auto& [team, forecast] : forecasts) {
        teams.push_back(forecast_json(store, *team, forecast));
    }
    return {{"as_of", agentcore::to_string(store.config.as_of)},
            {"last_usage_date", agentcore::to_string(last_usage_date(store))},
            {"days_elapsed", store.days_elapsed()},
            {"days_remaining", store.config.days_in_month - store.days_elapsed()},
            {"method", "projected = month-to-date spend + 7-day average daily spend x days "
                       "remaining"},
            {"teams", teams}};
}

Json detect_spend_anomalies(const Store& store, const Json& args) {
    const std::string team_id = optional_string(args, "team_id");
    Json items = Json::array();
    for (const Anomaly& anomaly : detect_anomalies(store, team_id)) {
        Json item = {{"team_id", anomaly.team_id},
                     {"date", agentcore::to_string(anomaly.date)},
                     {"spend_usd", format_usd(anomaly.spend_micro)},
                     {"baseline_median_usd", format_usd(anomaly.baseline_median_micro)},
                     {"robust_z", nullptr},
                     {"rule", "robust z > threshold"},
                     {"driver_app_id", anomaly.driver_app_id},
                     {"driver_app_name", store.app(anomaly.driver_app_id).name},
                     {"driver_token_type", anomaly.driver_token_type},
                     {"driver_increase_usd", format_usd(anomaly.driver_increase_micro)}};
        if (anomaly.score.z) {
            item["robust_z"] = std::round(*anomaly.score.z * 10.0) / 10.0;
        } else {
            item["rule"] = "MAD is 0, so the fallback rule applies: spend > 2 x median";
        }
        items.push_back(std::move(item));
    }
    std::ostringstream method;
    method << "robust z = 0.6745 x (spend - median) / MAD over the previous "
           << store.config.anomaly_window_days << " days; flagged when z > "
           << store.config.anomaly_robust_z;
    return {{"scope", team_id.empty() ? std::string("all teams") : team_id},
            {"method", method.str()},
            {"anomalies", items}};
}

Json recommend_savings_tool(const Store& store, const Json& args) {
    const std::string team_id = optional_string(args, "team_id");
    const SavingsReport report = recommend_savings(store, team_id);
    Json routing = Json::array();
    std::int64_t routing_total = 0;
    for (const RoutingSaving& r : report.routing) {
        routing.push_back({{"app_id", r.app_id},
                           {"app_name", store.app(r.app_id).name},
                           {"team_id", r.team_id},
                           {"current_model", r.current_model},
                           {"suggested_model", r.suggested_model},
                           {"min_quality_tier", r.min_quality_tier},
                           {"suggested_model_tier", r.suggested_tier},
                           {"mtd_cost_usd", format_usd(r.current_cost_micro)},
                           {"mtd_cost_on_suggested_usd", format_usd(r.suggested_cost_micro)},
                           {"mtd_savings_usd", format_usd(r.savings_micro)},
                           {"projected_monthly_savings_usd", format_usd(r.monthly_savings_micro)}});
        routing_total += r.monthly_savings_micro;
    }
    Json caching = Json::array();
    std::int64_t caching_total = 0;
    for (const CachingSaving& c : report.caching) {
        caching.push_back({{"app_id", c.app_id},
                           {"app_name", store.app(c.app_id).name},
                           {"team_id", c.team_id},
                           {"model_id", c.model_id},
                           {"cached_share_pct", pct(c.cached_share_bp)},
                           {"target_cached_share_pct", pct(c.target_bp)},
                           {"mtd_savings_usd", format_usd(c.savings_micro)},
                           {"projected_monthly_savings_usd", format_usd(c.monthly_savings_micro)}});
        caching_total += c.monthly_savings_micro;
    }
    Json already = Json::array();
    for (const std::string& app_id : report.already_cheapest) {
        const App& app = store.app(app_id);
        already.push_back(
            {{"app_id", app_id}, {"app_name", app.name}, {"model_id", app.model_id},
             {"min_quality_tier", app.min_quality_tier}});
    }
    return {{"scope", team_id.empty() ? std::string("all teams") : team_id},
            {"disclaimer", std::string(kSavingsDisclaimer)},
            {"routing", routing},
            {"caching", caching},
            {"already_cheapest_model", already},
            {"routing_monthly_total_usd", format_usd(routing_total)},
            {"caching_monthly_total_usd", format_usd(caching_total)},
            {"note", "Routing and caching estimates for the same app are not additive."}};
}

Json explain_model_pricing(const Store& store, const Json& args) {
    const Model& model = store.model(args.at("model_id").get<std::string>());
    // A worked example makes the per-1M prices concrete: 1,000 requests with 2,000 input
    // tokens (none cached) and 500 output tokens each.
    const std::int64_t example = row_cost_micro(model, {2'000'000, 0, 500'000});
    Json apps = Json::array();
    for (const auto& [id, app] : store.apps) {
        if (app.model_id == model.model_id) {
            apps.push_back(id);
        }
    }
    std::int64_t mtd = 0;
    for (const SpendGroup& group : spend_by(store, GroupBy::model)) {
        if (group.id == model.model_id) {
            mtd = group.spend_micro;
        }
    }
    return {{"model_id", model.model_id},
            {"provider", model.provider},
            {"quality_tier", model.quality_tier},
            {"context_window", model.context_window},
            {"input_usd_per_1m", format_price(model.input_micro_per_1m)},
            {"cached_input_usd_per_1m", format_price(model.cached_input_micro_per_1m)},
            {"output_usd_per_1m", format_price(model.output_micro_per_1m)},
            {"example", "1000 requests x (2000 input + 500 output tokens)"},
            {"example_cost_usd", format_usd(example)},
            {"used_by_apps", apps},
            {"mtd_spend_usd", format_usd(mtd)}};
}

Json simulate_rate_limit(const Store& store, const Json& args) {
    const Team& team = store.team(args.at("team_id").get<std::string>());
    const BurstResult result =
        simulate_burst(team, args.at("requests").get<int>(), args.at("workers").get<int>());
    // Time for the refill to let the throttled requests through, rounded up to whole seconds.
    const int refill_seconds =
        static_cast<int>(std::ceil(result.throttled / result.refill_per_second));
    return {{"team_id", team.team_id},
            {"rate_limit_rpm", team.rate_limit_rpm},
            {"bucket_capacity", result.capacity},
            {"refill_per_second", std::round(result.refill_per_second * 100.0) / 100.0},
            {"requests", result.requests},
            {"workers", result.workers},
            {"admitted", result.admitted},
            {"throttled", result.throttled},
            {"seconds_to_refill_throttled", refill_seconds},
            {"assumption", "All requests arrive in the same instant (frozen clock), so at most "
                           "the bucket capacity is admitted; the bucket refills at rpm / 60 "
                           "tokens per second."}};
}

Json request_budget_increase(const Store& store, const std::filesystem::path& outbox,
                             const Json& args) {
    // Re-check everything at execution time: the approval happened before this code runs, and
    // the model's arguments are not trusted beyond the schema.
    const Team& team = store.team(args.at("team_id").get<std::string>());
    const auto amount = args.at("amount_usd").get<std::int64_t>();
    const int max_bp = store.config.max_increase_bp;
    // amount / budget > max_ratio, cross-multiplied to stay in integers.
    if (amount * 10'000 > team.monthly_budget_usd * max_bp) {
        throw ToolError("Requested increase of " + std::to_string(amount) + " USD is more than " +
                        std::to_string(max_bp / 100) + "% of " + team.team_id +
                        "'s current budget of " + std::to_string(team.monthly_budget_usd) +
                        " USD; this needs a finance committee review.");
    }
    const BudgetForecast forecast = forecast_team(store, team.team_id);
    const Json record = {{"request_type", "budget_increase"},
                         {"organization", store.config.organization},
                         {"team_id", team.team_id},
                         {"team_name", team.name},
                         {"cost_center", team.cost_center},
                         {"current_budget_usd", team.monthly_budget_usd},
                         {"requested_increase_usd", amount},
                         {"new_budget_usd", team.monthly_budget_usd + amount},
                         {"justification", args.at("justification")},
                         {"evidence", forecast_json(store, team, forecast)},
                         {"status", "submitted_for_finance_review"},
                         {"requested_at", utc_timestamp()}};
    std::error_code error;
    std::filesystem::create_directories(outbox, error);
    const std::filesystem::path path = outbox / ("budget-request-" + team.team_id + ".json");
    std::ofstream file(path, std::ios::binary);  // RAII: closed when `file` goes out of scope
    file << record.dump(2) << '\n';
    if (error || !file) {
        throw ToolError("Could not write the request file to the outbox folder.");
    }
    Json result = record;
    result["saved_to"] = path.generic_string();
    return result;
}

Tool make_tool(std::string name, std::string description, const char* schema,
               std::function<Json(const Json&)> handler, bool requires_approval = false) {
    return Tool{std::move(name), std::move(description), Json::parse(schema), std::move(handler),
                requires_approval};
}

/// Schema with one optional team_id property.
std::string optional_team_schema() {
    return std::string(R"({"type": "object", "properties": {"team_id": )") + kTeamIdSchema +
           R"(}, "required": [], "additionalProperties": false})";
}

}  // namespace

std::vector<Tool> build_tools(const Store& store, std::filesystem::path outbox) {
    const std::string team_only = optional_team_schema();
    const std::string rate_schema =
        std::string(R"({"type": "object", "properties": {"team_id": )") + kTeamIdSchema + R"(,
        "requests": {"type": "integer", "minimum": 1, "maximum": 100000},
        "workers": {"type": "integer", "minimum": 1, "maximum": 16}},
        "required": ["team_id", "requests", "workers"], "additionalProperties": false})";
    const std::string increase_schema =
        std::string(R"({"type": "object", "properties": {"team_id": )") + kTeamIdSchema + R"(,
        "amount_usd": {"type": "integer", "minimum": 1, "maximum": 1000000000,
                       "description": "Whole US dollars to add to the monthly budget."},
        "justification": {"type": "string", "minLength": 10, "maxLength": 300}},
        "required": ["team_id", "amount_usd", "justification"],
        "additionalProperties": false})";

    // The lambdas capture `store` by reference (read-only, owned by the caller) and `outbox` by
    // value, so the tools never dangle on a temporary path.
    const Store* data = &store;
    return {
        make_tool("spend_summary",
                  "Month-to-date LLM spend grouped by team, app or model, biggest first, with "
                  "shares of the total.",
                  R"({"type": "object", "properties": {
                      "group_by": {"type": "string", "enum": ["team", "app", "model"]},
                      "top": {"type": "integer", "minimum": 1, "maximum": 20}},
                      "required": [], "additionalProperties": false})",
                  [data](const Json& args) { return spend_summary(*data, args); }),
        make_tool("budget_status",
                  "Budget forecast per team (or one team): month-to-date spend, 7-day average, "
                  "projected month-end spend, status and days until the budget runs out.",
                  team_only.c_str(),
                  [data](const Json& args) { return budget_status(*data, args); }),
        make_tool("detect_spend_anomalies",
                  "Find days with unusually high spend (robust z-score against the previous 7 "
                  "days) and the app and token type that caused them.",
                  team_only.c_str(),
                  [data](const Json& args) { return detect_spend_anomalies(*data, args); }),
        make_tool("recommend_savings",
                  "Estimated savings from routing apps to the cheapest model that meets their "
                  "quality tier, and from more prompt caching. Estimates, not guarantees.",
                  team_only.c_str(),
                  [data](const Json& args) { return recommend_savings_tool(*data, args); }),
        make_tool("explain_model_pricing",
                  "Prices of one model per 1M tokens (input, cached input, output), its quality "
                  "tier, a worked cost example and the apps that use it.",
                  R"({"type": "object", "properties": {
                      "model_id": {"type": "string", "pattern": "^[a-z0-9][a-z0-9-]{0,39}$"}},
                      "required": ["model_id"], "additionalProperties": false})",
                  [data](const Json& args) { return explain_model_pricing(*data, args); }),
        make_tool("simulate_rate_limit",
                  "Simulate a burst of requests from several threads against a team's "
                  "token-bucket rate limit and report how many are admitted.",
                  rate_schema.c_str(),
                  [data](const Json& args) { return simulate_rate_limit(*data, args); }),
        make_tool("request_budget_increase",
                  "Submit a monthly budget increase request for a team (at most 50% of the "
                  "current budget). Writes a request file. Needs human approval.",
                  increase_schema.c_str(),
                  [data, outbox = std::move(outbox)](const Json& args) {
                      return request_budget_increase(*data, outbox, args);
                  },
                  /*requires_approval=*/true),
    };
}

}  // namespace tokenomics
