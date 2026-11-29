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
#include "bridge/mqtt_packet.h"

#include <initializer_list>
#include <string>

using namespace alefbet::pctrl::bridge::mqtt;

namespace {

    /// Builds a byte string from a list of unsigned byte values.
    std::string bytes(std::initializer_list<unsigned> values) {
        std::string out;
        out.reserve(values.size());
        for(const unsigned value : values) {
            out.push_back(static_cast<char>(static_cast<unsigned char>(value)));
        }
        return out;
    }

    constexpr size_t kMaxRemainingLength = 268435455;
}

// ---------------------------------------------------------------------------
// Remaining length
// ---------------------------------------------------------------------------

TEST(remaining_length_small_values) {
    CHECK_EQ(encodeRemainingLength(0), bytes({0x00}));
    CHECK_EQ(encodeRemainingLength(1), bytes({0x01}));
    CHECK_EQ(encodeRemainingLength(127), bytes({0x7F}));
}

TEST(remaining_length_two_bytes) {
    CHECK_EQ(encodeRemainingLength(128), bytes({0x80, 0x01}));
    CHECK_EQ(encodeRemainingLength(16383), bytes({0xFF, 0x7F}));
}

TEST(remaining_length_three_bytes) {
    CHECK_EQ(encodeRemainingLength(16384), bytes({0x80, 0x80, 0x01}));
    CHECK_EQ(encodeRemainingLength(2097151), bytes({0xFF, 0xFF, 0x7F}));
}

TEST(remaining_length_four_bytes) {
    CHECK_EQ(encodeRemainingLength(2097152), bytes({0x80, 0x80, 0x80, 0x01}));
    CHECK_EQ(encodeRemainingLength(kMaxRemainingLength), bytes({0xFF, 0xFF, 0xFF, 0x7F}));
}

TEST(remaining_length_rejects_more_than_four_bytes) {
    CHECK_EQ(encodeRemainingLength(kMaxRemainingLength + 1), std::string(""));
    CHECK_EQ(encodeRemainingLength(kMaxRemainingLength * 2), std::string(""));
}

TEST(remaining_length_decodes_values) {
    size_t length = 999;
    size_t consumed = 999;

    CHECK_TRUE(decodeRemainingLength(bytes({0x00}), length, consumed));
    CHECK_EQ(length, size_t(0));
    CHECK_EQ(consumed, size_t(1));

    CHECK_TRUE(decodeRemainingLength(bytes({0x80, 0x01}), length, consumed));
    CHECK_EQ(length, size_t(128));
    CHECK_EQ(consumed, size_t(2));

    CHECK_TRUE(decodeRemainingLength(bytes({0xFF, 0xFF, 0xFF, 0x7F}), length, consumed));
    CHECK_EQ(length, kMaxRemainingLength);
    CHECK_EQ(consumed, size_t(4));
}

TEST(remaining_length_decode_rejects_five_byte_encoding) {
    size_t length = 0;
    size_t consumed = 0;

    CHECK_TRUE(!decodeRemainingLength(bytes({0x80, 0x80, 0x80, 0x80, 0x01}), length, consumed));
    CHECK_EQ(consumed, size_t(4));
    CHECK_EQ(length, size_t(0));
}

TEST(remaining_length_decode_rejects_truncated_encoding) {
    size_t length = 0;
    size_t consumed = 0;

    CHECK_TRUE(!decodeRemainingLength(bytes({}), length, consumed));
    CHECK_EQ(consumed, size_t(0));

    CHECK_TRUE(!decodeRemainingLength(bytes({0x80}), length, consumed));
    CHECK_EQ(consumed, size_t(1));

    CHECK_TRUE(!decodeRemainingLength(bytes({0x80, 0x80}), length, consumed));
    CHECK_EQ(consumed, size_t(2));

    CHECK_TRUE(!decodeRemainingLength(bytes({0xFF, 0xFF, 0xFF}), length, consumed));
    CHECK_EQ(consumed, size_t(3));
}

