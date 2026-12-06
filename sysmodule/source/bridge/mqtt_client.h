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

#include "mqtt_packet.h"
#include "net.h"

#include <cstdint>
#include <functional>
#include <string>

namespace alefbet::pctrl::bridge {

    /*! @brief Connection parameters of the MQTT broker. */
    struct MqttOptions {
        std::string host;           ///< Broker address.
        std::uint16_t port = 1883;  ///< Broker port.
        std::string clientId;       ///< Client identifier.
        std::string username;       ///< Optional user name.
        std::string password;       ///< Optional password.
        std::string willTopic;      ///< Topic of the last will (availability).
        std::string willPayload;    ///< Payload of the last will ("offline").
        std::uint16_t keepAliveSeconds = 60; ///< Keep alive interval.
    };

    /*! @brief Minimal MQTT 3.1.1 client used to publish the state and receive commands.
     *
     * Only one TCP connection is used, the publications and the subscription are
     * made at QoS 0 (a QoS 1 subscription could apply a non-idempotent command
     * twice after a reconnection). The client never blocks for longer than the
     * keep alive interval, so a dead broker cannot freeze the sysmodule.
     */
    class MqttClient {
    public:
        using PublishHandler = std::function<void(const mqtt::IncomingPacket&)>;

        MqttClient() = default;
        ~MqttClient();
        MqttClient(const MqttClient&) = delete;
        MqttClient& operator=(const MqttClient&) = delete;

        /*! @brief Opens the TCP connection and performs the MQTT handshake.
         *
         * @param options Connection parameters.
         * @param timeoutMs Maximum time to wait for the CONNACK.
         * @param logDetails false to suppress the detailed connection messages
         *        (used by the throttled retry loop of the bridge).
         */
        bool connectTo(const MqttOptions& options,
                       std::uint32_t timeoutMs = 5000,
                       bool logDetails = true);

        /*! @brief Sends DISCONNECT and closes the connection. */
        void disconnect();

        /*! @brief Whether the MQTT session is established. */
        bool isConnected() const {
            return connected_;
        }

        /*! @brief Publishes a message at QoS 0. */
        bool publish(const std::string& topic, const std::string& payload, bool retain);

        /*! @brief Subscribes to a single topic filter at QoS 0.
         *
         * QoS 0 is deliberate: a QoS 1 subscription can deliver the same command
         * twice after a reconnection (at-least-once), and a command like
         * "add 15 minutes" is not idempotent.
         */
        bool subscribe(const std::string& topicFilter);

        /*! @brief Reads and dispatches the incoming packets.
         *
         * @param timeoutMs Maximum time to wait for data.
         * @param onPublish Called for every received PUBLISH.
         * @return false when the connection was closed or lost.
         */
        bool poll(std::uint32_t timeoutMs, const PublishHandler& onPublish);

        /*! @brief Sends a PINGREQ when the keep alive interval is half elapsed. */
        void keepAlive();

        /*! @brief Detects a dead connection (no packet received for too long). */
        bool isTimedOut() const;

    private:
        bool sendPacket(const std::string& packet);
        bool processBuffer(const PublishHandler& onPublish);

    private:
        net::TcpClient tcp_;
        std::string rx_;
        std::uint64_t lastSendNs_ = 0;
        std::uint64_t lastReceiveNs_ = 0;
        std::uint16_t keepAliveSeconds_ = 60;
        std::uint16_t nextPacketId_ = 1;
        bool connected_ = false;
        bool connAckReceived_ = false;
        std::uint8_t connAckCode_ = 0xFF;
    };

}
