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

#include "test_framework.h"
#include "bridge/json.h"

#include <cstddef>
#include <limits>
#include <string>

using namespace alefbet::pctrl::bridge::json;

// ---------------------------------------------------------------------------
// Writer: valid documents
// ---------------------------------------------------------------------------

TEST(writer_empty_object) {
    Writer writer;
    writer.beginObject().endObject();
    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("{}"));
}

TEST(writer_empty_array) {
    Writer writer;
    writer.beginArray().endArray();
    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("[]"));
}

TEST(writer_object_members) {
    Writer writer;
    writer.beginObject();
    writer.key("limit").value(120);
    writer.key("name").value("child");
    writer.key("enabled").value(true);
    writer.key("none").nullValue();
    writer.endObject();

    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("{\"limit\":120,\"name\":\"child\",\"enabled\":true,\"none\":null}"));
}

TEST(writer_array_values) {
    Writer writer;
    writer.beginArray().value(1).value(2u).value(3).endArray();
    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("[1,2,3]"));
}

TEST(writer_nested_containers) {
    Writer writer;
    writer.beginObject()
        .key("a")
        .beginArray()
            .beginObject()
                .key("b").value(true)
            .endObject()
            .beginArray().endArray()
        .endArray()
        .key("c").nullValue()
    .endObject();

    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("{\"a\":[{\"b\":true},[]],\"c\":null}"));
}

TEST(writer_escapes_special_characters) {
    const std::string input = std::string("q\"b\\n\n\t\r\b\f\x01Z");

    Writer writer;
    writer.value(input);

    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("\"q\\\"b\\\\n\\n\\t\\r\\b\\f\\u0001Z\""));
}

TEST(writer_escapes_keys) {
    Writer writer;
    writer.beginObject().key("a\"b\\c").value(1).endObject();
    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("{\"a\\\"b\\\\c\":1}"));
}

TEST(writer_passes_utf8_through) {
    Writer writer;
    writer.value(std::string("\xC3\xA9"));
    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("\"" "\xC3\xA9" "\""));
}

TEST(writer_integers) {
    Writer writer;
    writer.beginArray();
    writer.value(-9223372036854775807LL - 1);
    writer.value(0);
    writer.value(18446744073709551615ULL);
    writer.endArray();

    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("[-9223372036854775808,0,18446744073709551615]"));
}

TEST(writer_doubles) {
    Writer writer;
    writer.beginArray().valueDouble(1.5).valueDouble(-2.25).valueDouble(0.1).endArray();
    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("[1.5,-2.25,0.1]"));
}

TEST(writer_non_finite_doubles_become_null) {
    Writer writer;
    writer.beginArray()
        .valueDouble(std::numeric_limits<double>::infinity())
        .valueDouble(-std::numeric_limits<double>::infinity())
        .valueDouble(std::numeric_limits<double>::quiet_NaN())
    .endArray();

    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("[null,null,null]"));
}

TEST(writer_null_c_string) {
    Writer writer;
    writer.beginArray().value(static_cast<const char*>(nullptr)).endArray();
    CHECK_TRUE(writer.ok());
    CHECK_EQ(writer.str(), std::string("[null]"));
}

// ---------------------------------------------------------------------------
// Writer: invalid sequences fail without crashing
// ---------------------------------------------------------------------------

TEST(writer_open_container_is_not_ok) {
    Writer writer;
    writer.beginObject();
    CHECK_TRUE(!writer.ok());
    writer.endObject();
    CHECK_TRUE(writer.ok());
}

TEST(writer_mismatched_end) {
    Writer writer;
    writer.beginObject().endArray();
    CHECK_TRUE(!writer.ok());
}

TEST(writer_end_without_open) {
    Writer writer;
    writer.endObject();
    CHECK_TRUE(!writer.ok());
}

TEST(writer_value_without_key) {
    Writer writer;
    writer.beginObject().value(1);
    CHECK_TRUE(!writer.ok());
}

TEST(writer_key_without_value) {
    Writer writer;
    writer.beginObject().key("a").endObject();
    CHECK_TRUE(!writer.ok());
}

TEST(writer_key_outside_object) {
    Writer writer;
    writer.key("a");
    CHECK_TRUE(!writer.ok());

    Writer arrayWriter;
    arrayWriter.beginArray().key("a");
    CHECK_TRUE(!arrayWriter.ok());
}

TEST(writer_two_root_values) {
    Writer writer;
    writer.value(1).value(2);
    CHECK_TRUE(!writer.ok());
    CHECK_EQ(writer.str(), std::string("1"));
}

