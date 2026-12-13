// test_csv.cpp - tests for the CSV reader and the text-to-value helpers (csv.hpp).
#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "agent/csv.hpp"

namespace {

using agentcore::parse_csv;
using Row = std::vector<std::string>;

/// Runs `action` and returns the message of the exception of type E it throws.
template <typename E, typename Action>
std::string error_message(Action action) {
    try {
        action();
    } catch (const E& error) {
        return error.what();
    }
    ADD_FAILURE() << "expected an exception";
    return "";
}

TEST(Csv, ParsesHeaderRowsAndLineNumbers) {
    const auto table = parse_csv("id,name\n1,Ann\n2,Bo\n", "people.csv");
    EXPECT_EQ(table.header, (Row{"id", "name"}));
    ASSERT_EQ(table.rows.size(), 2U);
    EXPECT_EQ(table.rows[1], (Row{"2", "Bo"}));
    EXPECT_EQ(table.line_numbers, (std::vector<std::size_t>{2, 3}));
}

TEST(Csv, QuotedFieldsMayContainCommasAndLineBreaks) {
    const auto table = parse_csv("id,note\n1,\"a, b\"\n2,\"line one\nline two\"\n3,x\n", "n.csv");
    ASSERT_EQ(table.rows.size(), 3U);
    EXPECT_EQ(table.rows[0][1], "a, b");
    EXPECT_EQ(table.rows[1][1], "line one\nline two");
    // Row 3 starts on line 5 because the quoted field of row 2 spans two lines.
    EXPECT_EQ(table.line_numbers, (std::vector<std::size_t>{2, 3, 5}));
}

TEST(Csv, EscapedQuotesBecomeOneQuote) {
    const auto table = parse_csv("text\n\"say \"\"hi\"\"\"\n", "q.csv");
    EXPECT_EQ(table.rows.at(0).at(0), "say \"hi\"");
}

TEST(Csv, CrlfLineEndingsAndEmptyFields) {
    const auto table = parse_csv("a,b,c\r\n1,,3\r\n", "crlf.csv");
    ASSERT_EQ(table.rows.size(), 1U);
    EXPECT_EQ(table.rows[0], (Row{"1", "", "3"}));
}

TEST(Csv, BlankLinesAndMissingFinalNewlineAreFine) {
    const auto table = parse_csv("a\n1\n\n2", "blank.csv");
    ASSERT_EQ(table.rows.size(), 2U);
    EXPECT_EQ(table.rows[1][0], "2");
    EXPECT_EQ(table.line_numbers[1], 4U);
}

TEST(Csv, Utf8ByteOrderMarkIsSkipped) {
    const auto table = parse_csv("\xEF\xBB\xBFid\n7\n", "bom.csv");
    EXPECT_EQ(table.header, (Row{"id"}));
}

TEST(Csv, WrongFieldCountNamesFileAndLine) {
    const std::string message = error_message<std::runtime_error>(
        [] { static_cast<void>(parse_csv("a,b\n1,2\n3\n", "data.csv")); });
    EXPECT_EQ(message, "data.csv line 3: expected 2 fields, got 1");
}

TEST(Csv, UnterminatedQuoteIsAnError) {
    const std::string message = error_message<std::runtime_error>(
        [] { static_cast<void>(parse_csv("a\n\"open\n", "bad.csv")); });
    EXPECT_EQ(message, "bad.csv line 2: unterminated quoted field");
}

TEST(Csv, TextAfterClosingQuoteIsAnError) {
    EXPECT_THROW(static_cast<void>(parse_csv("a\n\"x\"y\n", "bad.csv")), std::runtime_error);
}

TEST(Csv, EmptyFileHasNoHeader) {
    EXPECT_THROW(static_cast<void>(parse_csv("", "empty.csv")), std::runtime_error);
}

TEST(Csv, ColumnLookup) {
    const auto table = parse_csv("id,name\n", "c.csv");
    EXPECT_EQ(table.column("name"), 1U);
    const std::string message = error_message<std::runtime_error>(
        [&table] { static_cast<void>(table.column("missing")); });
    EXPECT_EQ(message, "missing column 'missing'");
}

TEST(Csv, ReadCsvFromFile) {
    const auto path = std::filesystem::temp_directory_path() / "agent_core_test_read.csv";
    {
        std::ofstream file(path, std::ios::binary);  // closed at the end of this block
        file << "id,value\r\n1,\"x\"\r\n";
    }
    const auto table = agentcore::read_csv(path);
    std::filesystem::remove(path);
    EXPECT_EQ(table.rows.at(0), (Row{"1", "x"}));
}

TEST(Csv, ReadCsvMissingFileUsesFileNameOnly) {
    const auto path = std::filesystem::temp_directory_path() / "agent_core_no_such_file.csv";
    const std::string message = error_message<std::runtime_error>(
        [&path] { static_cast<void>(agentcore::read_csv(path)); });
    EXPECT_EQ(message, "agent_core_no_such_file.csv: cannot open file");
}

TEST(CsvHelpers, Trim) {
    EXPECT_EQ(agentcore::trim("  a b \t\r\n"), "a b");
    EXPECT_EQ(agentcore::trim("   "), "");
}

TEST(CsvHelpers, ParseInt) {
    EXPECT_EQ(agentcore::parse_int(" 42 ", "ctx"), 42);
    EXPECT_EQ(agentcore::parse_int("-7", "ctx"), -7);
    EXPECT_EQ(agentcore::parse_int("9000000000", "ctx"), std::int64_t{9000000000});
    EXPECT_EQ(error_message<std::invalid_argument>(
                  [] { static_cast<void>(agentcore::parse_int("12x", "claims.csv line 4, amount")); }),
              "claims.csv line 4, amount: '12x' is not a valid integer");
    EXPECT_THROW(static_cast<void>(agentcore::parse_int("", "ctx")), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(agentcore::parse_int("1.5", "ctx")), std::invalid_argument);
    EXPECT_EQ(error_message<std::invalid_argument>(
                  [] { static_cast<void>(agentcore::parse_int("99999999999999999999", "n")); }),
              "n: '99999999999999999999' is out of range");
}

TEST(CsvHelpers, ParseDouble) {
    EXPECT_DOUBLE_EQ(agentcore::parse_double("3.25", "ctx"), 3.25);
    EXPECT_DOUBLE_EQ(agentcore::parse_double("-1e3", "ctx"), -1000.0);
    EXPECT_THROW(static_cast<void>(agentcore::parse_double("abc", "ctx")), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(agentcore::parse_double("inf", "ctx")), std::invalid_argument);
    EXPECT_THROW(static_cast<void>(agentcore::parse_double("1.5kg", "ctx")), std::invalid_argument);
}

TEST(CsvHelpers, ParseBool) {
    EXPECT_TRUE(agentcore::parse_bool("true", "ctx"));
    EXPECT_FALSE(agentcore::parse_bool(" false ", "ctx"));
    EXPECT_EQ(error_message<std::invalid_argument>(
                  [] { static_cast<void>(agentcore::parse_bool("yes", "flag")); }),
              "flag: 'yes' is not true or false");
}

}  // namespace
