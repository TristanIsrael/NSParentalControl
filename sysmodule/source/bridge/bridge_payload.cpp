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

#include "bridge_payload.h"
#include "json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

    using alefbet::pctrl::bridge::UserSnapshot;
    namespace json = alefbet::pctrl::bridge::json;

    constexpr int kMinutesPerDay = 1440;

    /*! @brief Largest accepted command payload, in bytes, besides the token.
     *
     * Commands are tiny JSON objects. The bound keeps a malicious payload from
     * making the parser allocate enough memory to exhaust the sysmodule heap.
     */
    constexpr std::size_t kMaxCommandPayloadBytes = 512;
    constexpr const char* kDeviceId = "pctrl_switch";
    constexpr const char* kDeviceName = "Parental Control";
    constexpr const char* kOriginName = "NS Parental Control";

    /*! @brief Replaces every character that is not allowed in an entity id. */
    std::string sanitizeId(const std::string& value) {
        std::string result;
        result.reserve(value.size());
        for(const char c : value) {
            const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                 (c >= '0' && c <= '9') || c == '_';
            result.push_back(allowed ? c : '_');
        }
        return result;
    }

    /*! @brief Entity identifier of a per-user value ("u_1234_5678_limit"). */
    std::string entityId(const UserSnapshot& user, const char* field) {
        return "u_" + sanitizeId(user.uid) + "_" + field;
    }

    /*! @brief Formats minutes since midnight as an ISO time ("21:30:00"). */
    std::string formatTimeOfDay(std::uint16_t minutesSinceMidnight) {
        const int hours = static_cast<int>(minutesSinceMidnight) / 60;
        const int minutes = static_cast<int>(minutesSinceMidnight) % 60;
        char buffer[16] = {0};
        std::snprintf(buffer, sizeof(buffer), "%02d:%02d:00", hours, minutes);
        return buffer;
    }

    /*! @brief Parses "HH:MM" or "HH:MM:SS" into minutes since midnight.
     *
     * @return true when the value is a valid time of day.
     */
    bool parseTimeOfDay(const std::string& text, std::uint16_t& minutes) {
        int hours = 0;
        int mins = 0;
        int secs = 0;
        const int fields = std::sscanf(text.c_str(), "%d:%d:%d", &hours, &mins, &secs);
        if(fields < 2) {
            return false;
        }
        if(hours < 0 || hours > 23 || mins < 0 || mins > 59 || secs < 0 || secs > 59) {
            return false;
        }
        minutes = static_cast<std::uint16_t>(hours * 60 + mins);
        return true;
    }

    /*! @brief Compares two strings without an early exit on the first difference. */
    bool constantTimeEquals(const std::string& a, const std::string& b) {
        if(a.size() != b.size()) {
            return false;
        }
        unsigned char diff = 0;
        for(std::size_t i = 0 ; i < a.size() ; i++) {
            diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
        }
        return diff == 0;
    }

    /*! @brief Returns the effective daily limit, including today's bonus. */
    int effectiveLimit(const UserSnapshot& user) {
        return static_cast<int>(user.dailyLimit) + static_cast<int>(user.bonusMinutes);
    }

    /*! @brief Returns the minutes left for a user (0 when the limit is reached). */
    int remainingMinutes(const UserSnapshot& user) {
        const int remaining = effectiveLimit(user) - static_cast<int>(user.usedMinutes);
        return remaining > 0 ? remaining : 0;
    }

    /*! @brief Topic prefix of a per-user value ("<base>/state/<uid>"). */
    std::string stateTopic(const std::string& base, const UserSnapshot& user) {
        return base + "/state/" + user.uid;
    }

    /*! @brief Topic of a per-user command ("<base>/cmd/<uid>/<field>"). */
    std::string commandTopic(const std::string& base, const std::string& uid, const char* field) {
        return base + "/cmd/" + uid + "/" + field;
    }

    /*! @brief Adds a metric sensor of a user to the discovery payload. */
    void addUserSensor(json::Writer& components,
                       const UserSnapshot& user,
                       const char* field,
                       const std::string& name,
                       const char* icon,
                       const std::string& stateTopicFull) {
        const std::string id = entityId(user, field);
        components
            .key(id)
            .beginObject()
                .key("p").value("sensor")
                .key("name").value(name)
                .key("uniq_id").value("pctrl_" + id)
                .key("default_entity_id").value("sensor.pctrl_" + sanitizeId(user.uid) + "_" + field)
                .key("stat_t").value(stateTopicFull)
                .key("unit_of_meas").value("min")
                .key("stat_cla").value("measurement")
                .key("icon").value(icon)
                .key("enabled_by_default").value(true)
            .endObject();
    }

}

namespace alefbet::pctrl::bridge::payload {