// ---------------------------------------------------------------------------
// Parser: valid documents
// ---------------------------------------------------------------------------

TEST(parser_empty_object_and_array) {
    Value value;
    CHECK_TRUE(parse("{}", value));
    CHECK_TRUE(value.isObject());
    CHECK_EQ(value.objectValue.size(), static_cast<std::size_t>(0));

    CHECK_TRUE(parse("[]", value));
    CHECK_TRUE(value.isArray());
    CHECK_EQ(value.arrayValue.size(), static_cast<std::size_t>(0));
}

TEST(parser_root_primitives) {
    Value value;

    CHECK_TRUE(parse(" 42 ", value));
    CHECK_TRUE(value.isNumber());
    CHECK_EQ(value.numberValue, 42.0);

    CHECK_TRUE(parse("\"hi\"", value));
    CHECK_TRUE(value.isString());
    CHECK_EQ(value.stringValue, std::string("hi"));

    CHECK_TRUE(parse("true", value));
    CHECK_TRUE(value.type == Value::Type::Bool);
    CHECK_TRUE(value.boolValue);

    CHECK_TRUE(parse("false", value));
    CHECK_TRUE(value.type == Value::Type::Bool);
    CHECK_TRUE(!value.boolValue);

    CHECK_TRUE(parse("null", value));
    CHECK_TRUE(value.type == Value::Type::Null);
}

TEST(parser_whitespace_is_ignored) {
    Value value;
    CHECK_TRUE(parse(" \t\r\n { \"a\" : [ 1 , 2 ] } \n", value));
    CHECK_TRUE(value.isObject());
    CHECK_EQ(value.getInt("a", -1), -1LL);

    const Value* array = value.get("a");
    CHECK_TRUE(array != nullptr);
    CHECK_TRUE(array->isArray());
    CHECK_EQ(array->arrayValue.size(), static_cast<std::size_t>(2));
}

