// json.hpp - the one JSON type used everywhere in the agent core.
//
// Why it exists: tool arguments, tool outputs, schemas and chat messages are all JSON. Using a
// single alias keeps every module speaking the same type.
// How it fits: every other header includes this one instead of <nlohmann/json.hpp> directly.
#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace agentcore {

/// JSON value type of the agent core.
///
/// `ordered_json` keeps object keys in insertion order (plain `nlohmann::json` sorts them), so
/// schemas, messages and step traces print in the order a human wrote them.
using Json = nlohmann::ordered_json;

/// Serialize `value` as compact JSON text (no spaces), e.g. {"a":1,"b":"x"}.
///
/// Invalid UTF-8 inside strings (possible in hand-edited CSV data) is replaced by U+FFFD instead
/// of throwing, so printing or logging a value can never crash the agent.
/// @returns the JSON text. Thread-safety: pure function.
[[nodiscard]] inline std::string dump_compact(const Json& value) {
    return value.dump(-1, ' ', false, Json::error_handler_t::replace);
}

}  // namespace agentcore
