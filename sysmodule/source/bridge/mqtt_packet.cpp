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

#include "bridge/mqtt_packet.h"

namespace alefbet::pctrl::bridge::mqtt {

    namespace {

        /// Protocol level of MQTT 3.1.1, written in the CONNECT variable header.
        constexpr uint8_t kProtocolLevel = 4;

        /// Largest value a four-byte remaining length can carry.
        constexpr size_t kMaxRemainingLength = 268435455;

        /// Largest value a two-byte length prefix can carry.
        constexpr size_t kMaxFieldLength = 65535;

        /// Result of parsing a remaining length.
        enum class LengthStatus { Ok, Incomplete, Malformed };

        /// Parses a remaining-length variable byte integer.
        /// @p bytesUsed receives the number of bytes examined, including on failure.
        LengthStatus parseRemainingLength(std::string_view buffer, size_t& length, size_t& bytesUsed) {
            size_t value = 0;
            size_t multiplier = 1;
            bytesUsed = 0;

            for(size_t i = 0; i < 4; ++i) {
                if(i >= buffer.size()) {
                    return LengthStatus::Incomplete;
                }

                const uint8_t byte = static_cast<uint8_t>(buffer[i]);
                value += static_cast<size_t>(byte & 0x7F) * multiplier;
                bytesUsed = i + 1;

                if((byte & 0x80) == 0) {
                    length = value;
                    return LengthStatus::Ok;
                }

                multiplier *= 128;
            }

            // A continuation bit on the fourth byte would require a fifth byte:
            // MQTT forbids remaining lengths longer than four bytes.
            return LengthStatus::Malformed;
        }

        /// Appends a two-byte big-endian integer.
        void appendU16(std::string& out, uint16_t value) {
            out.push_back(static_cast<char>((value >> 8) & 0xFF));
            out.push_back(static_cast<char>(value & 0xFF));
        }

        /// Appends a length-prefixed field (two-byte big-endian prefix).
        /// @return false when the field does not fit in the prefix.
        bool appendField(std::string& out, std::string_view field) {
            if(field.size() > kMaxFieldLength) {
                return false;
            }

            appendU16(out, static_cast<uint16_t>(field.size()));
            if(!field.empty()) {
                out.append(field.data(), field.size());
            }
            return true;
        }

        /// Reads a two-byte big-endian integer and advances @p offset.
        /// @return false when fewer than two bytes remain.
        bool readU16(std::string_view buffer, size_t& offset, uint16_t& value) {
            if(offset > buffer.size() || buffer.size() - offset < 2) {
                return false;
            }

            value = static_cast<uint16_t>((static_cast<uint8_t>(buffer[offset]) << 8) |
                                          static_cast<uint8_t>(buffer[offset + 1]));
            offset += 2;
            return true;
        }

        /// Reads a length-prefixed field and advances @p offset.
        /// @return false when the prefix or the field itself is out of bounds.
        bool readField(std::string_view buffer, size_t& offset, std::string_view& field) {
            uint16_t size = 0;
            if(!readU16(buffer, offset, size)) {
                return false;
            }

            if(offset > buffer.size() || buffer.size() - offset < size) {
                return false;
            }

            field = buffer.substr(offset, size);
            offset += size;
            return true;
        }
    }

    std::string encodeHeader(PacketType type, uint8_t flags, size_t remainingLength) {
        if(remainingLength > kMaxRemainingLength) {
            return {};
        }

        const uint8_t typeValue = static_cast<uint8_t>(static_cast<uint8_t>(type) & 0x0F);
        std::string out;
        out.push_back(static_cast<char>(static_cast<uint8_t>((typeValue << 4) | (flags & 0x0F))));
        out += encodeRemainingLength(remainingLength);
        return out;
    }

    std::string encodeConnect(const ConnectOptions& options) {
        const bool willFlag = !options.willTopic.empty();
        const bool usernameFlag = !options.username.empty();
        const bool passwordFlag = !options.password.empty();

        uint8_t connectFlags = 0;
        if(options.cleanSession) {
            connectFlags |= 0x02;
        }
        if(willFlag) {
            connectFlags |= 0x04; // Will flag, will QoS 0 (bits 3-4 stay clear)
            if(options.willRetain) {
                connectFlags |= 0x20;
            }
        }
        if(passwordFlag) {
            connectFlags |= 0x40;
        }
        if(usernameFlag) {
            connectFlags |= 0x80;
        }

        std::string body;
        body.reserve(16 + options.clientId.size() + options.willTopic.size() +
                     options.willPayload.size() + options.username.size() + options.password.size());

        body.push_back(0x00); // Protocol name length
        body.push_back(0x04);
        body += "MQTT";
        body.push_back(static_cast<char>(kProtocolLevel));
        body.push_back(static_cast<char>(connectFlags));
        appendU16(body, options.keepAliveSeconds);

        if(!appendField(body, options.clientId)) {
            return {};
        }
        if(willFlag) {
            if(!appendField(body, options.willTopic)) {
                return {};
            }
            if(!appendField(body, options.willPayload)) {
                return {};
            }
        }
        if(usernameFlag && !appendField(body, options.username)) {
            return {};
        }
        if(passwordFlag && !appendField(body, options.password)) {
            return {};
        }

        return encodeHeader(PacketType::Connect, 0, body.size()) + body;
    }

    std::string encodePublish(std::string_view topic, std::string_view payload,
                              uint8_t qos, bool retain, uint16_t packetId) {
        if(topic.size() > kMaxFieldLength) {
            return {};
        }

        const uint8_t flags = static_cast<uint8_t>(((qos & 0x03) << 1) | (retain ? 0x01 : 0x00));

        std::string body;
        body.reserve(4 + topic.size() + payload.size());
        appendField(body, topic);
        if(qos > 0) {
            appendU16(body, packetId);
        }
        if(!payload.empty()) {
            body.append(payload.data(), payload.size());
        }

        return encodeHeader(PacketType::Publish, flags, body.size()) + body;
    }

