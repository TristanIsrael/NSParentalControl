/*
 * NS Parental Control
 * Copyright (C) 2025 Tristan Israël
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "json.h"

#include <charconv>
#include <cmath>
#include <system_error>

namespace alefbet::pctrl::bridge::json {

namespace {

    constexpr char kHexDigits[] = "0123456789abcdef";

    [[nodiscard]] constexpr bool isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    // Appends a quoted, escaped JSON string. Control characters below 0x20 use
    // their short escape when one exists, \u00XX otherwise; UTF-8 bytes above
    // 0x1f are copied unchanged.
    void appendEscaped(std::string& out, std::string_view text) {
        out += '"';
        for (const char raw : text) {
            const unsigned char c = static_cast<unsigned char>(raw);
            switch (c) {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b";  break;
                case '\f': out += "\\f";  break;
                case '\n': out += "\\n";  break;
                case '\r': out += "\\r";  break;
                case '\t': out += "\\t";  break;
                default:
                    if (c < 0x20) {
                        out += "\\u00";
                        out += kHexDigits[(c >> 4) & 0x0f];
                        out += kHexDigits[c & 0x0f];
                    } else {
                        out += static_cast<char>(c);
                    }
                    break;
            }
        }
        out += '"';
    }

    template <typename Integer>
    void appendInteger(std::string& out, Integer number) {
        char buffer[32];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), number);
        if (result.ec == std::errc()) {
            out.append(buffer, result.ptr);
        } else {
            // Unreachable: the buffer is large enough for any 64-bit integer.
            out += '0';
        }
    }

    // JSON has no representation for NaN or infinities, so they are written as
    // null. Finite values use the shortest representation that round-trips.
    void appendDouble(std::string& out, double number) {
        if (!std::isfinite(number)) {
            out += "null";
            return;
        }

        char buffer[64];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), number);
        if (result.ec == std::errc()) {
            out.append(buffer, result.ptr);
        } else {
            out += "null";
        }
    }

    // Recursive-descent parser. Recursion is bounded by kMaxDepth.
    class Parser {
    public:
        Parser(std::string_view input, std::string* error)
            : in_(input), error_(error) {
            if (error_ != nullptr) {
                error_->clear();
            }
        }

        bool parseDocument(Value& out);

    private:
        struct DepthScope {
            explicit DepthScope(int& depth) : depth_(depth) { ++depth_; }
            ~DepthScope() { --depth_; }
            DepthScope(const DepthScope&) = delete;
            DepthScope& operator=(const DepthScope&) = delete;

            int& depth_;
        };

        bool fail(const char* message);
        bool atEnd() const { return pos_ >= in_.size(); }
        char peek() const { return in_[pos_]; }
        void skipWhitespace();
        bool parseValue(Value& out);
        bool parseObject(Value& out);
        bool parseArray(Value& out);
        bool parseString(std::string& out);
        bool parseNumber(Value& out);
        bool parseLiteral(std::string_view literal);
        bool parseHex4(unsigned& out);
        static void appendUtf8(std::string& out, unsigned codePoint);

        std::string_view in_;
        std::size_t pos_ = 0;
        int depth_ = 0;
        std::size_t nodes_ = 0;
        std::string* error_;
    };

    bool Parser::fail(const char* message) {
        if (error_ != nullptr) {
            *error_ = message;
            *error_ += " at offset ";
            *error_ += std::to_string(pos_);
        }
        return false;
    }

    void Parser::skipWhitespace() {
        while (!atEnd()) {
            const char c = in_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool Parser::parseDocument(Value& out) {
        if (in_.size() > kMaxInputBytes) {
            return fail("document exceeds the 65536 byte limit");
        }

        skipWhitespace();
        if (atEnd()) {
            return fail("empty document");
        }

        Value parsed;
        if (!parseValue(parsed)) {
            return false;
        }

        skipWhitespace();
        if (!atEnd()) {
            return fail("trailing characters after the document");
        }

        out = std::move(parsed);
        return true;
    }

    bool Parser::parseValue(Value& out) {
        if(++nodes_ > kMaxNodes) {
            return fail("document has too many values");
        }

        if (atEnd()) {
            return fail("unexpected end of input");
        }

        switch (peek()) {
            case '{':
                return parseObject(out);
            case '[':
                return parseArray(out);
            case '"':
                out.type = Value::Type::String;
                return parseString(out.stringValue);
            case 't':
                if (!parseLiteral("true")) {
                    return false;
                }
                out.type = Value::Type::Bool;
                out.boolValue = true;
                return true;
            case 'f':
                if (!parseLiteral("false")) {
                    return false;
                }
                out.type = Value::Type::Bool;
                out.boolValue = false;
                return true;
            case 'n':
                if (!parseLiteral("null")) {
                    return false;
                }
                out.type = Value::Type::Null;
                return true;
            default:
                return parseNumber(out);
        }
    }

    bool Parser::parseObject(Value& out) {
        if (depth_ >= kMaxDepth) {
            return fail("maximum nesting depth exceeded");
        }
        const DepthScope scope(depth_);

        ++pos_; // consume '{'
        Value result;
        result.type = Value::Type::Object;

        skipWhitespace();
        if (!atEnd() && peek() == '}') {
            ++pos_;
            out = std::move(result);
            return true;
        }

        for (;;) {
            skipWhitespace();
            if (atEnd() || peek() != '"') {
                return fail("expected an object key");
            }

            std::string key;
            if (!parseString(key)) {
                return false;
            }

            skipWhitespace();
            if (atEnd() || peek() != ':') {
                return fail("expected ':' after an object key");
            }
            ++pos_;

            skipWhitespace();
            Value member;
            if (!parseValue(member)) {
                return false;
            }
            result.objectValue.emplace_back(std::move(key), std::move(member));

            skipWhitespace();
            if (atEnd()) {
                return fail("unterminated object");
            }
            const char c = peek();
            if (c == ',') {
                ++pos_;
                continue;
            }
            if (c == '}') {
                ++pos_;
                out = std::move(result);
                return true;
            }
            return fail("expected ',' or '}' in an object");
        }
    }

    bool Parser::parseArray(Value& out) {
        if (depth_ >= kMaxDepth) {
            return fail("maximum nesting depth exceeded");
        }
        const DepthScope scope(depth_);

        ++pos_; // consume '['
        Value result;
        result.type = Value::Type::Array;

        skipWhitespace();
        if (!atEnd() && peek() == ']') {
            ++pos_;
            out = std::move(result);
            return true;
        }

        for (;;) {
            skipWhitespace();
            if (atEnd()) {
                return fail("unterminated array");
            }

            Value element;
            if (!parseValue(element)) {
                return false;
            }
            result.arrayValue.push_back(std::move(element));

            skipWhitespace();
            if (atEnd()) {
                return fail("unterminated array");
            }
            const char c = peek();
            if (c == ',') {
                ++pos_;
                continue;
            }
            if (c == ']') {
                ++pos_;
                out = std::move(result);
                return true;
            }
            return fail("expected ',' or ']' in an array");
        }
    }

    bool Parser::parseString(std::string& out) {
        ++pos_; // consume the opening quote

        std::string result;
        for (;;) {
            if (atEnd()) {
                return fail("unterminated string");
            }

            const unsigned char c = static_cast<unsigned char>(in_[pos_]);
            if (c == '"') {
                ++pos_;
                out = std::move(result);
                return true;
            }

            if (c == '\\') {
                ++pos_;
                if (atEnd()) {
                    return fail("unterminated escape sequence");
                }

                const char escape = in_[pos_++];
                switch (escape) {
                    case '"':  result += '"';  break;
                    case '\\': result += '\\'; break;
                    case '/':  result += '/';  break;
                    case 'b':  result += '\b'; break;
                    case 'f':  result += '\f'; break;
                    case 'n':  result += '\n'; break;
                    case 'r':  result += '\r'; break;
                    case 't':  result += '\t'; break;
                    case 'u': {
                        unsigned codePoint = 0;
                        if (!parseHex4(codePoint)) {
                            return false;
                        }

                        if (codePoint >= 0xd800 && codePoint <= 0xdbff) {
                            // High surrogate: a matching low surrogate must follow.
                            if (in_.size() - pos_ < 2 || in_[pos_] != '\\' || in_[pos_ + 1] != 'u') {
                                return fail("unpaired UTF-16 high surrogate");
                            }
                            pos_ += 2;

                            unsigned low = 0;
                            if (!parseHex4(low)) {
                                return false;
                            }
                            if (low < 0xdc00 || low > 0xdfff) {
                                return fail("invalid UTF-16 low surrogate");
                            }
                            codePoint = 0x10000 + ((codePoint - 0xd800) << 10) + (low - 0xdc00);
                        } else if (codePoint >= 0xdc00 && codePoint <= 0xdfff) {
                            return fail("unpaired UTF-16 low surrogate");
                        }

                        appendUtf8(result, codePoint);
                        break;
                    }
                    default:
                        return fail("invalid escape sequence");
                }
                continue;
            }

            if (c < 0x20) {
                return fail("unescaped control character in string");
            }

            // UTF-8 bytes are passed through unchanged.
            result += static_cast<char>(c);
            ++pos_;
        }
    }

    bool Parser::parseNumber(Value& out) {
        const std::size_t start = pos_;

        if (!atEnd() && peek() == '-') {
            ++pos_;
        }

        if (atEnd()) {
            return fail("invalid number");
        }

        if (peek() == '0') {
            ++pos_;
        } else if (peek() >= '1' && peek() <= '9') {
            while (!atEnd() && isDigit(peek())) {
                ++pos_;
            }
        } else {
            return fail("invalid number");
        }

        if (!atEnd() && peek() == '.') {
            ++pos_;
            if (atEnd() || !isDigit(peek())) {
                return fail("invalid number: expected a digit after '.'");
            }
            while (!atEnd() && isDigit(peek())) {
                ++pos_;
            }
        }

        if (!atEnd() && (peek() == 'e' || peek() == 'E')) {
            ++pos_;
            if (!atEnd() && (peek() == '+' || peek() == '-')) {
                ++pos_;
            }
            if (atEnd() || !isDigit(peek())) {
                return fail("invalid number: expected a digit in the exponent");
            }
            while (!atEnd() && isDigit(peek())) {
                ++pos_;
            }
        }

        double number = 0.0;
        const auto result = std::from_chars(in_.data() + start, in_.data() + pos_, number);
        if (result.ec != std::errc() || result.ptr != in_.data() + pos_) {
            return fail("number out of range");
        }

        out.type = Value::Type::Number;
        out.numberValue = number;
        return true;
    }

    bool Parser::parseLiteral(std::string_view literal) {
        if (in_.size() - pos_ < literal.size()) {
            return fail("truncated literal");
        }
        if (in_.compare(pos_, literal.size(), literal) != 0) {
            return fail("invalid literal");
        }
        pos_ += literal.size();
        return true;
    }

    bool Parser::parseHex4(unsigned& out) {
        if (in_.size() - pos_ < 4) {
            return fail("truncated \\u escape");
        }

        unsigned value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = in_[pos_ + static_cast<std::size_t>(i)];
            unsigned digit = 0;
            if (c >= '0' && c <= '9') {
                digit = static_cast<unsigned>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                digit = static_cast<unsigned>(c - 'a') + 10;
            } else if (c >= 'A' && c <= 'F') {
                digit = static_cast<unsigned>(c - 'A') + 10;
            } else {
                return fail("invalid \\u escape");
            }
            value = (value << 4) | digit;
        }

        pos_ += 4;
        out = value;
        return true;
    }

    void Parser::appendUtf8(std::string& out, unsigned codePoint) {
        if (codePoint < 0x80) {
            out += static_cast<char>(codePoint);
        } else if (codePoint < 0x800) {
            out += static_cast<char>(0xc0 | (codePoint >> 6));
            out += static_cast<char>(0x80 | (codePoint & 0x3f));
        } else if (codePoint < 0x10000) {
            out += static_cast<char>(0xe0 | (codePoint >> 12));
            out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3f));
            out += static_cast<char>(0x80 | (codePoint & 0x3f));
        } else {
            out += static_cast<char>(0xf0 | (codePoint >> 18));
            out += static_cast<char>(0x80 | ((codePoint >> 12) & 0x3f));
            out += static_cast<char>(0x80 | ((codePoint >> 6) & 0x3f));
            out += static_cast<char>(0x80 | (codePoint & 0x3f));
        }
    }

} // namespace

    // ---------------------------------------------------------------------
    // Writer
    // ---------------------------------------------------------------------

    bool Writer::beforeValue() {
        if (!ok_) {
            return false;
        }

        if (stack_.empty()) {
            if (rootWritten_) {
                ok_ = false;
                return false;
            }
            rootWritten_ = true;
            return true;
        }

        Frame& frame = stack_.back();
        if (frame.isObject) {
            if (!expectingValue_) {
                ok_ = false;
                return false;
            }
            expectingValue_ = false;
            ++frame.count;
            return true;
        }

        if (expectingValue_) {
            ok_ = false;
            return false;
        }
        if (frame.count > 0) {
            buffer_ += ',';
        }
        ++frame.count;
        return true;
    }

    Writer& Writer::beginObject() {
        if (!beforeValue()) {
            return *this;
        }
        buffer_ += '{';
        stack_.push_back(Frame{true, 0});
        return *this;
    }

    Writer& Writer::endObject() {
        if (!ok_) {
            return *this;
        }
        if (stack_.empty() || !stack_.back().isObject || expectingValue_) {
            ok_ = false;
            return *this;
        }
        stack_.pop_back();
        buffer_ += '}';
        return *this;
    }

    Writer& Writer::beginArray() {
        if (!beforeValue()) {
            return *this;
        }
        buffer_ += '[';
        stack_.push_back(Frame{false, 0});
        return *this;
    }

    Writer& Writer::endArray() {
        if (!ok_) {
            return *this;
        }
        if (stack_.empty() || stack_.back().isObject || expectingValue_) {
            ok_ = false;
            return *this;
        }
        stack_.pop_back();
        buffer_ += ']';
        return *this;
    }

    Writer& Writer::key(std::string_view name) {
        if (!ok_) {
            return *this;
        }
        if (stack_.empty() || !stack_.back().isObject || expectingValue_) {
            ok_ = false;
            return *this;
        }

        Frame& frame = stack_.back();
        if (frame.count > 0) {
            buffer_ += ',';
        }
        appendEscaped(buffer_, name);
        buffer_ += ':';
        expectingValue_ = true;
        return *this;
    }

    Writer& Writer::value(std::string_view text) {
        if (!beforeValue()) {
            return *this;
        }
        appendEscaped(buffer_, text);
        return *this;
    }

    Writer& Writer::value(const char* text) {
        if (text == nullptr) {
            return nullValue();
        }
        return value(std::string_view(text));
    }

    Writer& Writer::value(long long number) {
        if (!beforeValue()) {
            return *this;
        }
        appendInteger(buffer_, number);
        return *this;
    }

    Writer& Writer::value(unsigned long long number) {
        if (!beforeValue()) {
            return *this;
        }
        appendInteger(buffer_, number);
        return *this;
    }

    Writer& Writer::value(int number) {
        if (!beforeValue()) {
            return *this;
        }
        appendInteger(buffer_, number);
        return *this;
    }

    Writer& Writer::value(unsigned int number) {
        if (!beforeValue()) {
            return *this;
        }
        appendInteger(buffer_, number);
        return *this;
    }

    Writer& Writer::value(bool flag) {
        if (!beforeValue()) {
            return *this;
        }
        buffer_ += flag ? "true" : "false";
        return *this;
    }

    Writer& Writer::valueDouble(double number) {
        if (!beforeValue()) {
            return *this;
        }
        appendDouble(buffer_, number);
        return *this;
    }

    Writer& Writer::nullValue() {
        if (!beforeValue()) {
            return *this;
        }
        buffer_ += "null";
        return *this;
    }

    const std::string& Writer::str() const {
        return buffer_;
    }

    bool Writer::ok() const {
        return ok_ && stack_.empty();
    }

    // ---------------------------------------------------------------------
    // Value
    // ---------------------------------------------------------------------

    bool Value::isObject() const {
        return type == Type::Object;
    }

    bool Value::isArray() const {
        return type == Type::Array;
    }

    bool Value::isString() const {
        return type == Type::String;
    }

    bool Value::isNumber() const {
        return type == Type::Number;
    }

    const Value* Value::get(std::string_view key) const {
        if (type != Type::Object) {
            return nullptr;
        }
        // Last member wins when a name is duplicated.
        for (auto it = objectValue.rbegin(); it != objectValue.rend(); ++it) {
            if (it->first == key) {
                return &it->second;
            }
        }
        return nullptr;
    }

    std::string Value::getString(std::string_view key, std::string_view fallback) const {
        const Value* member = get(key);
        if (member == nullptr || !member->isString()) {
            return std::string(fallback);
        }
        return member->stringValue;
    }

    long long Value::getInt(std::string_view key, long long fallback) const {
        const Value* member = get(key);
        if (member == nullptr || !member->isNumber()) {
            return fallback;
        }

        // 2^63 is exactly representable; the upper bound is exclusive because
        // LLONG_MAX itself is not representable as a double.
        constexpr double kTwoTo63 = 9223372036854775808.0;
        const double number = member->numberValue;
        if (!(number >= -kTwoTo63 && number < kTwoTo63)) {
            return fallback;
        }
        if (number != std::trunc(number)) {
            return fallback;
        }
        return static_cast<long long>(number);
    }

    bool Value::getBool(std::string_view key, bool fallback) const {
        const Value* member = get(key);
        if (member == nullptr || member->type != Type::Bool) {
            return fallback;
        }
        return member->boolValue;
    }

    // ---------------------------------------------------------------------
    // parse
    // ---------------------------------------------------------------------

    bool parse(std::string_view input, Value& out, std::string* error) {
        Parser parser(input, error);
        Value parsed;
        if (!parser.parseDocument(parsed)) {
            out = Value{};
            return false;
        }
        out = std::move(parsed);
        return true;
    }

} // namespace alefbet::pctrl::bridge::json
