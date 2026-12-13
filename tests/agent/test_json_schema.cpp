// test_json_schema.cpp - tests for the JSON Schema subset validator (json_schema.hpp).
#include <gtest/gtest.h>

#include <stdexcept>
#include <string>
#include <vector>

#include "agent/json.hpp"
#include "agent/json_schema.hpp"

namespace {

using agentcore::Json;
using agentcore::validate;
using Errors = std::vector<std::string>;

TEST(JsonSchema, ValidValueHasNoErrors) {
    const Json schema = Json::parse(R"({"type": "object",
        "properties": {"id": {"type": "string"}, "count": {"type": "integer"}},
        "required": ["id"], "additionalProperties": false})");
    EXPECT_TRUE(validate(schema, Json::parse(R"({"id": "A-1", "count": 2})")).empty());
}

TEST(JsonSchema, TypeMismatchReportsExpectedAndActualType) {
    EXPECT_EQ(validate(Json{{"type", "string"}}, 5), Errors{"input: expected string, got integer"});
    EXPECT_EQ(validate(Json{{"type", "object"}}, Json::array()),
              Errors{"input: expected object, got array"});
    EXPECT_EQ(validate(Json{{"type", "array"}}, "x"), Errors{"input: expected array, got string"});
    EXPECT_EQ(validate(Json{{"type", "boolean"}}, 1), Errors{"input: expected boolean, got integer"});
}

TEST(JsonSchema, IntegerAcceptsWholeNumbersOnly) {
    const Json schema{{"type", "integer"}};
    EXPECT_TRUE(validate(schema, 3).empty());
    EXPECT_TRUE(validate(schema, -7).empty());
    EXPECT_TRUE(validate(schema, 3.0).empty());  // JSON Schema: 3.0 is an integer value
    EXPECT_EQ(validate(schema, 3.5), Errors{"input: expected integer, got number"});
    EXPECT_EQ(validate(schema, true), Errors{"input: expected integer, got boolean"});
    EXPECT_EQ(validate(schema, "3"), Errors{"input: expected integer, got string"});
}

TEST(JsonSchema, NumberAcceptsIntegersAndFloatsButNotBooleans) {
    const Json schema{{"type", "number"}};
    EXPECT_TRUE(validate(schema, 3).empty());
    EXPECT_TRUE(validate(schema, 3.5).empty());
    EXPECT_EQ(validate(schema, false), Errors{"input: expected number, got boolean"});
}

TEST(JsonSchema, BooleanRejectsNumbers) {
    const Json schema{{"type", "boolean"}};
    EXPECT_TRUE(validate(schema, true).empty());
    EXPECT_EQ(validate(schema, 0), Errors{"input: expected boolean, got integer"});
}

TEST(JsonSchema, RequiredPropertyMissing) {
    const Json schema = Json::parse(R"({"type": "object", "required": ["id", "name"]})");
    EXPECT_EQ(validate(schema, Json{{"id", "x"}}), Errors{"name: is required"});
}

TEST(JsonSchema, AdditionalPropertiesFalseRejectsUnknownKeys) {
    const Json schema = Json::parse(
        R"({"type": "object", "properties": {"a": {"type": "integer"}},
            "additionalProperties": false})");
    EXPECT_EQ(validate(schema, Json::parse(R"({"a": 1, "extra": 2})")),
              Errors{"extra: is not an allowed property"});
}

TEST(JsonSchema, AdditionalPropertiesAllowedByDefault) {
    const Json schema = Json::parse(R"({"type": "object", "properties": {"a": {"type": "integer"}}})");
    EXPECT_TRUE(validate(schema, Json::parse(R"({"a": 1, "extra": 2})")).empty());
}

TEST(JsonSchema, EnumListsAllowedValues) {
    const Json schema = Json::parse(R"({"type": "string", "enum": ["low", "high"]})");
    EXPECT_TRUE(validate(schema, "low").empty());
    EXPECT_EQ(validate(schema, "medium"), Errors{R"(input: must be one of ["low","high"])"});
}

