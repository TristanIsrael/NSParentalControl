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

namespace alefbet::pctrl::bridge {

    /*! @brief Path of the Home Assistant bridge configuration file on the SD card. */
    constexpr const char* kBridgeConfigPath = "sdmc:/config/parental_control/bridge.json";

    /*! @brief Minimum length of the shared command token. */
    inline constexpr std::size_t kMinTokenLength = 16;

    /*! @brief Maximum length of the shared command token.
     *
     * The token is embedded in the retained discovery payload and in every
     * command template: a very long token would only waste heap and broker
     * bandwidth.
     */
    inline constexpr std::size_t kMaxTokenLength = 128;

    /*! @brief Tells whether a command token is acceptable.
     *
     * The token must be 16 to 128 characters long and use only the characters
     * `A-Z a-z 0-9 . _ -`. This keeps it safe to embed in the JSON command
     * templates of the discovery payload (no quote, backslash or control
     * character). The public example values shipped with the documentation are
     * rejected, so copying an example file cannot silently enable remote
     * commands with a known secret.
     *
     * @param token Token read from bridge.json or sent by Home Assistant.
     * @return true when the token can be used to authenticate a command.
     */
    inline bool isValidToken(std::string_view token) {
        if(token.size() < kMinTokenLength || token.size() > kMaxTokenLength) {
            return false;
        }

        for(const char c : token) {
            const bool allowed = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                 (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
            if(!allowed) {
                return false;
            }
        }

        // Public placeholders from the documentation/example file: they are
        // valid character-wise but must never protect a real installation.
        return token != "change-this-token-0123456789" && token != "a-long-random-token";
    }

    /*! @brief Settings of the MQTT bridge, read from bridge.json.
     *
     * The configuration is deliberately stored in its own file, outside
     * settings.bin: it is not a parental control setting and the tamper
     * protection of the database must not be involved.
     */
    struct BridgeConfig {
        bool enabled = false;                 ///< Connects to the broker and publishes the state.
        bool remoteManagement = false;        ///< Accepts write commands (opt-in from the console).
        std::string brokerHost;               ///< Broker address (dotted IPv4 address).
        std::uint16_t brokerPort = 1883;      ///< Broker TCP port.
        std::string username;                 ///< Broker user name (empty = anonymous).
        std::string password;                 ///< Broker password.
        std::string clientId = "switch-pctrl";///< MQTT client identifier.
        std::string baseTopic = "pctrl";      ///< Root of the topics published and subscribed.
        std::string discoveryPrefix = "homeassistant"; ///< Home Assistant MQTT discovery prefix.
        std::string token;                    ///< Shared secret required by every write command.
        std::uint32_t stateIntervalSeconds = 30; ///< Period between two state publications.

        /*! @brief Tells whether the configuration allows a connection to be attempted.
         *
         * A valid token is not required: without one the bridge still publishes
         * the read-only state, it only refuses the remote commands.
         */
        bool isUsable() const {
            return enabled && !brokerHost.empty() && brokerPort != 0 && !baseTopic.empty();
        }

        /*! @brief Tells whether the token can authenticate remote commands. */
        bool hasValidToken() const {
            return isValidToken(token);
        }

        /*! @brief Compares two configurations. */
        bool operator==(const BridgeConfig& other) const;
        bool operator!=(const BridgeConfig& other) const {
            return !(*this == other);
        }
    };

    /*! @brief Reads and writes bridge.json.
     *
     * The file is small and written rarely (when the administrator enables the
     * remote management from the overlay); a plain fopen("wb") is enough.
     */
    class BridgeConfigStore {
    public:
        /*! @brief Loads the configuration from the SD card.
         *
         * When the file is missing or invalid the current configuration is left
         * untouched and defaults (bridge disabled) are used on the first call.
         *
         * @param out Receives the configuration.
         * @return true if the file was read and parsed.
         */
        static bool load(BridgeConfig& out);

        /*! @brief Writes the configuration to the SD card. The directory must exist (it is created by the settings database).
         *
         * @param config Configuration to write.
         * @return true on success.
         */
        static bool save(const BridgeConfig& config);
    };

}