    /*! @brief Builds the device discovery topic, e.g. "homeassistant/device/pctrl_switch/config". */
    std::string discoveryTopic(const BridgeConfig& config) {
        return config.discoveryPrefix + "/device/" + kDeviceId + "/config";
    }

    /*! @brief Builds the availability topic, e.g. "pctrl/availability". */
    std::string availabilityTopic(const BridgeConfig& config) {
        return config.baseTopic + "/availability";
    }

    /*! @brief Builds the retained discovery payload for the whole device.
     *
     * Only the entities that exist are published: a user removed from the
     * console disappears from Home Assistant the next time the payload is
     * refreshed. The write entities embed the token in their command template,
     * so the Home Assistant side needs no configuration at all.
     */
    std::string buildDiscovery(const Snapshot& snapshot, const BridgeConfig& config) {
        const std::string& base = config.baseTopic;

        json::Writer writer;
        writer.beginObject();

        // Device information (dev) and the origin of the discovery message (o)
        writer.key("dev").beginObject()
                  .key("ids").beginArray().value(kDeviceId).endArray()
                  .key("name").value(kDeviceName)
                  .key("mf").value(kOriginName)
                  .key("mdl").value("Sysmodule")
                  .key("sw").value(snapshot.version)
              .endObject();
        writer.key("o").beginObject()
                  .key("name").value(kOriginName)
                  .key("sw").value(snapshot.version)
              .endObject();

        // Availability (published by the bridge as online/offline, offline being the last will)
        writer.key("avty_t").value(availabilityTopic(config))
              .key("pl_avail").value("online")
              .key("pl_not_avail").value("offline");

        writer.key("cmps").beginObject();

        // Global entities
        writer.key("enabled").beginObject()
                  .key("p").value("switch")
                  .key("name").value("Parental control")
                  .key("uniq_id").value("pctrl_enabled")
                  .key("default_entity_id").value("switch.pctrl_enabled")
                  .key("cmd_t").value(base + "/cmd/enabled")
                  .key("pl_on").value(std::string("{\"token\":\"") + config.token + "\",\"value\":1}")
                  .key("pl_off").value(std::string("{\"token\":\"") + config.token + "\",\"value\":0}")
                  .key("stat_t").value(base + "/state/enabled")
                  .key("stat_on").value("ON")
                  .key("stat_off").value("OFF")
                  .key("icon").value("mdi:shield-home")
              .endObject();

        writer.key("current_user").beginObject()
                  .key("p").value("sensor")
                  .key("name").value("Current user")
                  .key("uniq_id").value("pctrl_current_user")
                  .key("default_entity_id").value("sensor.pctrl_current_user")
                  .key("stat_t").value(base + "/state/current_user")
                  .key("icon").value("mdi:account")
              .endObject();

        writer.key("running_game").beginObject()
                  .key("p").value("sensor")
                  .key("name").value("Running game")
                  .key("uniq_id").value("pctrl_running_game")
                  .key("default_entity_id").value("sensor.pctrl_running_game")
                  .key("stat_t").value(base + "/state/running_game")
                  .key("icon").value("mdi:gamepad-variant")
              .endObject();

        writer.key("remote_management").beginObject()
                  .key("p").value("binary_sensor")
                  .key("name").value("Remote management")
                  .key("uniq_id").value("pctrl_remote_management")
                  .key("default_entity_id").value("binary_sensor.pctrl_remote_management")
                  .key("stat_t").value(base + "/state/remote_management")
                  .key("pl_on").value("ON")
                  .key("pl_off").value("OFF")
                  .key("icon").value("mdi:remote")
              .endObject();

        writer.key("version").beginObject()
                  .key("p").value("sensor")
                  .key("name").value("Version")
                  .key("uniq_id").value("pctrl_version")
                  .key("default_entity_id").value("sensor.pctrl_version")
                  .key("stat_t").value(base + "/state/version")
                  .key("entity_category").value("diagnostic")
                  .key("icon").value("mdi:information-outline")
              .endObject();

        // One set of entities per console user
        for(const auto& user : snapshot.users) {
            const std::string displayName = user.nickname.empty() ? user.uid : user.nickname;
            const std::string userStateTopic = stateTopic(base, user);

            addUserSensor(writer, user, "used", displayName + " used today", "mdi:timer-outline", userStateTopic + "/used");
            addUserSensor(writer, user, "remaining", displayName + " remaining", "mdi:timer-sand", userStateTopic + "/remaining");
            addUserSensor(writer, user, "bonus", displayName + " bonus today", "mdi:timer-plus-outline", userStateTopic + "/bonus");

            // Daily limit (writable)
            const std::string limitId = entityId(user, "limit");
            writer.key(limitId).beginObject()
                      .key("p").value("number")
                      .key("name").value(displayName + " daily limit")
                      .key("uniq_id").value("pctrl_" + limitId)
                      .key("default_entity_id").value("number.pctrl_" + sanitizeId(user.uid) + "_limit")
                      .key("cmd_t").value(commandTopic(base, user.uid, "limit"))
                      .key("cmd_tpl").value(std::string("{\"token\":\"") + config.token + "\",\"value\":{{ value }}}")
                      .key("stat_t").value(userStateTopic + "/limit")
                      .key("min").value(0)
                      .key("max").value(kMinutesPerDay)
                      .key("step").value(5)
                      .key("mode").value("slider")
                      .key("unit_of_meas").value("min")
                      .key("icon").value("mdi:timer-lock-outline")
                  .endObject();

            // Bed time (writable). 00:00 means "not set", as everywhere else.
            const std::string bedtimeId = entityId(user, "bedtime");
            writer.key(bedtimeId).beginObject()
                      .key("p").value("time")
                      .key("name").value(displayName + " bed time")
                      .key("uniq_id").value("pctrl_" + bedtimeId)
                      .key("default_entity_id").value("time.pctrl_" + sanitizeId(user.uid) + "_bedtime")
                      .key("cmd_t").value(commandTopic(base, user.uid, "bedtime"))
                      .key("cmd_tpl").value(std::string("{\"token\":\"") + config.token + "\",\"value\":\"{{ value }}\"}")
                      .key("stat_t").value(userStateTopic + "/bedtime")
                      .key("icon").value("mdi:weather-night")
                  .endObject();

            // Earliest play time (writable)
            const std::string startId = entityId(user, "start");
            writer.key(startId).beginObject()
                      .key("p").value("time")
                      .key("name").value(displayName + " play from")
                      .key("uniq_id").value("pctrl_" + startId)
                      .key("default_entity_id").value("time.pctrl_" + sanitizeId(user.uid) + "_start")
                      .key("cmd_t").value(commandTopic(base, user.uid, "start"))
                      .key("cmd_tpl").value(std::string("{\"token\":\"") + config.token + "\",\"value\":\"{{ value }}\"}")
                      .key("stat_t").value(userStateTopic + "/start")
                      .key("icon").value("mdi:clock-start")
                  .endObject();

            // Extra time button
            const std::string bonusId = entityId(user, "bonus_add");
            writer.key(bonusId).beginObject()
                      .key("p").value("button")
                      .key("name").value(displayName + " add 15 minutes")
                      .key("uniq_id").value("pctrl_" + bonusId)
                      .key("default_entity_id").value("button.pctrl_" + sanitizeId(user.uid) + "_bonus_add")
                      .key("cmd_t").value(commandTopic(base, user.uid, "bonus"))
                      .key("pl_prs").value(std::string("{\"token\":\"") + config.token + "\",\"value\":15}")
                      .key("icon").value("mdi:timer-plus")
                  .endObject();
        }

        writer.endObject(); // cmps
        writer.endObject(); // root

        return writer.ok() ? writer.str() : std::string();
    }

