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

#include "mqtt_client.h"
#include "../logger.h"

#include <switch.h>

#include <cstring>

using namespace alefbet::pctrl::logger;

namespace {

    /*! @brief Maximum number of bytes read from the socket in one poll. */
    constexpr std::size_t kReceiveBufferSize = 2048;

    /*! @brief Largest accepted incoming packet (the commands are tiny). */
    constexpr std::size_t kMaxIncomingBytes = 16 * 1024;

    /*! @brief Returns the monotonic time in nanoseconds. */
    std::uint64_t nowNs() {
        return armTicksToNs(armGetSystemTick());
    }

}

namespace alefbet::pctrl::bridge {

    MqttClient::~MqttClient() {
        disconnect();
    }

    /*! @brief Sends a packet and records the emission time. */
    bool MqttClient::sendPacket(const std::string& packet) {
        if(packet.empty()) {
            return false;
        }

        if(!tcp_.sendAll(packet.data(), packet.size())) {
            connected_ = false;
            return false;
        }

        lastSendNs_ = nowNs();
        return true;
    }

    /*! @brief Opens the connection and waits for CONNACK.
     *
     * The handshake uses the same poll loop as the steady state, so a broker
     * that accepts the TCP connection but never answers cannot block the
     * bridge thread: the deadline is enforced by the caller's timeout.
     */
    bool MqttClient::connectTo(const MqttOptions& options, std::uint32_t timeoutMs, bool logDetails) {
        disconnect();
        rx_.clear();
        connAckReceived_ = false;
        connAckCode_ = 0xFF;

        if(!net::ensureInitialized()) {
            return false;
        }

        if(!tcp_.connectTo(options.host, options.port, timeoutMs, logDetails)) {
            return false;
        }

        mqtt::ConnectOptions connectOptions;
        connectOptions.clientId = options.clientId;
        connectOptions.username = options.username;
        connectOptions.password = options.password;
        connectOptions.willTopic = options.willTopic;
        connectOptions.willPayload = options.willPayload;
        connectOptions.willRetain = true;
        connectOptions.keepAliveSeconds = options.keepAliveSeconds;
        connectOptions.cleanSession = true;

        keepAliveSeconds_ = options.keepAliveSeconds;

        if(!sendPacket(mqtt::encodeConnect(connectOptions))) {
            tcp_.close();
            return false;
        }

        const std::uint64_t deadline = nowNs() + static_cast<std::uint64_t>(timeoutMs) * 1'000'000ULL;
        while(!connAckReceived_ && nowNs() < deadline) {
            if(!poll(200, nullptr)) {
                break;
            }
        }

        if(!connAckReceived_) {
            if(logDetails) {
                logError("[Bridge] The broker did not answer the connection request\n");
            }
            tcp_.close();
            return false;
        }

        if(connAckCode_ != 0) {
            if(logDetails) {
                logError("[Bridge] The broker refused the connection (code %u)\n", static_cast<unsigned>(connAckCode_));
            }
            tcp_.close();
            return false;
        }

        connected_ = true;
        lastReceiveNs_ = nowNs();
        if(logDetails) {
            logInfo("[Bridge] MQTT session established\n");
        }
        return true;
    }

    /*! @brief Sends DISCONNECT (best effort) and closes the socket. */
    void MqttClient::disconnect() {
        if(tcp_.isOpen()) {
            if(connected_) {
                sendPacket(mqtt::encodeDisconnect());
            }
            tcp_.close();
        }

        connected_ = false;
        connAckReceived_ = false;
        rx_.clear();
    }

    /*! @brief Publishes a message at QoS 0. */
    bool MqttClient::publish(const std::string& topic, const std::string& payload, bool retain) {
        if(!connected_) {
            return false;
        }

        return sendPacket(mqtt::encodePublish(topic, payload, 0, retain));
    }

    /*! @brief Subscribes to a topic filter at QoS 1. */
    bool MqttClient::subscribe(const std::string& topicFilter) {
        if(!connected_) {
            return false;
        }

        const std::uint16_t packetId = nextPacketId_++;
        if(nextPacketId_ == 0) {
            nextPacketId_ = 1;
        }

        return sendPacket(mqtt::encodeSubscribe(packetId, {topicFilter}, 0));
    }

    /*! @brief Decodes and dispatches every complete packet of the receive buffer. */
    bool MqttClient::processBuffer(const PublishHandler& onPublish) {
        while(!rx_.empty()) {
            // The commands are a few dozen bytes: a larger pending packet is a
            // protocol error or an attempt to exhaust the heap, so the
            // connection is dropped instead of buffering it.
            if(rx_.size() > kMaxIncomingBytes) {
                logError("[Bridge] Incoming packet too large (%u bytes)\n", static_cast<unsigned>(rx_.size()));
                return false;
            }

            mqtt::IncomingPacket packet;
            std::size_t consumed = 0;
            std::string error;

            if(!mqtt::decodeOne(rx_, packet, consumed, &error)) {
                if(!error.empty()) {
                    logError("[Bridge] Invalid MQTT packet: %s\n", error.c_str());
                    return false;
                }
                // Incomplete packet: wait for the next read
                break;
            }

            const std::string raw = rx_.substr(0, consumed);
            rx_.erase(0, consumed);

            switch(packet.type) {
                case mqtt::PacketType::ConnAck: {
                    connAckCode_ = raw.empty() ? 0xFF : static_cast<std::uint8_t>(raw.back());
                    connAckReceived_ = true;
                    break;
                }
                case mqtt::PacketType::Publish: {
                    if(packet.qos == 1) {
                        sendPacket(mqtt::encodePubAck(packet.packetId));
                    }
                    if(onPublish) {
                        onPublish(packet);
                    }
                    break;
                }
                case mqtt::PacketType::SubAck: {
                    logDebug("[Bridge] Subscription acknowledged\n");
                    break;
                }
                case mqtt::PacketType::PingResp: {
                    break;
                }
                case mqtt::PacketType::PubAck: {
                    break;
                }
                default: {
                    logDebug("[Bridge] Unhandled MQTT packet type %u\n", static_cast<unsigned>(packet.type));
                    break;
                }
            }
        }

        return true;
    }

    /*! @brief Reads the socket and dispatches the received packets. */
    bool MqttClient::poll(std::uint32_t timeoutMs, const PublishHandler& onPublish) {
        char buffer[kReceiveBufferSize] = {0};
        const int read = tcp_.readSome(buffer, sizeof(buffer), timeoutMs);

        if(read < 0) {
            logError("[Bridge] The connection to the broker was lost\n");
            connected_ = false;
            return false;
        }

        if(read > 0) {
            rx_.append(buffer, static_cast<std::size_t>(read));
            lastReceiveNs_ = nowNs();
        }

        return processBuffer(onPublish);
    }

    /*! @brief Sends a PINGREQ when half of the keep alive interval elapsed. */
    void MqttClient::keepAlive() {
        if(!connected_) {
            return;
        }

        const std::uint64_t interval = static_cast<std::uint64_t>(keepAliveSeconds_) * 1'000'000'000ULL;
        if(nowNs() - lastSendNs_ >= interval / 2) {
            sendPacket(mqtt::encodePingReq());
        }
    }

    /*! @brief Tells whether the broker stopped answering. */
    bool MqttClient::isTimedOut() const {
        if(!connected_) {
            return false;
        }

        const std::uint64_t interval = static_cast<std::uint64_t>(keepAliveSeconds_) * 1'000'000'000ULL;
        return nowNs() - lastReceiveNs_ > (interval * 3) / 2;
    }

}
