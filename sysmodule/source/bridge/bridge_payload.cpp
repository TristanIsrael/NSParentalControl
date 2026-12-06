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

#include <charconv>
#include <cmath>
#include <cstdio>
#include <system_error>

namespace {

    using alefbet::pctrl::bridge::UserSnapshot;
    using alefbet::pctrl::bridge::payload::DiscoveryComponent;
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
    std::string entityId(const UserSnapshot& user, const std::string& field) {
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

    /*! @brief Result of the strict parsing of a numeric command value. */
    enum class IntegerParse {
        Ok,
        Invalid,
        OutOfRange
    };

    /*! @brief Tells whether a character is an ASCII digit. */
    bool isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    /*! @brief Parses exactly "HH:MM" or "HH:MM:SS" into minutes since midnight.
     *
     * The text must have exactly five or eight characters, two-digit fields and
     * colons at the expected positions. Trailing characters, a sign, a space or
     * a one-digit field are rejected. The seconds, when present, are validated
     * but not stored: the console keeps the playtime window in minutes.
     *
     * @return true when the value is a valid time of day.
     */
    bool parseTimeOfDay(const std::string& text, std::uint16_t& minutes) {
        if(text.size() != 5 && text.size() != 8) {
            return false;
        }

        const bool withSeconds = text.size() == 8;
        if(text[2] != ':' || (withSeconds && text[5] != ':')) {
            return false;
        }

        for(std::size_t i = 0 ; i < text.size() ; i++) {
            if(i == 2 || (withSeconds && i == 5)) {
                continue;
            }
            if(!isDigit(text[i])) {
                return false;
            }
        }

        const int hours = (text[0] - '0') * 10 + (text[1] - '0');
        const int mins = (text[3] - '0') * 10 + (text[4] - '0');
        const int secs = withSeconds ? (text[6] - '0') * 10 + (text[7] - '0') : 0;
        if(hours > 23 || mins > 59 || secs > 59) {
            return false;
        }

        minutes = static_cast<std::uint16_t>(hours * 60 + mins);
        return true;
    }

    /*! @brief Parses a command value as an integer in a closed range.
     *
     * A JSON number must be finite and integral (75.0 is accepted, 75.5 is
     * not). A JSON string must be a plain decimal integer with no sign, space,
     * unit or trailing character. This is deliberately stricter than a partial
     * `atoll`/`sscanf` conversion: an invalid value can never silently become
     * zero (which would disable the control or block the user).
     */
    IntegerParse parseInteger(const json::Value& value, long long minimum, long long maximum, long long& out) {
        long long parsed = 0;

        if(value.isNumber()) {
            const double number = value.numberValue;
            if(!std::isfinite(number) || std::trunc(number) != number) {
                return IntegerParse::Invalid;
            }
            if(number < static_cast<double>(minimum) || number > static_cast<double>(maximum)) {
                return IntegerParse::OutOfRange;
            }
            parsed = static_cast<long long>(number);
        } else if(value.isString()) {
            const std::string& text = value.stringValue;
            if(text.empty()) {
                return IntegerParse::Invalid;
            }

            const char* const end = text.data() + text.size();
            if(text[0] == '-' || text[0] == '+') {
                return IntegerParse::Invalid;
            }
            const auto result = std::from_chars(text.data(), end, parsed);
            if(result.ec == std::errc::result_out_of_range) {
                return IntegerParse::OutOfRange;
            }
            if(result.ec != std::errc{} || result.ptr != end) {
                return IntegerParse::Invalid;
            }
            if(parsed < minimum || parsed > maximum) {
                return IntegerParse::OutOfRange;
            }
        } else {
            return IntegerParse::Invalid;
        }

        out = parsed;
        return IntegerParse::Ok;
    }

    /*! @brief Parses the `enabled` command with its documented forms only.
     *
     * Accepted: the JSON booleans, the JSON numbers 0/1 (or their integral
     * float spelling), and the strings "0", "1", "true", "false", "ON" and
     * "OFF". The Home Assistant templates send 0/1, but the other forms are
     * the conventional MQTT payloads and are safe to document.
     */
    bool parseEnabledValue(const json::Value& value, bool& enabled) {
        if(value.type == json::Value::Type::Bool) {
            enabled = value.boolValue;
            return true;
        }

        if(value.isNumber()) {
            long long number = 0;
            if(parseInteger(value, 0, 1, number) != IntegerParse::Ok) {
                return false;
            }
            enabled = number != 0;
            return true;
        }

        if(value.isString()) {
            const std::string& text = value.stringValue;
            if(text == "1" || text == "true" || text == "ON") {
                enabled = true;
                return true;
            }
            if(text == "0" || text == "false" || text == "OFF") {
                enabled = false;
                return true;
            }
        }

        return false;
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

    /*! @brief Records the id and platform of a component added to the payload. */
    void addComponent(std::vector<DiscoveryComponent>* components,
                      const std::string& id,
                      const char* platform) {
        if(components != nullptr) {
            components->push_back({id, platform});
        }
    }

    /*! @brief Adds a metric sensor of a user to the discovery payload. */
    void addUserSensor(json::Writer& components,
                       const UserSnapshot& user,
                       const char* field,
                       const std::string& name,
                       const char* icon,
                       const std::string& stateTopicFull,
                       std::vector<DiscoveryComponent>* discovered) {
        const std::string id = entityId(user, field);
        addComponent(discovered, id, "sensor");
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
     * Only the entities that exist are published. The write entities embed the
     * token in their command template, so the Home Assistant side needs no
     * configuration at all; without a valid token they are omitted and the
     * bridge stays read-only.
     */
    std::string buildDiscovery(const Snapshot& snapshot,
                               const BridgeConfig& config,
                               std::vector<DiscoveryComponent>* components) {
        const std::string& base = config.baseTopic;
        const bool writable = config.hasValidToken();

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

        // Global entities. The enabled switch is writable: it is only exposed
        // when a valid token can protect its command template.
        if(writable) {
            addComponent(components, "enabled", "switch");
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

            // Global dismiss button of the extra time request (no user)
            addComponent(components, "extra_time_dismiss", "button");
            writer.key("extra_time_dismiss").beginObject()
                      .key("p").value("button")
                      .key("name").value("Dismiss extra time request")
                      .key("uniq_id").value("pctrl_extra_time_dismiss")
                      .key("default_entity_id").value("button.pctrl_extra_time_dismiss")
                      .key("cmd_t").value(base + "/cmd/extra_time/dismiss")
                      .key("pl_prs").value(std::string("{\"token\":\"") + config.token + "\"}")
                      .key("icon").value("mdi:timer-off-outline")
                  .endObject();
        }

        // Extra time request: one global sensor, detailed by its attributes
        addComponent(components, "extra_time_request", "binary_sensor");
        writer.key("extra_time_request").beginObject()
                  .key("p").value("binary_sensor")
                  .key("name").value("Extra time requested")
                  .key("uniq_id").value("pctrl_extra_time_request")
                  .key("default_entity_id").value("binary_sensor.pctrl_extra_time_request")
                  .key("stat_t").value(base + "/state/extra_time_request")
                  .key("json_attr_t").value(base + "/state/extra_time_request/attributes")
                  .key("pl_on").value("ON")
                  .key("pl_off").value("OFF")
                  .key("icon").value("mdi:timer-alert")
              .endObject();

        addComponent(components, "current_user", "sensor");
        writer.key("current_user").beginObject()
                  .key("p").value("sensor")
                  .key("name").value("Current user")
                  .key("uniq_id").value("pctrl_current_user")
                  .key("default_entity_id").value("sensor.pctrl_current_user")
                  .key("stat_t").value(base + "/state/current_user")
                  .key("icon").value("mdi:account")
              .endObject();

        addComponent(components, "running_game", "sensor");
        writer.key("running_game").beginObject()
                  .key("p").value("sensor")
                  .key("name").value("Running game")
                  .key("uniq_id").value("pctrl_running_game")
                  .key("default_entity_id").value("sensor.pctrl_running_game")
                  .key("stat_t").value(base + "/state/running_game")
                  .key("icon").value("mdi:gamepad-variant")
              .endObject();

        addComponent(components, "remote_management", "binary_sensor");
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

        addComponent(components, "version", "sensor");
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

            addUserSensor(writer, user, "used", displayName + " used today", "mdi:timer-outline", userStateTopic + "/used", components);
            addUserSensor(writer, user, "remaining", displayName + " remaining", "mdi:timer-sand", userStateTopic + "/remaining", components);
            addUserSensor(writer, user, "bonus", displayName + " bonus today", "mdi:timer-plus-outline", userStateTopic + "/bonus", components);

            if(!writable) {
                continue;
            }

            // Daily limit (writable)
            const std::string limitId = entityId(user, "limit");
            addComponent(components, limitId, "number");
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
            addComponent(components, bedtimeId, "time");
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
            addComponent(components, startId, "time");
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

            // Extra time buttons: 15, 30 and 60 minutes. The 15-minute entity
            // keeps its original id and unique id for existing installations.
            const auto addBonusButton = [&](const std::string& field,
                                            const std::string& minutesLabel,
                                            std::uint16_t minutes) {
                const std::string id = entityId(user, field);
                addComponent(components, id, "button");
                writer.key(id).beginObject()
                          .key("p").value("button")
                          .key("name").value(displayName + " add " + minutesLabel + " minutes")
                          .key("uniq_id").value("pctrl_" + id)
                          .key("default_entity_id").value("button.pctrl_" + sanitizeId(user.uid) + "_" + field)
                          .key("cmd_t").value(commandTopic(base, user.uid, "bonus"))
                          .key("pl_prs").value(std::string("{\"token\":\"") + config.token + "\",\"value\":" + std::to_string(minutes) + "}")
                          .key("icon").value("mdi:timer-plus")
                      .endObject();
            };

            addBonusButton("bonus_add", "15", 15);
            addBonusButton("bonus_add_30", "30", 30);
            addBonusButton("bonus_add_60", "60", 60);
        }

        writer.endObject(); // cmps
        writer.endObject(); // root

        return writer.ok() ? writer.str() : std::string();
    }

    /*! @brief Builds the removal form of a device discovery payload.
     *
     * Home Assistant removes a component only when the device discovery
     * payload declares it with its `platform` option and no other option at
     * all. An omitted component is kept as-is, which is why the bridge sends
     * this payload before the regular one when a console user disappears.
     */
    std::string buildDiscoveryRemoval(const std::vector<DiscoveryComponent>& components,
                                      const Snapshot& snapshot) {
        if(components.empty()) {
            return std::string();
        }

        json::Writer writer;
        writer.beginObject();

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

        writer.key("cmps").beginObject();
        for(const auto& component : components) {
            writer.key(component.id)
                  .beginObject()
                      .key("p").value(component.platform)
                  .endObject();
        }
        writer.endObject(); // cmps
        writer.endObject(); // root

        return writer.ok() ? writer.str() : std::string();
    }

    /*! @brief Returns the components of the previous payload that disappeared. */
    std::vector<DiscoveryComponent> removedComponents(const std::vector<DiscoveryComponent>& previous,
                                                      const std::vector<DiscoveryComponent>& current) {
        std::vector<DiscoveryComponent> removed;
        for(const auto& old : previous) {
            bool present = false;
            for(const auto& now : current) {
                if(old.id == now.id && old.platform == now.platform) {
                    present = true;
                    break;
                }
            }
            if(!present) {
                removed.push_back(old);
            }
        }
        return removed;
    }

    /*! @brief Builds every retained state message.
     *
     * The messages are rebuilt at each publication and compared with the
     * previous ones by the bridge, so only the changes reach the broker.
     */
    std::vector<TopicValue> buildStates(const Snapshot& snapshot, const BridgeConfig& config) {
        const std::string& base = config.baseTopic;
        std::vector<TopicValue> messages;
        messages.reserve(10 + snapshot.users.size() * 6);

        messages.push_back({base + "/state/enabled", snapshot.enabled ? "ON" : "OFF"});
        messages.push_back({base + "/state/remote_management", snapshot.remoteManagement ? "ON" : "OFF"});
        messages.push_back({base + "/state/current_user", snapshot.currentUser.empty() ? "none" : snapshot.currentUser});
        messages.push_back({base + "/state/running_game", snapshot.runningTitle.empty() ? "none" : snapshot.runningTitle});
        messages.push_back({base + "/state/version", snapshot.version});
        messages.push_back({base + "/state/extra_time_request", snapshot.extraTimeRequest.pending ? "ON" : "OFF"});
        messages.push_back({base + "/state/extra_time_request/attributes",
                            buildExtraTimeRequestAttributes(snapshot.extraTimeRequest)});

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

    /*! @brief Builds the JSON attributes of the extra time request sensor.
     *
     * The object stays empty when no request is pending: the topic is retained,
     * so it must not keep the details of a request that was granted, dismissed
     * or expired.
     */
    std::string buildExtraTimeRequestAttributes(const ExtraTimeRequestSnapshot& request) {
        json::Writer writer;
        writer.beginObject();

        if(request.pending) {
            writer.key("uid").value(request.uid)
                  .key("nickname").value(request.nickname)
                  .key("pending_minutes").value(static_cast<unsigned>(request.pendingMinutes))
                  .key("remaining_minutes").value(static_cast<unsigned>(request.remainingMinutes));
        }

        writer.endObject();
        return writer.ok() ? writer.str() : std::string("{}");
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

        // Global command without a user segment
        if(rest == "extra_time/dismiss") {
            command.kind = CommandKind::DismissExtraTime;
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
     * or does not match. Numeric values are parsed strictly (a full conversion
     * with no sign, unit, space or trailing character for strings, an integral
     * number in range for JSON numbers); the `enabled` command only accepts its
     * documented forms. An invalid value is therefore rejected instead of
     * silently becoming zero.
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
        if(!config.hasValidToken() || !constantTimeEquals(token, config.token)) {
            command.error = "invalid token";
            return false;
        }

        // The dismiss button only carries the token, like the bonus button
        if(command.kind == CommandKind::DismissExtraTime) {
            if(root.get("value") != nullptr) {
                command.error = "unexpected value";
                return false;
            }
            command.authorized = true;
            return true;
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
                bool enabled = false;
                if(!parseEnabledValue(*value, enabled)) {
                    command.error = "invalid value";
                    return false;
                }
                command.value = enabled ? 1 : 0;
                break;
            }
            case CommandKind::DailyLimit: {
                long long minutes = 0;
                const IntegerParse parsed = parseInteger(*value, 0, kMinutesPerDay, minutes);
                if(parsed == IntegerParse::Invalid) {
                    command.error = "invalid value";
                    return false;
                }
                if(parsed == IntegerParse::OutOfRange) {
                    command.error = "limit out of range";
                    return false;
                }
                command.value = static_cast<std::int32_t>(minutes);
                break;
            }
            case CommandKind::Bonus: {
                long long minutes = 0;
                const IntegerParse parsed = parseInteger(*value, 1, 240, minutes);
                if(parsed == IntegerParse::Invalid) {
                    command.error = "invalid value";
                    return false;
                }
                if(parsed == IntegerParse::OutOfRange) {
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
