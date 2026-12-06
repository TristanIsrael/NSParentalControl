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

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace alefbet::pctrl::bridge::json {

    /*! @brief Maximum accepted JSON document size, in bytes (64 KiB).
      *
      * parse() rejects any input larger than this value.
      */
    inline constexpr std::size_t kMaxInputBytes = 64 * 1024;

    /*! @brief Maximum nesting depth of objects and arrays accepted by parse().
      *
      * A document nested deeper than this value is rejected.
      */
    inline constexpr int kMaxDepth = 32;

    /*! @brief Maximum number of values accepted in a single document (2048).
      *
      * The root value, every object member and every array element count as one
      * value. This bounds the memory that a small document can make the parser
      * allocate, so a compact array of thousands of numbers cannot exhaust the
      * sysmodule heap.
      */
    inline constexpr std::size_t kMaxNodes = 2048;

    /*! @brief Incremental JSON text writer (append only).
      *
      * The writer produces compact JSON (no whitespace) and inserts the commas,
      * quotes and colons automatically. Calls are chained:
      * @code
      * json::Writer writer;
      * writer.beginObject().key("limit").value(120).endObject();
      * @endcode
      *
      * Invalid sequences (unbalanced containers, a key without a value, a value
      * without a key, a second root value) never crash: they set ok() to false
      * and all further calls are ignored. Insertion order is preserved.
      */
    class Writer {
    public:
        /*! @brief Appends `{` and opens an object. */
        Writer& beginObject();

        /*! @brief Appends `}` and closes the current object.
          *
          * Fails if the current container is not an object or if a key is still
          * waiting for its value.
          */
        Writer& endObject();

        /*! @brief Appends `[` and opens an array. */
        Writer& beginArray();

        /*! @brief Appends `]` and closes the current array.
          *
          * Fails if the current container is not an array.
          */
        Writer& endArray();

        /*! @brief Appends an object member name (quoted and escaped).
          *
          * Only valid directly inside an object, and must be followed by exactly
          * one value.
          *
          * @param name Member name to write.
          */
        Writer& key(std::string_view name);

        /*! @brief Appends a JSON string (quoted and escaped).
          *
          * Escapes `"`, `\`, the control characters below 0x20 (as `\b`,
          * `\f`, `\n`, `\r`, `\t` or `\u00XX`) and passes UTF-8 bytes
          * through unchanged.
          *
          * @param text String contents to write.
          */
        Writer& value(std::string_view text);

        /*! @brief Appends a JSON string (quoted and escaped).
          *
          * @param text String contents to write; a null pointer writes `null`.
          */
        Writer& value(const char* text);

        /*! @brief Appends an integer number. */
        Writer& value(long long number);

        /*! @brief Appends an unsigned integer number. */
        Writer& value(unsigned long long number);

        /*! @brief Appends an integer number. */
        Writer& value(int number);

        /*! @brief Appends an unsigned integer number. */
        Writer& value(unsigned int number);

        /*! @brief Appends `true` or `false`. */
        Writer& value(bool flag);

        /*! @brief Appends a floating point number.
          *
          * Uses the shortest representation that round-trips. Non-finite values
          * (NaN, infinities) are not representable in JSON and are written as
          * `null`.
          *
          * @param number Number to write.
          */
        Writer& valueDouble(double number);

        /*! @brief Appends `null`. */
        Writer& nullValue();

        /*! @brief Returns the JSON text written so far.
          *
          * The text is only a complete document when ok() is true.
          */
        const std::string& str() const;

        /*! @brief Returns false if the calls were not balanced or if a key is missing.
          *
          * Also returns false while a container is still open, since the document
          * is incomplete at that point.
          */
        bool ok() const;

    private:
        struct Frame {
            bool isObject = false;
            std::size_t count = 0;
        };

        /*! @brief Writes the separator required before a value and validates the context.
          *
          * @return true if a value may be written at the current position.
          */
        bool beforeValue();

        std::string buffer_;
        bool ok_ = true;
        bool expectingValue_ = false;
        bool rootWritten_ = false;
        std::vector<Frame> stack_;
    };

    /*! @brief Parsed JSON value.
      *
      * The active member depends on type: boolValue for Bool, numberValue for
      * Number, stringValue for String, arrayValue for Array and objectValue for
      * Object.
      */
    class Value {
    public:
        /*! @brief JSON value kind. */
        enum class Type { Null, Bool, Number, String, Array, Object };

        Type type = Type::Null;                              ///< Kind of this value.
        bool boolValue = false;                              ///< Valid when type is Bool.
        double numberValue = 0.0;                            ///< Valid when type is Number.
        std::string stringValue;                             ///< Valid when type is String.
        std::vector<Value> arrayValue;                       ///< Valid when type is Array.
        std::vector<std::pair<std::string, Value>> objectValue; ///< Valid when type is Object.

        /*! @brief Returns true if this value is an object. */
        bool isObject() const;

        /*! @brief Returns true if this value is an array. */
        bool isArray() const;

        /*! @brief Returns true if this value is a string. */
        bool isString() const;

        /*! @brief Returns true if this value is a number. */
        bool isNumber() const;

        /*! @brief Returns the member with the given name.
          *
          * When a name appears several times in the same object, the last member
          * wins.
          *
          * @param key Member name.
          * @return Pointer to the member, or nullptr if this value is not an
          *         object or the member is absent.
          */
        const Value* get(std::string_view key) const;

        /*! @brief Returns the string member with the given name.
          *
          * @param key Member name.
          * @param fallback Value returned if the member is absent or not a string.
          */
        std::string getString(std::string_view key, std::string_view fallback = "") const;

        /*! @brief Returns the integral number member with the given name.
          *
          * Non-integral numbers, numbers outside the `long long` range, and
          * members that are absent or not numbers all return the fallback.
          *
          * @param key Member name.
          * @param fallback Value returned when no integral number is available.
          */
        long long getInt(std::string_view key, long long fallback = 0) const;

        /*! @brief Returns the boolean member with the given name.
          *
          * @param key Member name.
          * @param fallback Value returned if the member is absent or not a boolean.
          */
        bool getBool(std::string_view key, bool fallback = false) const;
    };

    /*! @brief Parses a complete JSON document.
      *
      * Accepts objects, arrays, strings, numbers, `true`, `false` and `null`.
      * Supports `\uXXXX` escapes (including UTF-16 surrogate pairs, encoded as
      * UTF-8), rejects trailing non-whitespace characters, documents larger than
      * kMaxInputBytes, documents with more than kMaxNodes values, and containers
      * nested deeper than kMaxDepth.
      *
      * @param input Complete JSON document.
      * @param out Receives the parsed value on success. On failure it is reset to
      *        a null value.
      * @param error Optional; receives a human-readable reason on failure and is
      *        cleared on success.
      * @return true on success, false on any syntax error.
      */
    bool parse(std::string_view input, Value& out, std::string* error = nullptr);

}