TEST(JsonSchema, PatternUsesSearchSemantics) {
    // Unanchored patterns match anywhere (regex_search), as JSON Schema specifies.
    EXPECT_TRUE(validate(Json{{"pattern", "[0-9]+"}}, "abc123").empty());
    const Json anchored{{"type", "string"}, {"pattern", "^CLM-[0-9]{4}$"}};
    EXPECT_TRUE(validate(anchored, "CLM-1004").empty());
    EXPECT_EQ(validate(anchored, "xCLM-1004"),
              Errors{"input: must match pattern '^CLM-[0-9]{4}$'"});
}

TEST(JsonSchema, InvalidPatternInSchemaThrows) {
    EXPECT_THROW(static_cast<void>(validate(Json{{"pattern", "(unclosed"}}, "x")),
                 std::invalid_argument);
}

TEST(JsonSchema, MinimumAndMaximum) {
    const Json schema = Json::parse(R"({"type": "number", "minimum": 1, "maximum": 2.5})");
    EXPECT_TRUE(validate(schema, 1).empty());
    EXPECT_TRUE(validate(schema, 2.5).empty());
    EXPECT_EQ(validate(schema, 0), Errors{"input: must be >= 1"});
    EXPECT_EQ(validate(schema, 3), Errors{"input: must be <= 2.5"});
}

TEST(JsonSchema, MinLengthAndMaxLengthCountCharactersNotBytes) {
    const Json schema = Json::parse(R"({"type": "string", "minLength": 2, "maxLength": 3})");
    EXPECT_EQ(validate(schema, "a"), Errors{"input: must have at least 2 characters"});
    EXPECT_EQ(validate(schema, "abcd"), Errors{"input: must have at most 3 characters"});
    // "\xC3\xA9" is one character (e acute) stored in two UTF-8 bytes.
    EXPECT_TRUE(validate(schema, "\xC3\xA9\xC3\xA9\xC3\xA9").empty());
}

TEST(JsonSchema, ItemsAreValidatedWithIndexedPaths) {
    const Json schema = Json::parse(R"({"type": "array", "items": {"type": "integer"}})");
    EXPECT_TRUE(validate(schema, Json::parse("[1, 2]")).empty());
    EXPECT_EQ(validate(schema, Json::parse(R"([1, "x", 3.5])")),
              (Errors{"[1]: expected integer, got string", "[2]: expected integer, got number"}));
}

TEST(JsonSchema, NestedPathsJoinKeysAndIndexes) {
    const Json schema = Json::parse(R"({
        "type": "object",
        "properties": {
            "order": {
                "type": "object",
                "properties": {
                    "lines": {"type": "array",
                              "items": {"type": "object",
                                        "properties": {"qty": {"type": "integer", "minimum": 1}},
                                        "required": ["qty"]}}
                }
            }
        }
    })");
    const Json value = Json::parse(R"({"order": {"lines": [{"qty": 2}, {"qty": 0}, {}]}})");
    EXPECT_EQ(validate(schema, value),
              (Errors{"order.lines[1].qty: must be >= 1", "order.lines[2].qty: is required"}));
}

TEST(JsonSchema, CustomRootPathIsUsedAsPrefix) {
    EXPECT_EQ(validate(Json{{"type", "string"}}, 1, "args"),
              Errors{"args: expected string, got integer"});
}

TEST(JsonSchema, SeveralProblemsAreAllReported) {
    const Json schema = Json::parse(R"({"type": "object",
        "properties": {"a": {"type": "integer"}, "b": {"type": "integer"}},
        "required": ["a", "b"], "additionalProperties": false})");
    EXPECT_EQ(validate(schema, Json::parse(R"({"a": "two", "extra": 1})")),
              (Errors{"a: expected integer, got string", "extra: is not an allowed property",
                      "b: is required"}));
}

TEST(JsonSchema, UnsupportedKeywordsAreIgnored) {
    const Json schema = Json::parse(R"({"type": "string", "format": "email", "oneOf": []})");
    EXPECT_TRUE(validate(schema, "not an email").empty());
}

TEST(JsonSchema, KeywordsOnlyApplyToTheirKindOfValue) {
    // minLength is a string keyword, so it does not affect a number when no type is given.
    EXPECT_TRUE(validate(Json{{"minLength", 5}}, 1).empty());
    EXPECT_TRUE(validate(Json{{"minimum", 5}}, "short").empty());
}

}  // namespace
