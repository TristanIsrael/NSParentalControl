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
#include "bridge_types.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace alefbet::pctrl::bridge::payload {

    /*! @brief Kinds of write commands accepted from Home Assistant. */
    enum class CommandKind {
        None,        ///< Unknown topic.
        DailyLimit,  ///< Sets the daily limit of a user (minutes).
        Bedtime,     ///< Sets the bed time of a user (minutes since midnight).
        GameStart,   ///< Sets the earliest play time of a user (minutes since midnight).
        Bonus,       ///< Grants extra minutes to a user for today.
        Enabled,     ///< Enables or disables the parental control.
        DismissExtraTime ///< Dismisses the pending extra time request (global, no user).
    };

    /*! @brief A command decoded from an MQTT message. */
    struct Command {
        CommandKind kind = CommandKind::None; ///< Command type.
        std::string uid;                      ///< Account UID for the per-user commands.
        std::int32_t value = 0;               ///< Minutes, minutes since midnight, or 0/1.
        bool authorized = false;              ///< true when the token matched.
        std::string error;                    ///< Reason when the message was rejected.
    };

    /*! @brief Identity and platform of one component of the discovery payload. */
    struct DiscoveryComponent {
        std::string id;        ///< Component id under the `cmps` mapping.
        std::string platform;  ///< Home Assistant platform (`p`), e.g. "sensor".
    };

    /*! @brief Builds the discovery topic of the device. */
    std::string discoveryTopic(const BridgeConfig& config);

    /*! @brief Builds the retained discovery payload describing every entity.
     *
     * The payload uses the MQTT device discovery format, so a single retained
     * message creates (or updates) the device and all its entities in Home
     * Assistant. Each writable entity embeds the command template, token
     * included, so no YAML is needed on the Home Assistant side.
     *
     * When the configured token is missing or invalid, the writable entities
     * are omitted: the bridge remains read-only and no command template with a
     * broken or empty token is published.
     *
     * @param snapshot Current console state.
     * @param config Bridge configuration.
     * @param components Optional; receives the id and platform of every
     *        component present in the payload, used to clean up the components
     *        of a user removed from the console.
     * @return The JSON payload, or an empty string on serialization error.
     */
    std::string buildDiscovery(const Snapshot& snapshot,
                               const BridgeConfig& config,
                               std::vector<DiscoveryComponent>* components = nullptr);

    /*! @brief Builds the removal form of a device discovery payload.
     *
     * Home Assistant does not remove a component that simply disappears from
     * the `cmps` mapping: it must first receive the component with only its
     * `platform` option. The returned payload contains exactly that form for
     * every component of @p components, and must be published (retained, on the
     * device discovery topic) before the regular payload omitting them.
     *
     * @param components Components to remove.
     * @param snapshot Current console state (version of the origin/device).
     * @return The JSON payload, or an empty string when there is nothing to
     *         remove or on serialization error.
     */
    std::string buildDiscoveryRemoval(const std::vector<DiscoveryComponent>& components,
                                      const Snapshot& snapshot);

    /*! @brief Returns the components of @p previous that are absent from @p current.
     *
     * Both lists come from buildDiscovery(). A component is kept only when its
     * id and platform are unchanged; a platform change is therefore treated as
     * a replacement, so Home Assistant removes the old component before the new
     * one is created.
     *
     * @param previous Components of the last published discovery payload.
     * @param current Components of the new discovery payload.
     * @return Components to remove with buildDiscoveryRemoval().
     */
    std::vector<DiscoveryComponent> removedComponents(const std::vector<DiscoveryComponent>& previous,
                                                      const std::vector<DiscoveryComponent>& current);

    /*! @brief Builds the retained state messages (topic suffix and payload).
     *
     * A user without a daily limit is published with a limit of 0, which is how
     * the console itself treats it (no time left), so Home Assistant never
     * reports a remaining time that the console would not honour.
     */
    std::vector<TopicValue> buildStates(const Snapshot& snapshot, const BridgeConfig& config);

    /*! @brief Builds the JSON attributes of the extra time request sensor.
     *
     * Returns `{}` when no request is pending, so the retained attributes topic
     * never keeps the details of a request that was granted or expired.
     *
     * @param request Pending request details.
     * @return A JSON object with uid, nickname, pending_minutes and
     *         remaining_minutes, or an empty object.
     */
    std::string buildExtraTimeRequestAttributes(const ExtraTimeRequestSnapshot& request);

    /*! @brief Topic of the availability (online/offline) message. */
    std::string availabilityTopic(const BridgeConfig& config);

    /*! @brief Extracts the command kind and the user from a command topic.
     *
     * @param topic Topic of the received message.
     * @param config Bridge configuration (base topic).
     * @return The decoded command; kind is None for an unknown topic.
     */
    Command decodeTopic(std::string_view topic, const BridgeConfig& config);

    /*! @brief Verifies and extracts the value of a command payload.
     *
     * The payload is the JSON object published by Home Assistant
     * (`{"token":"...","value":...}`), or the static payload of a button.
     * Documents that are not a JSON object, or that do not fit in the small
     * command budget, are rejected before being parsed. Retained messages must
     * be filtered out by the caller: the broker replays them on every
     * subscription.
     *
     * @param command Command decoded from the topic, updated in place.
     * @param payload Message payload.
     * @param config Bridge configuration (expected token).
     * @return true when the command is valid and authorised.
     */
    bool decodePayload(Command& command, std::string_view payload, const BridgeConfig& config);

}
