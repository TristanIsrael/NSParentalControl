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

#include "bridge_config.h"
#include "json.h"
#include "../logger.h"

#include <cstdio>
#include <string>

using namespace alefbet::pctrl::logger;

namespace {

    constexpr std::size_t kMaxConfigBytes = 8192;

    /*! @brief Clamps a value into an interval. */
    std::uint32_t clampValue(long long value, long long minimum, long long maximum) {
        if(value < minimum) return static_cast<std::uint32_t>(minimum);
        if(value > maximum) return static_cast<std::uint32_t>(maximum);
        return static_cast<std::uint32_t>(value);
    }

}

namespace alefbet::pctrl::bridge {

    /*! @brief Compares two configurations field by field. */
    bool BridgeConfig::operator==(const BridgeConfig& other) const {
        return enabled == other.enabled &&
               remoteManagement == other.remoteManagement &&
               brokerHost == other.brokerHost &&
               brokerPort == other.brokerPort &&
               username == other.username &&
               password == other.password &&
               clientId == other.clientId &&
               baseTopic == other.baseTopic &&
               discoveryPrefix == other.discoveryPrefix &&
               token == other.token &&
               stateIntervalSeconds == other.stateIntervalSeconds;
    }

    /*! @brief Reads bridge.json from the SD card.
     *
     * The defaults (bridge disabled) are kept for any field that is missing or
     * invalid, so a partially written file cannot enable the bridge by accident.
     */
    bool BridgeConfigStore::load(BridgeConfig& out) {
        // The file is checked every 15 seconds while the bridge is idle: do not
        // write the expected "missing file" message to the SD card on every
        // check. Only the bridge thread calls this function.
        static bool missingFileLogged = false;
        static bool missingFieldLogged = false;
        static std::string lastParseError;

        FILE* file = std::fopen(kBridgeConfigPath, "rb");
        if(file == nullptr) {
            if(!missingFileLogged) {
                logDebug("[Bridge] No configuration file at %s, remote bridge disabled\n", kBridgeConfigPath);
                missingFileLogged = true;
            }
            return false;
        }
        missingFileLogged = false;

        char buffer[kMaxConfigBytes + 1] = {0};
        const std::size_t read = std::fread(buffer, 1, kMaxConfigBytes, file);
        std::fclose(file);
        buffer[read] = '\0';

        json::Value root;
        std::string error;
        if(!json::parse(std::string(buffer, read), root, &error) || !root.isObject()) {
            // The file is checked repeatedly: do not write the same parse error
            // to the SD card on every check.
            if(error != lastParseError) {
                logError("[Bridge] Invalid configuration file: %s\n", error.c_str());
                lastParseError = error;
            }
            return false;
        }
        lastParseError.clear();

        BridgeConfig config;
        config.enabled = root.getBool("enabled", false);
        config.remoteManagement = root.getBool("remote_management", false);
        config.brokerHost = root.getString("broker_host", "");
        config.brokerPort = static_cast<std::uint16_t>(clampValue(root.getInt("broker_port", 1883), 1, 65535));
        config.username = root.getString("username", "");
        config.password = root.getString("password", "");
        config.clientId = root.getString("client_id", "switch-pctrl");
        config.baseTopic = root.getString("base_topic", "pctrl");
        config.discoveryPrefix = root.getString("discovery_prefix", "homeassistant");
        config.token = root.getString("token", "");
        config.stateIntervalSeconds = clampValue(root.getInt("state_interval_seconds", 30), 10, 300);

        if(config.brokerHost.empty() || config.baseTopic.empty()) {
            if(!missingFieldLogged) {
                logError("[Bridge] broker_host and base_topic are required\n");
                missingFieldLogged = true;
            }
            return false;
        }
        missingFieldLogged = false;

        if(config.clientId.empty()) {
            config.clientId = "switch-pctrl";
        }

        // The token is deliberately kept as written: Bridge::loadConfiguration
        // reports an invalid token once, and every consumer checks
        // BridgeConfig::hasValidToken() before embedding or accepting it.
        //
        // This function is called repeatedly (every 5 seconds while a broker is
        // unreachable, every 15 seconds while the bridge is idle): it must not
        // write a log line on every successful read. Bridge::loadConfiguration
        // logs only when the configuration actually changes.
        out = config;
        return true;
    }

    /*! @brief Writes bridge.json to the SD card.
     *
     * The file is rewritten from scratch, so a shorter configuration cannot
     * leave trailing bytes of the previous one.
     */
    bool BridgeConfigStore::save(const BridgeConfig& config) {
        json::Writer writer;
        writer.beginObject()
              .key("enabled").value(config.enabled)
              .key("remote_management").value(config.remoteManagement)
              .key("broker_host").value(config.brokerHost)
              .key("broker_port").value(static_cast<unsigned long long>(config.brokerPort))
              .key("username").value(config.username)
              .key("password").value(config.password)
              .key("client_id").value(config.clientId)
              .key("base_topic").value(config.baseTopic)
              .key("discovery_prefix").value(config.discoveryPrefix)
              .key("token").value(config.token)
              .key("state_interval_seconds").value(static_cast<unsigned long long>(config.stateIntervalSeconds))
              .endObject();

        if(!writer.ok()) {
            logError("[Bridge] Could not serialize the configuration\n");
            return false;
        }

        FILE* file = std::fopen(kBridgeConfigPath, "wb");
        if(file == nullptr) {
            logError("[Bridge] Could not open %s for writing\n", kBridgeConfigPath);
            return false;
        }

        const std::string& payload = writer.str();
        const std::size_t written = std::fwrite(payload.data(), 1, payload.size(), file);
        const bool flushed = std::fflush(file) == 0;
        std::fclose(file);

        if(written != payload.size() || !flushed) {
            logError("[Bridge] Could not write the configuration\n");
            return false;
        }

        logInfo("[Bridge] Configuration saved\n");
        return true;
    }

}