    /*! @brief Builds every retained state message.
     *
     * The messages are rebuilt at each publication and compared with the
     * previous ones by the bridge, so only the changes reach the broker.
     */
    std::vector<TopicValue> buildStates(const Snapshot& snapshot, const BridgeConfig& config) {
        const std::string& base = config.baseTopic;
        std::vector<TopicValue> messages;
        messages.reserve(8 + snapshot.users.size() * 6);

        messages.push_back({base + "/state/enabled", snapshot.enabled ? "ON" : "OFF"});
        messages.push_back({base + "/state/remote_management", snapshot.remoteManagement ? "ON" : "OFF"});
        messages.push_back({base + "/state/current_user", snapshot.currentUser.empty() ? "none" : snapshot.currentUser});
        messages.push_back({base + "/state/running_game", snapshot.runningTitle.empty() ? "none" : snapshot.runningTitle});
        messages.push_back({base + "/state/version", snapshot.version});

        for(const auto& user : snapshot.users) {
            const std::string prefix = stateTopic(base, user);

            messages.push_back({prefix + "/used", std::to_string(user.usedMinutes)});
            messages.push_back({prefix + "/remaining", std::to_string(remainingMinutes(user))});
            messages.push_back({prefix + "/bonus", std::to_string(user.bonusMinutes)});
            messages.push_back({prefix + "/limit", std::to_string(user.dailyLimit)});
            messages.push_back({prefix + "/bedtime", formatTimeOfDay(user.bedtime)});
            messages.push_back({prefix + "/start", formatTimeOfDay(user.gameStart)});
        }

        return messages;
    }