TEST(parser_string_escapes) {
    Value value;
    CHECK_TRUE(parse(R"json("\"\\\/\b\f\n\r\t")json", value));
    CHECK_TRUE(value.isString());
    CHECK_EQ(value.stringValue, std::string("\"\\/\b\f\n\r\t"));
}

TEST(parser_unicode_escapes) {
    Value value;
    CHECK_TRUE(parse(R"json("\u00e9\u4e2d\u0041")json", value));
    CHECK_TRUE(value.isString());
    CHECK_EQ(value.stringValue, std::string("\xC3\xA9" "\xE4\xB8\xAD" "A"));
}

TEST(parser_unicode_escape_nul) {
    Value value;
    CHECK_TRUE(parse(R"json("\u0000")json", value));
    CHECK_TRUE(value.isString());
    CHECK_EQ(value.stringValue.size(), static_cast<std::size_t>(1));
    CHECK_EQ(static_cast<int>(value.stringValue[0]), 0);
}

TEST(parser_surrogate_pair) {
    Value value;
    CHECK_TRUE(parse(R"json("\ud83d\ude00")json", value));
    CHECK_TRUE(value.isString());
    CHECK_EQ(value.stringValue, std::string("\xF0\x9F\x98\x80"));
}

TEST(parser_surrogate_pair_uppercase) {
    Value value;
    CHECK_TRUE(parse(R"json("\uD83D\uDE00")json", value));
    CHECK_EQ(value.stringValue, std::string("\xF0\x9F\x98\x80"));
}

TEST(parser_utf8_passthrough) {
    Value value;
    CHECK_TRUE(parse("\"" "\xC3\xA9" "\"", value));
    CHECK_TRUE(value.isString());
    CHECK_EQ(value.stringValue, std::string("\xC3\xA9"));
}

TEST(parser_nested_round_trip) {
    const std::string tricky = std::string("quote\" slash\\ tab\t nl\n ctrl\x01") + "\xC3\xA9";

    Writer writer;
    writer.beginObject()
        .key("text").value(tricky)
        .key("n").value(-5)
        .key("nested").beginObject()
            .key("list").beginArray().value(1).value(2).endArray()
        .endObject()
    .endObject();
    CHECK_TRUE(writer.ok());

    Value value;
    std::string error = "stale";
    CHECK_TRUE(parse(writer.str(), value, &error));
    CHECK_TRUE(error.empty());
    CHECK_TRUE(value.isObject());
    CHECK_EQ(value.getString("text"), tricky);
    CHECK_EQ(value.getInt("n"), -5LL);

    const Value* nested = value.get("nested");
    CHECK_TRUE(nested != nullptr);
    CHECK_TRUE(nested->isObject());
    CHECK_EQ(nested->getInt("list", 0), 0LL);
    const Value* list = nested->get("list");
    CHECK_TRUE(list != nullptr);
    CHECK_TRUE(list->isArray());
    CHECK_EQ(list->arrayValue.size(), static_cast<std::size_t>(2));
}

// ---------------------------------------------------------------------------
// Parser: invalid documents
// ---------------------------------------------------------------------------

TEST(parser_empty_document_is_rejected) {
    Value value;
    std::string error;

    CHECK_TRUE(!parse("", value, &error));
    CHECK_TRUE(!error.empty());

    CHECK_TRUE(!parse(" \t\r\n ", value, &error));
    CHECK_TRUE(!error.empty());
}

TEST(parser_invalid_documents) {
    const char* documents[] = {
        "{",
        "[",
        "{\"a\":}",
        "{\"a\" 1}",
        "[1,]",
        "[,1]",
        "{\"a\":1,}",
        "{\"a\":1]",
        "[1}",
        "tru",
        "fals",
        "nul",
        "True",
        "+1",
        "01",
        "1.",
        ".5",
        "-",
        "--1",
        "1e",
        "1e+",
        "'a'",
        "\"abc",
        "\"a\nb\"",
        "{\"a\":1} x",
        "[] []",
        "null null",
    };

    for (const char* document : documents) {
        Value value;
        std::string error;
        CHECK_TRUE(!parse(document, value, &error));
        CHECK_TRUE(!error.empty());
    }
}

TEST(parser_invalid_escapes) {
    const char* documents[] = {
        R"json("\q")json",
        R"json("\u12")json",
        R"json("\uZZZZ")json",
        R"json("\ud83d")json",
        R"json("\ude00")json",
        R"json("\ud83d\u0041")json",
        R"json("\ud83d\ud83d")json",
    };

    for (const char* document : documents) {
        Value value;
        std::string error;
        CHECK_TRUE(!parse(document, value, &error));
        CHECK_TRUE(!error.empty());
    }
}

TEST(parser_truncated_input) {
    const char* documents[] = {
        "{\"a\":[1,2",
        "{\"a\":",
        "[1,2",
        "\"abc",
        "-",
        "{\"a\":\"x",
    };

    for (const char* document : documents) {
        Value value;
        CHECK_TRUE(!parse(document, value));
    }
}

TEST(parser_trailing_garbage) {
    Value value;
    CHECK_TRUE(!parse(R"json({"a":1} x)json", value));
    CHECK_TRUE(!parse("1 2", value));
    CHECK_TRUE(!parse("true false", value));
    CHECK_TRUE(parse(R"json({"a":1})json", value));
}

TEST(parser_depth_limit) {
    Value value;

    const std::string atLimit = std::string(kMaxDepth, '[') + "0" + std::string(kMaxDepth, ']');
    CHECK_TRUE(parse(atLimit, value));
    CHECK_TRUE(value.isArray());

    const std::string beyondLimit = std::string(kMaxDepth + 1, '[') + "0" + std::string(kMaxDepth + 1, ']');
    CHECK_TRUE(!parse(beyondLimit, value));

    std::string deepObject;
    for (int i = 0; i < kMaxDepth + 1; ++i) {
        deepObject += "{\"a\":";
    }
    deepObject += '0';
    for (int i = 0; i < kMaxDepth + 1; ++i) {
        deepObject += '}';
    }
    CHECK_TRUE(!parse(deepObject, value));
}

TEST(parser_number_overflow_is_rejected) {
    Value value;
    CHECK_TRUE(!parse("1e999", value));
    CHECK_TRUE(!parse("-1e999", value));
    CHECK_TRUE(parse("1e2", value));
    CHECK_EQ(value.numberValue, 100.0);
}

TEST(parser_duplicate_keys_last_wins) {
    Value value;
    CHECK_TRUE(parse(R"json({"a":1,"a":2})json", value));
    CHECK_EQ(value.getInt("a"), 2LL);
}

TEST(parser_failure_resets_output) {
    Value value;
    CHECK_TRUE(parse("true", value));
    CHECK_TRUE(value.type == Value::Type::Bool);

    std::string error;
    CHECK_TRUE(!parse("{", value, &error));
    CHECK_TRUE(value.type == Value::Type::Null);
    CHECK_TRUE(!error.empty());
}

// ---------------------------------------------------------------------------
// Value accessors
// ---------------------------------------------------------------------------

TEST(value_integer_extraction) {
    Value value;
    CHECK_TRUE(parse(R"json({"n":42,"neg":-7,"frac":1.5,"exp":1e2,"str":"5","flag":true})json", value));

    CHECK_EQ(value.getInt("n"), 42LL);
    CHECK_EQ(value.getInt("neg"), -7LL);
    CHECK_EQ(value.getInt("frac", -1), -1LL);
    CHECK_EQ(value.getInt("exp"), 100LL);
    CHECK_EQ(value.getInt("str", 8), 8LL);
    CHECK_EQ(value.getInt("flag", 9), 9LL);
    CHECK_EQ(value.getInt("missing", 10), 10LL);
    CHECK_EQ(value.getInt("n", 0), 42LL);
}

TEST(value_accessors) {
    Value value;
    CHECK_TRUE(parse(R"json({"s":"text","b":true,"o":{"k":1}})json", value));

    CHECK_EQ(value.getString("s"), std::string("text"));
    CHECK_EQ(value.getString("missing", "fallback"), std::string("fallback"));
    CHECK_EQ(value.getString("b", "fallback"), std::string("fallback"));
    CHECK_TRUE(value.getBool("b"));
    CHECK_TRUE(!value.getBool("s", false));
    CHECK_TRUE(value.getBool("missing", true));

    const Value* object = value.get("o");
    CHECK_TRUE(object != nullptr);
    CHECK_TRUE(object->isObject());
    CHECK_TRUE(!object->isArray());
    CHECK_TRUE(!object->isString());
    CHECK_TRUE(!object->isNumber());
    CHECK_TRUE(object->get("k") != nullptr);
    CHECK_TRUE(object->get("missing") == nullptr);

    Value number;
    CHECK_TRUE(parse("3", number));
    CHECK_TRUE(number.get("k") == nullptr);
    CHECK_EQ(number.getString("k", "none"), std::string("none"));
    CHECK_EQ(number.getInt("k", 4), 4LL);
    CHECK_TRUE(number.getBool("k", true));
}

// ---------------------------------------------------------------------------
// Size limits
// ---------------------------------------------------------------------------

TEST(parser_size_cap) {
    Value value;

    const std::string atCap = "\"" + std::string(kMaxInputBytes - 2, 'a') + "\"";
    CHECK_EQ(atCap.size(), kMaxInputBytes);
    CHECK_TRUE(parse(atCap, value));
    CHECK_TRUE(value.isString());
    CHECK_EQ(value.stringValue.size(), kMaxInputBytes - 2);

    const std::string overCap = "\"" + std::string(kMaxInputBytes - 1, 'a') + "\"";
    CHECK_EQ(overCap.size(), kMaxInputBytes + 1);

    std::string error;
    CHECK_TRUE(!parse(overCap, value, &error));
    CHECK_TRUE(!error.empty());
}

TEST(parser_big_valid_document) {
    Writer writer;
    writer.beginObject();
    for (int i = 0; i < 2000; ++i) {
        writer.key("k" + std::to_string(i)).value(i);
    }
    writer.endObject();

    CHECK_TRUE(writer.ok());
    CHECK_TRUE(writer.str().size() < kMaxInputBytes);

    Value value;
    CHECK_TRUE(parse(writer.str(), value));
    CHECK_TRUE(value.isObject());
    CHECK_EQ(value.objectValue.size(), static_cast<std::size_t>(2000));
    CHECK_EQ(value.getInt("k0"), 0LL);
    CHECK_EQ(value.getInt("k1999"), 1999LL);
}

TEST(parser_node_limit) {
    Value value;

    // The root array counts as one value, so kMaxNodes - 1 elements fit.
    const std::size_t elementsAtLimit = kMaxNodes - 1;
    std::string atLimit = "[";
    for (std::size_t i = 0; i < elementsAtLimit; ++i) {
        if (i > 0) {
            atLimit += ',';
        }
        atLimit += '0';
    }
    atLimit += ']';

    CHECK_TRUE(parse(atLimit, value));
    CHECK_TRUE(value.isArray());
    CHECK_EQ(value.arrayValue.size(), elementsAtLimit);

    // One more element exceeds the budget even though the document is tiny
    atLimit.insert(1, "0,");
    CHECK_TRUE(!parse(atLimit, value));
}

int main() {
    return ::tf::runAll();
}