// ---------------------------------------------------------------------------
// Fixed header
// ---------------------------------------------------------------------------

TEST(header_encodes_type_flags_and_length) {
    CHECK_EQ(encodeHeader(PacketType::Connect, 0, 0), bytes({0x10, 0x00}));
    CHECK_EQ(encodeHeader(PacketType::Publish, 0x03, 5), bytes({0x33, 0x05}));
    CHECK_EQ(encodeHeader(PacketType::Subscribe, 0x02, 128), bytes({0x82, 0x80, 0x01}));
    CHECK_EQ(encodeHeader(PacketType::PingReq, 0, 0), bytes({0xC0, 0x00}));
    CHECK_EQ(encodeHeader(PacketType::Disconnect, 0, 0), bytes({0xE0, 0x00}));
}

TEST(header_rejects_oversized_remaining_length) {
    CHECK_EQ(encodeHeader(PacketType::Publish, 0, kMaxRemainingLength + 1), std::string(""));
}

// ---------------------------------------------------------------------------
// CONNECT
// ---------------------------------------------------------------------------

TEST(connect_exact_bytes) {
    ConnectOptions options;
    options.clientId = "sensor";
    options.username = "user";
    options.password = "pass";
    options.willTopic = "pctrl/will";
    options.willPayload = "offline";
    options.keepAliveSeconds = 60;
    options.cleanSession = true;
    options.willRetain = true;

    const std::string expected = bytes({
        0x10, 0x33,                                             // CONNECT, remaining length 51
        0x00, 0x04, 'M', 'Q', 'T', 'T',                         // protocol name
        0x04,                                                   // protocol level 4 (MQTT 3.1.1)
        0xE6,                            // clean session | will | will retain | password | username
        0x00, 0x3C,                                             // keep alive 60
        0x00, 0x06, 's', 'e', 'n', 's', 'o', 'r',               // client id
        0x00, 0x0A, 'p', 'c', 't', 'r', 'l', '/', 'w', 'i', 'l', 'l',
        0x00, 0x07, 'o', 'f', 'f', 'l', 'i', 'n', 'e',          // will payload
        0x00, 0x04, 'u', 's', 'e', 'r',                         // username
        0x00, 0x04, 'p', 'a', 's', 's'                          // password (binary data)
    });

    CHECK_EQ(encodeConnect(options), expected);
}

TEST(connect_minimal_has_only_clean_session_flag) {
    ConnectOptions options;
    options.clientId = "a";
    options.keepAliveSeconds = 30;

    const std::string expected = bytes({
        0x10, 0x0D,                                             // remaining length 13
        0x00, 0x04, 'M', 'Q', 'T', 'T',
        0x04,
        0x02,                                                   // clean session only
        0x00, 0x1E,                                             // keep alive 30
        0x00, 0x01, 'a'
    });

    CHECK_EQ(encodeConnect(options), expected);
}

TEST(connect_without_clean_session_or_will_retain) {
    ConnectOptions options;
    options.clientId = "c";
    options.willTopic = "w";
    options.willPayload = "p";
    options.cleanSession = false;
    options.willRetain = false;
    options.keepAliveSeconds = 0;

    const std::string expected = bytes({
        0x10, 0x13,                                             // remaining length 19
        0x00, 0x04, 'M', 'Q', 'T', 'T',
        0x04,
        0x04,                                                   // will flag only
        0x00, 0x00,
        0x00, 0x01, 'c',
        0x00, 0x01, 'w',
        0x00, 0x01, 'p'
    });

    CHECK_EQ(encodeConnect(options), expected);
}

TEST(connect_rejects_field_longer_than_uint16) {
    ConnectOptions options;
    options.clientId = std::string(65536, 'x');

    CHECK_EQ(encodeConnect(options), std::string(""));
}

// ---------------------------------------------------------------------------
// PUBLISH, SUBSCRIBE, PUBACK, PINGREQ, DISCONNECT
// ---------------------------------------------------------------------------

