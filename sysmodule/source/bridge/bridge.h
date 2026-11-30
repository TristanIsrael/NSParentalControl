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

#include "bridge_config.h"
#include "bridge_payload.h"
#include "mqtt_client.h"

#include <atomic>
#include <map>
#include <mutex>
#include <string>

namespace alefbet::pctrl::bridge {

    /*! @brief Runtime state reported to the overlay. */
    struct BridgeStatus {
        bool enabled = false;          ///< The bridge is configured and active.
        bool remoteManagement = false; ///< Writes from Home Assistant are accepted (opt-in).
        bool connected = false;        ///< An MQTT session is established.
    };

    /*! @brief Publishes the parental control state to Home Assistant and applies its commands.
     *
     * The bridge runs in its own thread so that a slow or unreachable broker
     * can never delay the monitoring or the IPC service. Everything it changes
     * goes through the same helpers as the overlay, so the rules, the usage
     * history and the tamper protection are untouched.
     */
    class Bridge {
    public:
        /*! @brief Entry point of the bridge thread. Never returns. */
        void loop();

        /*! @brief Returns the current state. */
        BridgeStatus status() const;

        /*! @brief Enables or disables the remote management (persisted in bridge.json).
         *
         * Called from the IPC thread when the administrator toggles the option
         * on the console.
         *
         * @param enabled The new state.
         * @return true when the configuration file could be written.
         */
        bool setRemoteManagement(bool enabled);

        /*! @brief Reads the configuration file once (used at startup). */
        void loadConfiguration();

        /*! @brief Requests a state refresh on the next loop iteration. */
        void requestStateRefresh();

        /*! @brief Requests a state refresh and forces an OFF/ON transition of the request sensor.
         *
         * A new request may replace one that expired but was not yet published
         * as OFF: without the forced transition, Home Assistant would keep the
         * sensor ON and the notification automation would not fire again.
         */
        void requestExtraTimeStateReset();

    private:
        /*! @brief Builds the snapshot published to Home Assistant. */
        Snapshot buildSnapshot();

        /*! @brief Publishes the discovery payload when it changed. */
        void publishDiscovery(const Snapshot& snapshot);

        /*! @brief Publishes the state topics whose value changed. */
        void publishStates(const Snapshot& snapshot, bool force);

        /*! @brief Handles a message received from the broker. */
        void handleMessage(const mqtt::IncomingPacket& packet);

        /*! @brief Applies a decoded and authorised command. */
        void applyCommand(const payload::Command& command);

        /*! @brief Returns the nickname of a user, or the UID when it is unknown. */
        std::string nicknameOf(const std::string& uid) const;

    private:
        mutable std::mutex configMutex_;
        BridgeConfig config_;
        std::atomic<bool> connected_{false};
        std::atomic<bool> dirty_{false};
        std::atomic<bool> resetExtraTimeState_{false};

        MqttClient client_;
        std::map<std::string, std::string> published_;
        std::string publishedDiscovery_;
        std::string publishedDiscoveryTopic_;
        std::vector<payload::DiscoveryComponent> publishedComponents_;
        std::string publishedAvailability_;

        // Connection failures are logged on the state change, then at most once
        // per kConnectionFailureLogPeriodNs, so an offline broker does not write
        // to the SD card every few seconds.
        bool connectionFailure_ = false;
        std::uint64_t lastConnectionFailureLogNs_ = 0;

        // Cache of the running application name (the control data is large)
        std::uint64_t cachedTitleId_ = 0;
        std::string cachedTitleName_;
    };

}