    /*! @brief Decodes the command kind and the user from a command topic. */
    Command decodeTopic(std::string_view topic, const BridgeConfig& config) {
        Command command;

        const std::string prefix = config.baseTopic + "/cmd/";
        if(topic.size() <= prefix.size() || topic.compare(0, prefix.size(), prefix) != 0) {
            return command;
        }

        const std::string_view rest = topic.substr(prefix.size());
        if(rest == "enabled") {
            command.kind = CommandKind::Enabled;
            return command;
        }

        const std::size_t separator = rest.rfind('/');
        if(separator == std::string_view::npos || separator == 0) {
            return command;
        }

        command.uid = std::string(rest.substr(0, separator));
        const std::string_view field = rest.substr(separator + 1);

        if(field == "limit") {
            command.kind = CommandKind::DailyLimit;
        } else if(field == "bedtime") {
            command.kind = CommandKind::Bedtime;
        } else if(field == "start") {
            command.kind = CommandKind::GameStart;
        } else if(field == "bonus") {
            command.kind = CommandKind::Bonus;
        } else {
            command.uid.clear();
        }

        return command;
    }

    /*! @brief Verifies the token and extracts the command value.
     *
     * A command is rejected (authorized stays false) when the token is missing
     * or does not match. The value is accepted either as a JSON number (number
     * entities) or as a string (time entities).
     */
    bool decodePayload(Command& command, std::string_view payload, const BridgeConfig& config) {
        if(command.kind == CommandKind::None) {
            command.error = "unknown command";
            return false;
        }

        // The token is inside the document, so it can only be verified after
        // the document has been parsed: reject an oversized payload first.
        if(payload.size() > kMaxCommandPayloadBytes + config.token.size()) {
            command.error = "payload too large";
            return false;
        }

        // A command is always a JSON object. Checking the outer characters first
        // rejects other documents without expanding them: an array of thousands
        // of values would otherwise allocate one Value per element.
        const auto first = payload.find_first_not_of(" \t\r\n");
        const auto last = payload.find_last_not_of(" \t\r\n");
        if(first == std::string_view::npos || payload[first] != '{' || payload[last] != '}') {
            command.error = "invalid payload";
            return false;
        }

        json::Value root;
        std::string parseError;
        if(!json::parse(std::string(payload), root, &parseError) || !root.isObject()) {
            command.error = "invalid payload";
            return false;
        }

        const std::string token = root.getString("token", "");
        if(config.token.empty() || !constantTimeEquals(token, config.token)) {
            command.error = "invalid token";
            return false;
        }

        // The button sends a fixed payload, everything else sends a value
        if(command.kind == CommandKind::Bonus && root.get("value") == nullptr) {
            command.value = 15;
            command.authorized = true;
            return true;
        }

        const json::Value* value = root.get("value");
        if(value == nullptr) {
            command.error = "missing value";
            return false;
        }

        switch(command.kind) {
            case CommandKind::Enabled: {
                if(!value->isNumber() && !value->isString() && value->type != json::Value::Type::Bool) {
                    command.error = "invalid value";
                    return false;
                }
                const bool enabled = value->type == json::Value::Type::Bool
                                   ? value->boolValue
                                   : (value->isNumber() ? value->numberValue != 0.0 : value->stringValue == "1");
                command.value = enabled ? 1 : 0;
                break;
            }
            case CommandKind::DailyLimit: {
                if(!value->isNumber() && !value->isString()) {
                    command.error = "invalid value";
                    return false;
                }
                const long long minutes = value->isNumber()
                                        ? static_cast<long long>(std::llround(value->numberValue))
                                        : std::atoll(value->stringValue.c_str());
                if(minutes < 0 || minutes > kMinutesPerDay) {
                    command.error = "limit out of range";
                    return false;
                }
                command.value = static_cast<std::int32_t>(minutes);
                break;
            }
            case CommandKind::Bonus: {
                if(!value->isNumber() && !value->isString()) {
                    command.error = "invalid value";
                    return false;
                }
                const long long minutes = value->isNumber()
                                        ? static_cast<long long>(std::llround(value->numberValue))
                                        : std::atoll(value->stringValue.c_str());
                if(minutes <= 0 || minutes > 240) {
                    command.error = "bonus out of range";
                    return false;
                }
                command.value = static_cast<std::int32_t>(minutes);
                break;
            }
            case CommandKind::Bedtime:
            case CommandKind::GameStart: {
                if(!value->isString()) {
                    command.error = "invalid time";
                    return false;
                }
                std::uint16_t minutes = 0;
                if(!parseTimeOfDay(value->stringValue, minutes)) {
                    command.error = "invalid time";
                    return false;
                }
                command.value = minutes;
                break;
            }
            default:
                command.error = "unsupported command";
                return false;
        }

        command.authorized = true;
        return true;
    }

}