TEST(publish_qos0) {
    CHECK_EQ(encodePublish("a/b", "hi"), bytes({
        0x30, 0x07,
        0x00, 0x03, 'a', '/', 'b',
        'h', 'i'
    }));
}

TEST(publish_qos1_with_retain_and_packet_id) {
    CHECK_EQ(encodePublish("t", "", 1, true, 0x1234), bytes({
        0x33, 0x05,
        0x00, 0x01, 't',
        0x12, 0x34
    }));
}

TEST(publish_empty_payload) {
    CHECK_EQ(encodePublish("x", ""), bytes({
        0x30, 0x03,
        0x00, 0x01, 'x'
    }));
}

TEST(publish_topic_length_prefix) {
    const std::string topic(130, 't');
    const std::string packet = encodePublish(topic, "");

    CHECK_EQ(packet.size(), size_t(3 + 2 + 130));
    CHECK_EQ(packet.substr(3, 2), bytes({0x00, 0x82}));

    IncomingPacket incoming;
    size_t consumed = 0;
    std::string error;
    CHECK_TRUE(decodeOne(packet, incoming, consumed, &error));
    CHECK_EQ(incoming.topic, topic);
    CHECK_EQ(incoming.payload, std::string(""));
}

TEST(publish_rejects_oversized_topic) {
    CHECK_EQ(encodePublish(std::string(65536, 't'), "x"), std::string(""));
}

TEST(subscribe_encoding) {
    CHECK_EQ(encodeSubscribe(10, {"a/b", "c"}, 1), bytes({
        0x82, 0x0C,                                             // SUBSCRIBE, flags 0b0010
        0x00, 0x0A,                                             // packet identifier 10
        0x00, 0x03, 'a', '/', 'b', 0x01,
        0x00, 0x01, 'c', 0x01
    }));
}

TEST(subscribe_empty_filter_list_keeps_header_only) {
    CHECK_EQ(encodeSubscribe(1, {}), bytes({0x82, 0x02, 0x00, 0x01}));
}

TEST(puback_encoding) {
    CHECK_EQ(encodePubAck(0x1234), bytes({0x40, 0x02, 0x12, 0x34}));
}

TEST(pingreq_and_disconnect_encoding) {
    CHECK_EQ(encodePingReq(), bytes({0xC0, 0x00}));
    CHECK_EQ(encodeDisconnect(), bytes({0xE0, 0x00}));
}

// ---------------------------------------------------------------------------
// Decoding
// ---------------------------------------------------------------------------

TEST(decode_publish_qos0) {
    const std::string packet = encodePublish("a/b", "hi");

    IncomingPacket in;
    size_t consumed = 0;
    std::string error;
    CHECK_TRUE(decodeOne(packet, in, consumed, &error));
    CHECK_TRUE(error.empty());
    CHECK_EQ(consumed, packet.size());
    CHECK_TRUE(in.type == PacketType::Publish);
    CHECK_EQ(static_cast<unsigned>(in.flags), 0u);
    CHECK_EQ(static_cast<unsigned>(in.qos), 0u);
    CHECK_TRUE(!in.retain);
    CHECK_EQ(static_cast<unsigned>(in.packetId), 0u);
    CHECK_EQ(in.topic, std::string("a/b"));
    CHECK_EQ(in.payload, std::string("hi"));
}

TEST(decode_publish_qos1_retain) {
    const std::string packet = encodePublish("t", "p", 1, true, 0x00FF);

    IncomingPacket in;
    size_t consumed = 0;
    CHECK_TRUE(decodeOne(packet, in, consumed));
    CHECK_EQ(consumed, packet.size());
    CHECK_EQ(static_cast<unsigned>(in.qos), 1u);
    CHECK_TRUE(in.retain);
    CHECK_EQ(static_cast<unsigned>(in.packetId), 0x00FFu);
    CHECK_EQ(in.topic, std::string("t"));
    CHECK_EQ(in.payload, std::string("p"));
}