    std::string encodeSubscribe(uint16_t packetId, const std::vector<std::string>& topicFilters, uint8_t qos) {
        std::string body;
        appendU16(body, packetId);

        for(const auto& filter : topicFilters) {
            if(filter.size() > kMaxFieldLength) {
                return {};
            }
            appendField(body, filter);
            body.push_back(static_cast<char>(qos & 0x03));
        }

        return encodeHeader(PacketType::Subscribe, 0x02, body.size()) + body;
    }

    std::string encodePubAck(uint16_t packetId) {
        std::string body;
        appendU16(body, packetId);
        return encodeHeader(PacketType::PubAck, 0, body.size()) + body;
    }

    std::string encodePingReq() {
        return encodeHeader(PacketType::PingReq, 0, 0);
    }

    std::string encodeDisconnect() {
        return encodeHeader(PacketType::Disconnect, 0, 0);
    }

    bool decodeOne(std::string_view buffer, IncomingPacket& out, size_t& consumed, std::string* error) {
        consumed = 0;
        if(error != nullptr) {
            error->clear();
        }

        // Smallest possible packet: one fixed-header byte plus one length byte.
        if(buffer.size() < 2) {
            consumed = 2 - buffer.size();
            return false;
        }

        const uint8_t first = static_cast<uint8_t>(buffer[0]);
        const uint8_t typeValue = static_cast<uint8_t>(first >> 4);
        const uint8_t flags = static_cast<uint8_t>(first & 0x0F);

        if(typeValue == 0 || typeValue > 14) {
            if(error != nullptr) {
                *error = "invalid packet type";
            }
            return false;
        }

        size_t remaining = 0;
        size_t lengthBytes = 0;
        const LengthStatus lengthStatus = parseRemainingLength(buffer.substr(1), remaining, lengthBytes);
        if(lengthStatus == LengthStatus::Incomplete) {
            // At least one more length byte is required to complete the header.
            consumed = 1;
            return false;
        }
        if(lengthStatus == LengthStatus::Malformed) {
            if(error != nullptr) {
                *error = "malformed remaining length";
            }
            return false;
        }

        const size_t headerSize = 1 + lengthBytes;
        const size_t totalSize = headerSize + remaining;
        if(buffer.size() < totalSize) {
            consumed = totalSize - buffer.size();
            return false;
        }

        const std::string_view body = buffer.substr(headerSize, remaining);
        const auto malformed = [error](const char* message) {
            if(error != nullptr) {
                *error = message;
            }
            return false;
        };

        IncomingPacket packet;
        packet.type = static_cast<PacketType>(typeValue);
        packet.flags = flags;

        switch(typeValue) {
            case static_cast<uint8_t>(PacketType::Publish): {
                const uint8_t qos = static_cast<uint8_t>((flags >> 1) & 0x03);
                if(qos == 3) {
                    return malformed("publish with qos 3");
                }

                size_t offset = 0;
                std::string_view topic;
                if(!readField(body, offset, topic)) {
                    return malformed("truncated publish topic");
                }

                packet.qos = qos;
                packet.retain = (flags & 0x01) != 0;
                packet.topic.assign(topic);

                if(qos > 0) {
                    uint16_t packetId = 0;
                    if(!readU16(body, offset, packetId)) {
                        return malformed("truncated publish packet id");
                    }
                    packet.packetId = packetId;
                }

                packet.payload.assign(body.substr(offset));
                break;
            }

            case static_cast<uint8_t>(PacketType::ConnAck): {
                if(body.size() != 2) {
                    return malformed("malformed connack");
                }
                break;
            }

            case static_cast<uint8_t>(PacketType::PubAck):
            case static_cast<uint8_t>(PacketType::SubAck): {
                // A PUBACK is exactly two bytes; a SUBACK appends one return
                // code per topic filter, which this module does not interpret.
                const bool exactSize = typeValue == static_cast<uint8_t>(PacketType::PubAck);
                if(exactSize ? body.size() != 2 : body.size() < 2) {
                    return malformed("malformed acknowledgement");
                }
                size_t offset = 0;
                uint16_t packetId = 0;
                readU16(body, offset, packetId);
                packet.packetId = packetId;
                break;
            }

            case static_cast<uint8_t>(PacketType::PingReq):
            case static_cast<uint8_t>(PacketType::PingResp):
            case static_cast<uint8_t>(PacketType::Disconnect): {
                if(!body.empty()) {
                    return malformed("unexpected packet body");
                }
                break;
            }

            default:
                // Other valid types are not interpreted by this module.
                break;
        }

        out = packet;
        consumed = totalSize;
        return true;
    }

    std::string encodeRemainingLength(size_t length) {
        if(length > kMaxRemainingLength) {
            return {};
        }

        std::string out;
        do {
            uint8_t byte = static_cast<uint8_t>(length % 128);
            length /= 128;
            if(length > 0) {
                byte |= 0x80;
            }
            out.push_back(static_cast<char>(byte));
        } while(length > 0);

        return out;
    }

    bool decodeRemainingLength(std::string_view buffer, size_t& length, size_t& consumed) {
        consumed = 0;

        size_t value = 0;
        size_t bytesUsed = 0;
        const LengthStatus status = parseRemainingLength(buffer, value, bytesUsed);
        consumed = bytesUsed;
        if(status != LengthStatus::Ok) {
            return false;
        }

        length = value;
        return true;
    }

}
