// csv.cpp - CSV parsing and text-to-value helpers (see csv.hpp for the supported format).
//
// Algorithm: a single left-to-right pass over the text with a cursor; each character is
// looked at once, so parsing is O(file size). Quoted fields are handled by a small inner loop.
#include "agent/csv.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace agentcore {
namespace {

constexpr std::string_view kWhitespace = " \t\r\n\f\v";
constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";

/// Reading position inside the CSV text, plus what error messages need.
struct Cursor {
    std::string_view text;
    std::string_view source;  // file name for error messages
    std::size_t pos = 0;
    std::size_t line = 1;  // physical line of `pos`; quoted fields may span several lines

    [[nodiscard]] bool at_end() const { return pos >= text.size(); }
    [[nodiscard]] char peek(std::size_t offset = 0) const {
        return pos + offset < text.size() ? text[pos + offset] : '\0';
    }
    [[noreturn]] void fail(std::size_t at_line, const std::string& message) const {
        throw std::runtime_error(std::string(source) + " line " + std::to_string(at_line) + ": " +
                                 message);
    }
};

/// Consume a line break (LF or CRLF) if one starts at the cursor. Returns true if it did.
bool consume_line_break(Cursor& cursor) {
    if (cursor.peek() == '\n') {
        cursor.pos += 1;
    } else if (cursor.peek() == '\r' && cursor.peek(1) == '\n') {
        cursor.pos += 2;
    } else {
        return false;
    }
    ++cursor.line;
    return true;
}

/// Read the inside of a quoted field; the cursor is just after the opening quote.
void read_quoted(Cursor& cursor, std::size_t record_line, std::string& field) {
    while (!cursor.at_end()) {
        const char c = cursor.peek();
        if (c == '"') {
            if (cursor.peek(1) == '"') {  // "" inside quotes is one literal quote
                field += '"';
                cursor.pos += 2;
                continue;
            }
            cursor.pos += 1;  // closing quote
            return;
        }
        if (c == '\n') {
            ++cursor.line;
        }
        field += c;
        cursor.pos += 1;
    }
    cursor.fail(record_line, "unterminated quoted field");
}

/// Read one record (one logical CSV row) and consume its line break.
/// Sets `blank` when the record was an empty line, which the caller skips.
std::vector<std::string> read_record(Cursor& cursor, bool& blank) {
    const std::size_t record_line = cursor.line;
    std::vector<std::string> fields;
    std::string field;
    bool field_was_quoted = false;
    bool saw_quote = false;

    while (!cursor.at_end() && !consume_line_break(cursor)) {
        const char c = cursor.peek();
        if (c == ',') {
            fields.push_back(std::move(field));
            field.clear();
            field_was_quoted = false;
            cursor.pos += 1;
        } else if (field_was_quoted) {
            // After a closing quote only a comma or a line break may follow.
            cursor.fail(record_line, "unexpected character after closing quote");
        } else if (c == '"' && field.empty()) {
            field_was_quoted = true;
            saw_quote = true;
            cursor.pos += 1;
            read_quoted(cursor, record_line, field);
        } else {
            field += c;  // includes a lone '"' in the middle of an unquoted field (lenient)
            cursor.pos += 1;
        }
    }
    fields.push_back(std::move(field));
    blank = fields.size() == 1 && fields.front().empty() && !saw_quote;
    return fields;
}

[[noreturn]] void fail_parse(std::string_view context, std::string_view text,
                             const std::string& problem) {
    throw std::invalid_argument(std::string(context) + ": '" + std::string(text) + "' " + problem);
}

}  // namespace

std::size_t CsvTable::column(std::string_view name) const {
    const auto found = std::find(header.begin(), header.end(), name);
    if (found == header.end()) {
        throw std::runtime_error("missing column '" + std::string(name) + "'");
    }
    return static_cast<std::size_t>(found - header.begin());
}

CsvTable parse_csv(std::string_view text, std::string_view source) {
    Cursor cursor{text, source};
    if (text.substr(0, kUtf8Bom.size()) == kUtf8Bom) {
        cursor.pos = kUtf8Bom.size();  // spreadsheet programs often write a BOM; it is not data
    }

    CsvTable table;
    bool have_header = false;
    while (!cursor.at_end()) {
        const std::size_t record_line = cursor.line;
        bool blank = false;
        std::vector<std::string> fields = read_record(cursor, blank);
        if (blank) {
            continue;
        }
        if (!have_header) {
            table.header = std::move(fields);
            have_header = true;
            continue;
        }
        if (fields.size() != table.header.size()) {
            cursor.fail(record_line, "expected " + std::to_string(table.header.size()) +
                                         " fields, got " + std::to_string(fields.size()));
        }
        table.rows.push_back(std::move(fields));
        table.line_numbers.push_back(record_line);
    }
    if (!have_header) {
        throw std::runtime_error(std::string(source) + ": no header row (the file is empty)");
    }
    return table;
}

CsvTable read_csv(const std::filesystem::path& path) {
    const std::string source = path.filename().string();
    // Binary mode: keep "\r\n" as-is so the parser (not the C runtime) handles line endings
    // identically on Windows and Linux.
    std::ifstream file(path, std::ios::binary);  // RAII: the file closes when `file` is destroyed
    if (!file) {
        throw std::runtime_error(source + ": cannot open file");
    }
    std::ostringstream content;
    content << file.rdbuf();
    return parse_csv(content.str(), source);
}

std::string trim(std::string_view text) {
    const std::size_t first = text.find_first_not_of(kWhitespace);
    if (first == std::string_view::npos) {
        return {};
    }
    const std::size_t last = text.find_last_not_of(kWhitespace);
    return std::string(text.substr(first, last - first + 1));
}

std::int64_t parse_int(std::string_view text, std::string_view context) {
    const std::string cleaned = trim(text);
    std::int64_t value = 0;
    const char* end = cleaned.data() + cleaned.size();
    // std::from_chars: no locale, no exceptions, and it reports exactly where parsing stopped.
    const auto [stop, error] = std::from_chars(cleaned.data(), end, value);
    if (error == std::errc::result_out_of_range) {
        fail_parse(context, text, "is out of range");
    }
    if (cleaned.empty() || error != std::errc() || stop != end) {
        fail_parse(context, text, "is not a valid integer");
    }
    return value;
}

double parse_double(std::string_view text, std::string_view context) {
    const std::string cleaned = trim(text);
    double value = 0.0;
    const char* end = cleaned.data() + cleaned.size();
    const auto [stop, error] = std::from_chars(cleaned.data(), end, value);
    // isfinite rejects "inf" and "nan", which from_chars would otherwise accept.
    if (cleaned.empty() || error != std::errc() || stop != end || !std::isfinite(value)) {
        fail_parse(context, text, "is not a valid number");
    }
    return value;
}

bool parse_bool(std::string_view text, std::string_view context) {
    const std::string cleaned = trim(text);
    if (cleaned == "true") {
        return true;
    }
    if (cleaned == "false") {
        return false;
    }
    fail_parse(context, text, "is not true or false");
}

}  // namespace agentcore