TEST(decode_publish_empty_payload) {
    const std::string packet = encodePublish("x", "");

    IncomingPacket in;
    size_t consumed = 0;
    CHECK_TRUE(decodeOne(packet, in, consumed));
    CHECK_EQ(consumed, packet.size());
    CHECK_EQ(in.topic, std::string("x"));
    CHECK_TRUE(in.payload.empty());
}

TEST(decode_connect_header) {
    ConnectOptions options;
    options.clientId = "abc";
    const std::string packet = encodeConnect(options);

    IncomingPacket in;
    size_t consumed = 0;
    CHECK_TRUE(decodeOne(packet, in, consumed));
    CHECK_EQ(consumed, packet.size());
    CHECK_TRUE(in.type == PacketType::Connect);
    CHECK_EQ(static_cast<unsigned>(in.flags), 0u);
}

TEST(decode_connack) {
    IncomingPacket in;
    size_t consumed = 0;
    CHECK_TRUE(decodeOne(bytes({0x20, 0x02, 0x00, 0x00}), in, consumed));
    CHECK_TRUE(in.type == PacketType::ConnAck);
    CHECK_EQ(consumed, size_t(4));
}

TEST(decode_puback) {
    const std::string packet = encodePubAck(0x0042);

    IncomingPacket in;
    size_t consumed = 0;
    CHECK_TRUE(decodeOne(packet, in, consumed));
    CHECK_EQ(consumed, packet.size());
    CHECK_TRUE(in.type == PacketType::PubAck);
    CHECK_EQ(static_cast<unsigned>(in.packetId), 0x0042u);
}

TEST(decode_suback_ignores_return_codes) {
    IncomingPacket in;
    size_t consumed = 0;
    CHECK_TRUE(decodeOne(bytes({0x90, 0x03, 0x00, 0x07, 0x00}), in, consumed));
    CHECK_TRUE(in.type == PacketType::SubAck);
    CHECK_EQ(static_cast<unsigned>(in.packetId), 7u);
    CHECK_EQ(consumed, size_t(5));
}

TEST(decode_subscribe) {
    const std::string packet = encodeSubscribe(3, {"a/b"}, 1);

    IncomingPacket in;
    size_t consumed = 0;
    CHECK_TRUE(decodeOne(packet, in, consumed));
    CHECK_EQ(consumed, packet.size());
    CHECK_TRUE(in.type == PacketType::Subscribe);
    CHECK_EQ(static_cast<unsigned>(in.flags), 0x02u);
}

TEST(decode_pingreq_pingresp_and_disconnect) {
    IncomingPacket in;
    size_t consumed = 0;

    CHECK_TRUE(decodeOne(encodePingReq(), in, consumed));
    CHECK_TRUE(in.type == PacketType::PingReq);
    CHECK_EQ(consumed, size_t(2));

    CHECK_TRUE(decodeOne(bytes({0xD0, 0x00}), in, consumed));
    CHECK_TRUE(in.type == PacketType::PingResp);
    CHECK_EQ(consumed, size_t(2));

    CHECK_TRUE(decodeOne(encodeDisconnect(), in, consumed));
    CHECK_TRUE(in.type == PacketType::Disconnect);
    CHECK_EQ(consumed, size_t(2));
}

TEST(decode_publish_payload_keeps_embedded_nul_bytes) {
    const std::string payload("a\0b", 3);
    const std::string packet = encodePublish("t", payload);

    IncomingPacket in;
    size_t consumed = 0;
    CHECK_TRUE(decodeOne(packet, in, consumed));
    CHECK_EQ(in.payload, payload);
    CHECK_EQ(in.payload.size(), size_t(3));
}

// ---------------------------------------------------------------------------
// Incomplete versus malformed input
// ---------------------------------------------------------------------------

