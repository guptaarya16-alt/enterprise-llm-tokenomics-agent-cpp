// csv.hpp - a small CSV reader plus text-to-value helpers with good error messages.
//
// Why it exists: the domain data (claims, machines, shipments...) is stored as CSV files that a
// human can open in a spreadsheet. The standard library has no CSV parser, and the brief allows
// no extra libraries, so this is a compact RFC 4180 subset.
// How it fits: a domain's data loader calls read_csv(), looks up columns with
// CsvTable::column(), and converts each cell with parse_int / parse_double / parse_bool, passing
// a context string such as "claims.csv line 7, column amount_cents" for clear errors.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace agentcore {

/// A parsed CSV file: header plus data rows, all cells as text.
struct CsvTable {
    std::vector<std::string> header;             ///< column names from the first row
    std::vector<std::vector<std::string>> rows;  ///< data rows; each has header.size() cells
    std::vector<std::size_t> line_numbers;       ///< 1-based file line where each row starts

    /// Index of the column called `name`.
    /// @throws std::runtime_error("missing column '<name>'") if there is no such column.
    [[nodiscard]] std::size_t column(std::string_view name) const;
};

/// Read and parse a CSV file.
///
/// Supported (RFC 4180 subset): comma separators; fields in double quotes may contain commas,
/// line breaks and escaped quotes (""); CRLF or LF line endings; a UTF-8 byte-order mark at the
/// start is skipped; blank lines (including the usual blank line at the end) are ignored.
/// @param path File to read. Error messages use only its file name, never the full path.
/// @returns the table; the first row is the header.
/// @throws std::runtime_error if the file cannot be read, is empty, has an unterminated quote,
///         or a row has the wrong number of fields:
///         "<file> line N: expected X fields, got Y".
[[nodiscard]] CsvTable read_csv(const std::filesystem::path& path);

/// Parse CSV text that is already in memory (read_csv() uses this; handy in tests).
/// @param text   CSV content.
/// @param source Name used in error messages, e.g. "claims.csv".
[[nodiscard]] CsvTable parse_csv(std::string_view text, std::string_view source);

/// Copy of `text` without leading and trailing whitespace (space, tab, CR, LF, FF, VT).
[[nodiscard]] std::string trim(std::string_view text);

/// Parse a whole (trimmed) decimal integer such as "-42".
/// @param context Describes where the text came from; it starts the error message.
/// @throws std::invalid_argument("<context>: '<text>' is not a valid integer") or
///         "... is out of range".
[[nodiscard]] std::int64_t parse_int(std::string_view text, std::string_view context);

/// Parse a whole (trimmed) finite decimal number such as "3.25".
/// @throws std::invalid_argument("<context>: '<text>' is not a valid number").
[[nodiscard]] double parse_double(std::string_view text, std::string_view context);

/// Parse exactly "true" or "false" (after trimming; case-sensitive).
/// @throws std::invalid_argument("<context>: '<text>' is not true or false").
[[nodiscard]] bool parse_bool(std::string_view text, std::string_view context);

}  // namespace agentcore
