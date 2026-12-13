// json_schema.cpp - implementation of the JSON Schema subset described in json_schema.hpp.
//
// Algorithm: a recursive walk that visits the value and the schema together. Each call checks
// one node; object properties and array items recurse with a longer path. Cost is O(size of the
// value), plus the regex cost for `pattern`.
#include "agent/json_schema.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

namespace agentcore {
namespace {

/// Text used for the location of an error; the root of the document has the empty path.
std::string display(const std::string& path) {
    return path.empty() ? "input" : path;
}

std::string child_path(const std::string& parent, const std::string& key) {
    return parent.empty() ? key : parent + "." + key;
}

std::string item_path(const std::string& parent, std::size_t index) {
    return parent + "[" + std::to_string(index) + "]";
}

void add_error(std::vector<std::string>& errors, const std::string& path,
               const std::string& message) {
    errors.push_back(display(path) + ": " + message);
}

/// A whole number such as 3 or 3.0 counts as an integer (as in JSON Schema); 3.5 does not.
bool is_whole_number(const Json& value) {
    if (value.is_number_integer()) {  // also true for unsigned integers
        return true;
    }
    if (!value.is_number_float()) {
        return false;  // booleans are NOT numbers in nlohmann::json, so true/false end up here
    }
    const double number = value.get<double>();
    return std::isfinite(number) && std::trunc(number) == number;
}

/// JSON Schema name of the value's type, used in "expected X, got Y" messages.
std::string type_name(const Json& value) {
    if (value.is_object()) return "object";
    if (value.is_array()) return "array";
    if (value.is_string()) return "string";
    if (value.is_boolean()) return "boolean";
    if (value.is_null()) return "null";
    if (value.is_number_integer()) return "integer";
    return "number";
}

/// True if `value` has the JSON Schema type `type`. Unknown type names are ignored (true).
bool matches_type(const std::string& type, const Json& value) {
    if (type == "object") return value.is_object();
    if (type == "array") return value.is_array();
    if (type == "string") return value.is_string();
    if (type == "boolean") return value.is_boolean();
    if (type == "number") return value.is_number();  // is_number() is false for booleans
    if (type == "integer") return is_whole_number(value);
    return true;
}

/// Number of Unicode code points in a UTF-8 string. JSON Schema counts characters, not bytes:
/// every byte except UTF-8 continuation bytes (10xxxxxx) starts a new character.
std::size_t utf8_length(const std::string& text) {
    std::size_t count = 0;
    for (const char byte : text) {
        if ((static_cast<unsigned char>(byte) & 0xC0U) != 0x80U) {
            ++count;
        }
    }
    return count;
}

/// Reads a non-negative integer keyword such as minLength; missing or malformed -> -1.
long long length_keyword(const Json& schema, const char* keyword) {
    const auto it = schema.find(keyword);
    if (it == schema.end() || !it->is_number_integer()) {
        return -1;
    }
    return it->get<long long>();
}

void check_string(const Json& schema, const std::string& text, const std::string& path,
                  std::vector<std::string>& errors) {
    const std::size_t length = utf8_length(text);
    const long long min_length = length_keyword(schema, "minLength");
    if (min_length >= 0 && length < static_cast<std::size_t>(min_length)) {
        add_error(errors, path, "must have at least " + std::to_string(min_length) + " characters");
    }
    const long long max_length = length_keyword(schema, "maxLength");
    if (max_length >= 0 && length > static_cast<std::size_t>(max_length)) {
        add_error(errors, path, "must have at most " + std::to_string(max_length) + " characters");
    }
    const auto pattern = schema.find("pattern");
    if (pattern != schema.end() && pattern->is_string()) {
        const std::string source = pattern->get<std::string>();
        std::regex regex;
        try {
            regex = std::regex(source, std::regex::ECMAScript);
        } catch (const std::regex_error&) {
            throw std::invalid_argument("invalid pattern in schema at " + display(path) + ": " +
                                        source);
        }
        // regex_search, not regex_match: JSON Schema patterns are NOT implicitly anchored, so
        // a schema that wants the whole string to match must say ^...$ itself.
        if (!std::regex_search(text, regex)) {
            add_error(errors, path, "must match pattern '" + source + "'");
        }
    }
}

void check_number(const Json& schema, const Json& value, const std::string& path,
                  std::vector<std::string>& errors) {
    // Comparing as double is exact for every integer up to 2^53, far beyond the ids, counts and
    // cent amounts tools receive.
    const double number = value.get<double>();
    const auto minimum = schema.find("minimum");
    if (minimum != schema.end() && minimum->is_number() && number < minimum->get<double>()) {
        add_error(errors, path, "must be >= " + minimum->dump());
    }
    const auto maximum = schema.find("maximum");
    if (maximum != schema.end() && maximum->is_number() && number > maximum->get<double>()) {
        add_error(errors, path, "must be <= " + maximum->dump());
    }
}

void check_object(const Json& schema, const Json& value, const std::string& path,
                  std::vector<std::string>& errors) {
    const auto properties = schema.find("properties");
    const bool has_properties = properties != schema.end() && properties->is_object();
    const auto additional = schema.find("additionalProperties");
    const bool forbid_additional =
        additional != schema.end() && additional->is_boolean() && !additional->get<bool>();

    // Walk the value's keys in their order, so errors are reported in the order the caller
    // wrote the arguments.
    for (const auto& [key, item] : value.items()) {
        if (has_properties && properties->contains(key)) {
            const auto nested = validate((*properties)[key], item, child_path(path, key));
            errors.insert(errors.end(), nested.begin(), nested.end());
        } else if (forbid_additional) {
            add_error(errors, child_path(path, key), "is not an allowed property");
        }
    }

    const auto required = schema.find("required");
    if (required != schema.end() && required->is_array()) {
        for (const Json& name : *required) {
            if (name.is_string() && !value.contains(name.get<std::string>())) {
                add_error(errors, child_path(path, name.get<std::string>()), "is required");
            }
        }
    }
}

void check_array(const Json& schema, const Json& value, const std::string& path,
                 std::vector<std::string>& errors) {
    const auto items = schema.find("items");
    if (items == schema.end() || !items->is_object()) {
        return;
    }
    for (std::size_t index = 0; index < value.size(); ++index) {
        const auto nested = validate(*items, value[index], item_path(path, index));
        errors.insert(errors.end(), nested.begin(), nested.end());
    }
}

}  // namespace

std::vector<std::string> validate(const Json& schema, const Json& value, const std::string& path) {
    std::vector<std::string> errors;
    if (!schema.is_object()) {
        return errors;
    }

    const auto type = schema.find("type");
    if (type != schema.end() && type->is_string()) {
        const std::string expected = type->get<std::string>();
        if (!matches_type(expected, value)) {
            // Stop here: checking minimum on a string or properties on a number would only add
            // confusing follow-up errors.
            add_error(errors, path, "expected " + expected + ", got " + type_name(value));
            return errors;
        }
    }

    const auto allowed = schema.find("enum");
    if (allowed != schema.end() && allowed->is_array()) {
        const bool found = std::find(allowed->begin(), allowed->end(), value) != allowed->end();
        if (!found) {
            add_error(errors, path, "must be one of " + allowed->dump());
        }
    }

    // Keywords apply only to values of their kind (JSON Schema rule): minLength ignores numbers.
    if (value.is_string()) {
        check_string(schema, value.get<std::string>(), path, errors);
    } else if (value.is_number()) {
        check_number(schema, value, path, errors);
    } else if (value.is_object()) {
        check_object(schema, value, path, errors);
    } else if (value.is_array()) {
        check_array(schema, value, path, errors);
    }
    return errors;
}

}  // namespace agentcore
