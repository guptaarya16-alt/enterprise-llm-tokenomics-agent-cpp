// data.cpp - CSV/JSON loading with row-level validation (see data.hpp).
#include "tokenomics/data.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
#include <stdexcept>
#include <utility>

#include "agent/csv.hpp"
#include "agent/json.hpp"
#include "agent/tool.hpp"
#include "tokenomics/money.hpp"

namespace tokenomics {
namespace {

using agentcore::CsvTable;
using agentcore::Json;
using agentcore::parse_int;

/// Look up `id` in `items`; unknown ids become a ToolError that lists the valid ids, so the
/// model (or the user) can correct the request.
template <typename Map>
const typename Map::mapped_type& find_or_throw(const Map& items, std::string_view id,
                                               const std::string& kind) {
    const auto found = items.find(id);
    if (found != items.end()) {
        return found->second;
    }
    std::string known;
    for (const auto& [key, value] : items) {
        known += (known.empty() ? "" : ", ") + key;
    }
    throw agentcore::ToolError("Unknown " + kind + " " + std::string(id) + ". Known " + kind +
                               "s: " + known + ".");
}

/// Context string for error messages: "models.csv line 4, column quality_tier".
std::string where(const std::string& file, const CsvTable& table, std::size_t row,
                  std::string_view column) {
    return file + " line " + std::to_string(table.line_numbers[row]) + ", column " +
           std::string(column);
}

/// Insert into an id-keyed map, rejecting a duplicate id.
template <typename Map, typename Value>
void insert_unique(Map& items, const std::string& id, Value value, const std::string& context) {
    if (!items.emplace(id, std::move(value)).second) {
        throw std::runtime_error(context + ": duplicate id '" + id + "'");
    }
}

/// Read a ratio such as 0.90 and convert it to basis points (9000). Config values are not money,
/// so a double is fine here; everything after this point uses the integer.
int ratio_bp(const Json& json, const char* key) {
    const double value = json.at(key).get<double>();
    if (!(value > 0.0 && value <= 1.0)) {
        throw std::runtime_error(std::string("tokenomics.json: ") + key + " must be in (0, 1]");
    }
    return static_cast<int>(std::llround(value * 10'000));
}

Config load_config(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("tokenomics.json: cannot open file");
    }
    try {
        const Json json = Json::parse(file);
        Config config;
        config.organization = json.at("organization").get<std::string>();
        config.as_of = agentcore::parse_date(json.at("as_of").get<std::string>());
        config.month_start = agentcore::parse_date(json.at("month_start").get<std::string>());
        config.days_in_month = json.at("days_in_month").get<int>();
        config.anomaly_window_days = json.at("anomaly_window_days").get<int>();
        config.anomaly_robust_z = json.at("anomaly_robust_z").get<double>();
        config.budget_warning_bp = ratio_bp(json, "budget_warning_ratio");
        config.max_increase_bp = ratio_bp(json, "max_increase_ratio");
        config.target_cache_bp = ratio_bp(json, "target_cache_ratio");
        if (config.days_in_month < 28 || config.days_in_month > 31 ||
            config.anomaly_window_days < 3 || config.anomaly_robust_z <= 0.0) {
            throw std::runtime_error("tokenomics.json: a setting is out of range");
        }
        return config;
    } catch (const Json::exception& error) {
        // nlohmann messages name the missing key or the wrong type; keep them, add the file.
        throw std::runtime_error(std::string("tokenomics.json: ") + error.what());
    }
}

int parse_tier(std::string_view text, const std::string& context) {
    const std::int64_t tier = parse_int(text, context);
    if (tier < 1 || tier > 3) {
        throw std::invalid_argument(context + ": quality tier must be 1, 2 or 3");
    }
    return static_cast<int>(tier);
}

std::int64_t parse_non_negative(std::string_view text, const std::string& context) {
    const std::int64_t value = parse_int(text, context);
    if (value < 0 || value > kMaxTokensPerRow) {
        throw std::invalid_argument(context + ": must be between 0 and " +
                                    std::to_string(kMaxTokensPerRow));
    }
    return value;
}

void load_models(const std::filesystem::path& dir, Store& store) {
    const std::string file = "models.csv";
    const CsvTable table = agentcore::read_csv(dir / file);
    for (std::size_t r = 0; r < table.rows.size(); ++r) {
        const auto& row = table.rows[r];
        auto cell = [&](std::string_view column) { return row[table.column(column)]; };
        Model model;
        model.model_id = cell("model_id");
        model.provider = cell("provider");
        for (auto [column, target] :
             {std::pair{"input_usd_per_1m", &model.input_micro_per_1m},
              std::pair{"cached_input_usd_per_1m", &model.cached_input_micro_per_1m},
              std::pair{"output_usd_per_1m", &model.output_micro_per_1m}}) {
            *target = parse_price_micro(cell(column), where(file, table, r, column));
        }
        model.quality_tier = parse_tier(cell("quality_tier"), where(file, table, r, "quality_tier"));
        model.context_window =
            parse_int(cell("context_window"), where(file, table, r, "context_window"));
        insert_unique(store.models, model.model_id, model, where(file, table, r, "model_id"));
    }
}

void load_teams(const std::filesystem::path& dir, Store& store) {
    const std::string file = "teams.csv";
    const CsvTable table = agentcore::read_csv(dir / file);
    for (std::size_t r = 0; r < table.rows.size(); ++r) {
        const auto& row = table.rows[r];
        auto cell = [&](std::string_view column) { return row[table.column(column)]; };
        Team team;
        team.team_id = cell("team_id");
        team.name = cell("name");
        team.cost_center = cell("cost_center");
        team.monthly_budget_usd =
            parse_int(cell("monthly_budget_usd"), where(file, table, r, "monthly_budget_usd"));
        team.rate_limit_rpm = static_cast<int>(
            parse_int(cell("rate_limit_rpm"), where(file, table, r, "rate_limit_rpm")));
        // Budget <= 10^9 USD keeps budget x 10000 (basis-point maths) far from overflow.
        if (team.monthly_budget_usd < 1 || team.monthly_budget_usd > 1'000'000'000 ||
            team.rate_limit_rpm < 1 || team.rate_limit_rpm > 1'000'000) {
            throw std::invalid_argument(where(file, table, r, "monthly_budget_usd") +
                                        ": budget or rate limit out of range");
        }
        insert_unique(store.teams, team.team_id, team, where(file, table, r, "team_id"));
    }
}

void load_apps(const std::filesystem::path& dir, Store& store) {
    const std::string file = "apps.csv";
    const CsvTable table = agentcore::read_csv(dir / file);
    for (std::size_t r = 0; r < table.rows.size(); ++r) {
        const auto& row = table.rows[r];
        auto cell = [&](std::string_view column) { return row[table.column(column)]; };
        App app;
        app.app_id = cell("app_id");
        app.team_id = cell("team_id");
        app.name = cell("name");
        app.model_id = cell("model_id");
        app.min_quality_tier =
            parse_tier(cell("min_quality_tier"), where(file, table, r, "min_quality_tier"));
        app.cache_eligible = agentcore::parse_bool(cell("cache_eligible"),
                                                   where(file, table, r, "cache_eligible"));
        if (!store.teams.contains(app.team_id) || !store.models.contains(app.model_id)) {
            throw std::invalid_argument(where(file, table, r, "team_id") +
                                        ": unknown team or model");
        }
        insert_unique(store.apps, app.app_id, app, where(file, table, r, "app_id"));
    }
}

void load_usage(const std::filesystem::path& dir, Store& store) {
    const std::string file = "usage.csv";
    const CsvTable table = agentcore::read_csv(dir / file);
    const Config& config = store.config;
    std::set<std::pair<int, std::string>> seen;  // (day, app_id): one row per app and day
    for (std::size_t r = 0; r < table.rows.size(); ++r) {
        const auto& row = table.rows[r];
        auto cell = [&](std::string_view column) { return row[table.column(column)]; };
        UsageRow usage;
        try {
            usage.date = agentcore::parse_date(cell("date"));
        } catch (const std::invalid_argument& error) {
            throw std::invalid_argument(where(file, table, r, "date") + ": " + error.what());
        }
        const int day = agentcore::days_between(config.month_start, usage.date);
        if (day < 0 || day >= config.days_in_month || usage.date > config.as_of) {
            throw std::invalid_argument(where(file, table, r, "date") +
                                        ": date is outside the budget month or after as_of");
        }
        usage.app_id = cell("app_id");
        if (!store.apps.contains(usage.app_id)) {
            throw std::invalid_argument(where(file, table, r, "app_id") + ": unknown app");
        }
        usage.requests = parse_non_negative(cell("requests"), where(file, table, r, "requests"));
        usage.tokens.input =
            parse_non_negative(cell("input_tokens"), where(file, table, r, "input_tokens"));
        usage.tokens.cached_input = parse_non_negative(
            cell("cached_input_tokens"), where(file, table, r, "cached_input_tokens"));
        usage.tokens.output =
            parse_non_negative(cell("output_tokens"), where(file, table, r, "output_tokens"));
        if (usage.tokens.cached_input > usage.tokens.input) {
            throw std::invalid_argument(where(file, table, r, "cached_input_tokens") +
                                        ": cached input tokens exceed input tokens");
        }
        if (!seen.emplace(day, usage.app_id).second) {
            throw std::invalid_argument(where(file, table, r, "app_id") +
                                        ": second row for the same app and date");
        }
        store.usage.push_back(std::move(usage));
    }
}

}  // namespace

const Model& Store::model(std::string_view model_id) const {
    return find_or_throw(models, model_id, "model");
}

const Team& Store::team(std::string_view team_id) const {
    return find_or_throw(teams, team_id, "team");
}

const App& Store::app(std::string_view app_id) const { return find_or_throw(apps, app_id, "app"); }

std::vector<const App*> Store::apps_of(std::string_view team_id) const {
    std::vector<const App*> result;
    for (const auto& [id, app] : apps) {
        if (app.team_id == team_id) {
            result.push_back(&app);
        }
    }
    return result;
}

int Store::days_elapsed() const {
    if (usage.empty()) {
        return 0;
    }
    const auto latest = std::max_element(
        usage.begin(), usage.end(),
        [](const UsageRow& a, const UsageRow& b) { return a.date < b.date; });
    return agentcore::days_between(config.month_start, latest->date) + 1;
}

Store load_store(const std::filesystem::path& data_dir) {
    Store store;
    store.config = load_config(data_dir / "tokenomics.json");
    // Order matters: apps refer to teams and models, usage refers to apps.
    load_models(data_dir, store);
    load_teams(data_dir, store);
    load_apps(data_dir, store);
    load_usage(data_dir, store);
    return store;
}

}  // namespace tokenomics
