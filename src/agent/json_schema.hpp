// json_schema.hpp - a small JSON Schema validator for tool arguments.
//
// Why it exists: an LLM can send any JSON as tool arguments. Before a tool runs, the agent checks
// the arguments against the tool's hand-written schema, so a handler only ever sees well-formed
// input and the model gets a precise error message it can correct on its next turn.
// How it fits: Agent::run (agent.cpp) calls validate() for every tool call. The same schema is
// sent to the model in Tool::schema(), so the model and the validator follow one contract.
//
// Supported keywords (a deliberate subset of JSON Schema):
//   type (one of: object, string, integer, number, boolean, array), properties, required,
//   additionalProperties: false, enum, pattern, minimum, maximum, minLength, maxLength, items.
// Every other keyword (for example format, oneOf, $ref, a schema-valued additionalProperties or
// an array-valued type) is IGNORED, as JSON Schema itself does for unknown keywords. Keep tool
// schemas inside this subset so that what the model sees is what gets enforced.
#pragma once

#include <string>
#include <vector>

#include "agent/json.hpp"

namespace agentcore {

/// Validate `value` against `schema` (the supported subset described above).
///
/// @param schema JSON Schema object. Non-object schemas accept everything.
/// @param value  The JSON value to check.
/// @param path   Location of `value` inside the top-level document, used as the error prefix.
///               Object keys are joined with '.', array indexes are written as "[i]"; the empty
///               root path is shown as "input".
/// @returns One "path: message" string per problem, in document order; empty means valid.
/// @throws std::invalid_argument if the schema itself contains an invalid `pattern` regex
///         (that is a programming error in the tool definition, not bad user input).
/// Thread-safety: pure function, safe to call concurrently.
[[nodiscard]] std::vector<std::string> validate(const Json& schema, const Json& value,
                                                const std::string& path = "");

}  // namespace agentcore
