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
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace alefbet::pctrl::bridge::mqtt {

    /*! @brief MQTT 3.1.1 control packet types used by this module. */
    enum class PacketType : uint8_t {
        Connect = 1, ConnAck = 2, Publish = 3, PubAck = 4,
        Subscribe = 8, SubAck = 9, PingReq = 12, PingResp = 13, Disconnect = 14
    };

    /*! @brief Parameters of a CONNECT packet.
      *
      * An empty @ref username disables the username flag, an empty @ref password
      * disables the password flag, and an empty @ref willTopic disables the will
      * (in which case @ref willPayload is ignored). The will QoS is always 0 and
      * the will retain bit is only emitted when a will is present, as required by
      * MQTT 3.1.1.
      */
    struct ConnectOptions {
        std::string clientId;          ///< Client identifier (may be empty for a clean session).
        std::string username;          ///< empty = no username flag
        std::string password;          ///< empty = no password flag
        std::string willTopic;         ///< empty = no will
        std::string willPayload;
        uint16_t keepAliveSeconds = 60;
        bool cleanSession = true;
        bool willRetain = true;
    };

    /*! @brief A decoded incoming packet. Fields not carried by the packet keep their defaults. */
    struct IncomingPacket {
        PacketType type = PacketType::ConnAck;
        uint8_t flags = 0;             ///< raw fixed-header flags
        uint16_t packetId = 0;         ///< Publish with QoS>0, PubAck, SubAck
        std::string topic;             ///< Publish
        std::string payload;           ///< Publish
        uint8_t qos = 0;               ///< Publish
        bool retain = false;           ///< Publish
    };

    /*! @brief Encodes the fixed header + remaining length for a packet type/flags.
      *
      * @param type Packet type; only its low four bits are used.
      * @param flags Fixed-header flags; only their low four bits are used.
      * @param remainingLength Size of the variable header plus the payload.
      * @return The encoded header, or an empty string when @p remainingLength
      *         exceeds 268435455 (the largest four-byte remaining length).
      */
    std::string encodeHeader(PacketType type, uint8_t flags, size_t remainingLength);

    /*! @brief Encodes a CONNECT packet (protocol name "MQTT", level 4).
      *
      * The payload order is client identifier, will topic, will message,
      * username, password. The password is emitted as binary data.
      *
      * @param options Connection parameters.
      * @return The encoded packet, or an empty string when a field exceeds
      *         65535 bytes and can therefore not be length-prefixed.
      */
    std::string encodeConnect(const ConnectOptions& options);

    /*! @brief Encodes a PUBLISH packet.
      *
      * The fixed-header flags are (dup << 3) | (qos << 1) | retain, with dup
      * always 0. The packet identifier is only emitted when @p qos is greater
      * than 0. The QoS is written as given; the decoder rejects QoS 3.
      *
      * @param topic Topic name.
      * @param payload Message payload (may be empty).
      * @param qos Quality of service (0 or 1 are meaningful here).
      * @param retain Whether the broker must retain the message.
      * @param packetId Packet identifier, used only when @p qos > 0.
      * @return The encoded packet, or an empty string when the topic exceeds
      *         65535 bytes.
      */
    std::string encodePublish(std::string_view topic, std::string_view payload,
                              uint8_t qos = 0, bool retain = false, uint16_t packetId = 0);

    /*! @brief Encodes a SUBSCRIBE packet (fixed-header flags 0b0010).
      *
      * @param packetId Packet identifier.
      * @param topicFilters Topic filters to subscribe to.
      * @param qos Requested QoS for every filter.
      * @return The encoded packet, or an empty string when a filter exceeds
      *         65535 bytes.
      */
    std::string encodeSubscribe(uint16_t packetId, const std::vector<std::string>& topicFilters, uint8_t qos = 0);

    /*! @brief Encodes a PUBACK packet.
      *
      * @param packetId Identifier of the acknowledged PUBLISH packet.
      * @return The encoded packet.
      */
    std::string encodePubAck(uint16_t packetId);

    /*! @brief Encodes a PINGREQ packet.
      *
      * @return The encoded packet (two bytes).
      */
    std::string encodePingReq();

    /*! @brief Encodes a DISCONNECT packet.
      *
      * @return The encoded packet (two bytes).
      */
    std::string encodeDisconnect();

    /*! @brief Decodes exactly one packet from the beginning of @p buffer.
      *
      * On success sets @p consumed to the packet size and returns true.
      * Returns false when the buffer does not yet contain a complete packet
      * (then @p consumed is set to the minimum number of bytes still needed, or 0
      * if unknown) or when the packet is malformed (@p error is set, consumed = 0).
      * A truncated field inside a complete packet is malformed, not incomplete.
      *
      * @param buffer Bytes received so far (may contain several packets).
      * @param out Decoded packet, only modified on success.
      * @param consumed Packet size on success, missing bytes on incomplete input.
      * @param error Optional error message, set only for malformed packets.
      * @return true when a complete and well-formed packet was decoded.
      */
    bool decodeOne(std::string_view buffer, IncomingPacket& out, size_t& consumed, std::string* error = nullptr);

    /*! @brief Encodes a remaining-length variable byte integer.
      *
      * @param length Value to encode.
      * @return The 1-4 encoded bytes, or an empty string when @p length exceeds
      *         268435455.
      */
    std::string encodeRemainingLength(size_t length);

    /*! @brief Decodes a remaining-length variable byte integer.
      *
      * @param buffer Bytes to read from the beginning of.
      * @param length Decoded value, only modified on success.
      * @param consumed Number of bytes examined: the encoding size on success,
      *        or the number of bytes read before the failure.
      * @return false when the encoding is truncated or longer than four bytes.
      */
    bool decodeRemainingLength(std::string_view buffer, size_t& length, size_t& consumed);

}