TEST(decode_incomplete_buffer_is_not_an_error) {
    IncomingPacket in;
    size_t consumed = 0;
    std::string error;

    CHECK_TRUE(!decodeOne("", in, consumed, &error));
    CHECK_TRUE(error.empty());
    CHECK_EQ(consumed, size_t(2));

    CHECK_TRUE(!decodeOne(bytes({0x30}), in, consumed, &error));
    CHECK_TRUE(error.empty());
    CHECK_EQ(consumed, size_t(1));

    // Complete header, but only one of the seven announced body bytes.
    CHECK_TRUE(!decodeOne(bytes({0x30, 0x07, 0x00}), in, consumed, &error));
    CHECK_TRUE(error.empty());
    CHECK_EQ(consumed, size_t(6));

    // Truncated remaining length: at least one more byte is needed.
    CHECK_TRUE(!decodeOne(bytes({0x30, 0x80}), in, consumed, &error));
    CHECK_TRUE(error.empty());
    CHECK_EQ(consumed, size_t(1));
}

TEST(decode_malformed_packets_set_an_error) {
    IncomingPacket in;
    size_t consumed = 0;
    std::string error;

    // Reserved packet type 0.
    CHECK_TRUE(!decodeOne(bytes({0x00, 0x00}), in, consumed, &error));
    CHECK_TRUE(!error.empty());
    CHECK_EQ(consumed, size_t(0));

    // Reserved packet type 15.
    CHECK_TRUE(!decodeOne(bytes({0xF0, 0x00}), in, consumed, &error));
    CHECK_TRUE(!error.empty());

    // Five-byte remaining length.
    CHECK_TRUE(!decodeOne(bytes({0x30, 0x80, 0x80, 0x80, 0x80, 0x01}), in, consumed, &error));
    CHECK_TRUE(!error.empty());

    // PUBLISH with QoS 3.
    CHECK_TRUE(!decodeOne(bytes({0x36, 0x03, 0x00, 0x01, 't'}), in, consumed, &error));
    CHECK_TRUE(!error.empty());

    // Topic length prefix larger than the complete packet body.
    CHECK_TRUE(!decodeOne(bytes({0x30, 0x04, 0x00, 0x05, 'a', 'b'}), in, consumed, &error));
    CHECK_TRUE(!error.empty());

    // PUBACK whose body is not two bytes.
    CHECK_TRUE(!decodeOne(bytes({0x40, 0x03, 0x00, 0x01, 0x02}), in, consumed, &error));
    CHECK_TRUE(!error.empty());

    // PINGRESP with an unexpected body.
    CHECK_TRUE(!decodeOne(bytes({0xD0, 0x01, 0x00}), in, consumed, &error));
    CHECK_TRUE(!error.empty());

    CHECK_EQ(consumed, size_t(0));
}

TEST(decode_malformed_does_not_modify_the_output) {
    IncomingPacket in;
    in.type = PacketType::PingResp;
    in.topic = "keep";

    size_t consumed = 0;
    CHECK_TRUE(!decodeOne(bytes({0x36, 0x03, 0x00, 0x01, 't'}), in, consumed));
    CHECK_TRUE(in.type == PacketType::PingResp);
    CHECK_EQ(in.topic, std::string("keep"));
}

TEST(decode_consumes_only_the_first_of_two_packets) {
    const std::string first = encodePublish("a", "1");
    const std::string second = encodePubAck(7);
    const std::string buffer = first + second;

    IncomingPacket in;
    size_t consumed = 0;
    std::string error;
    CHECK_TRUE(decodeOne(buffer, in, consumed, &error));
    CHECK_EQ(consumed, first.size());
    CHECK_TRUE(in.type == PacketType::Publish);
    CHECK_EQ(in.topic, std::string("a"));

    CHECK_TRUE(decodeOne(buffer.substr(consumed), in, consumed, &error));
    CHECK_EQ(consumed, second.size());
    CHECK_TRUE(in.type == PacketType::PubAck);
    CHECK_EQ(static_cast<unsigned>(in.packetId), 7u);
}

int main() {
    return tf::runAll();
}
