// data.hpp - loads the synthetic data set into a read-only, validated Store.
//
// Why it exists: the tools must never see half-valid data. Loading checks every row (ids exist,
// prices parse exactly, cached tokens <= input tokens, dates inside the budget month) and fails
// with the file name and line number, so a broken data file is found at start-up, not in the
// middle of an answer.
// How it fits: main.cpp calls load_store(data_dir) once; tools and logic modules receive a
// `const Store&` and use its lookups, which throw agentcore::ToolError for unknown ids so the
// agent can report the mistake to the model.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "tokenomics/models.hpp"

namespace tokenomics {

/// All data of one run. Plain value type; nothing changes it after load_store().
/// The maps are ordered by id, so every listing is in a stable, readable order.
struct Store {
    Config config;
    std::map<std::string, Model, std::less<>> models;
    std::map<std::string, Team, std::less<>> teams;
    std::map<std::string, App, std::less<>> apps;
    std::vector<UsageRow> usage;  ///< in file order (by date, then app)

    /// Lookups by id. @throws agentcore::ToolError("Unknown team TEAM-99. Known teams: ...").
    [[nodiscard]] const Model& model(std::string_view model_id) const;
    [[nodiscard]] const Team& team(std::string_view team_id) const;
    [[nodiscard]] const App& app(std::string_view app_id) const;

    /// The apps owned by `team_id`, ordered by app id (empty for a team without apps).
    [[nodiscard]] std::vector<const App*> apps_of(std::string_view team_id) const;

    /// Number of days with usage, counted from month_start through the last usage date
    /// (0 when there is no usage).
    [[nodiscard]] int days_elapsed() const;
};

/// Read tokenomics.json, models.csv, teams.csv, apps.csv and usage.csv from `data_dir`.
/// @throws std::runtime_error / std::invalid_argument naming the file and line of the first
///         problem (missing file, bad number, unknown id, duplicate id, date outside the month).
[[nodiscard]] Store load_store(const std::filesystem::path& data_dir);

}  // namespace tokenomics
