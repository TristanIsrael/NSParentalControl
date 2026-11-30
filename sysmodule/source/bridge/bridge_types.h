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

#include <cstdint>
#include <string>
#include <vector>

namespace alefbet::pctrl::bridge {

    /*! @brief Per-user data published to Home Assistant.
     *
     * Everything is in minutes; `bedtime` and `gameStart` are minutes since
     * midnight (0 means "not set", as in the rest of the application).
     */
    struct UserSnapshot {
        std::string uid;             ///< Account UID as used by the settings ("high:low").
        std::string nickname;        ///< Profile nickname.
        std::uint16_t usedMinutes = 0;    ///< Minutes played today.
        std::uint16_t dailyLimit = 0;     ///< Configured daily limit (0 = not set).
        std::uint16_t bonusMinutes = 0;   ///< Extra minutes granted for today through Home Assistant.
        std::uint16_t bedtime = 0;        ///< Bed time in minutes since midnight (0 = not set).
        std::uint16_t gameStart = 0;      ///< Earliest play time in minutes since midnight (0 = not set).
    };

    /*! @brief Extra time request waiting for a parent decision. */
    struct ExtraTimeRequestSnapshot {
        bool pending = false;              ///< A request is waiting for a parent.
        std::string uid;                   ///< Account UID of the child who asked (empty when none).
        std::string nickname;              ///< Nickname of that child (or its UID when unknown).
        std::uint16_t pendingMinutes = 0;  ///< Minutes since the request.
        std::uint16_t remainingMinutes = 0; ///< Minutes left today for that child (0 when unknown).
    };

    /*! @brief State of the console published to Home Assistant. */
    struct Snapshot {
        bool enabled = true;                 ///< Parental control enabled on the console.
        bool remoteManagement = false;       ///< Remote writes allowed (opt-in from the console).
        std::string version;                 ///< Sysmodule version.
        std::string currentUserUid;          ///< UID of the user currently playing (empty if none).
        std::string currentUser;             ///< Nickname of the user currently playing (empty if none).
        std::string runningTitle;            ///< Name of the running application (empty if none).
        std::string runningTitleId;          ///< Title ID of the running application, in hex (empty if none).
        std::vector<UserSnapshot> users;     ///< One entry per console user.
        ExtraTimeRequestSnapshot extraTimeRequest; ///< Pending extra time request, if any.
    };

    /*! @brief A topic/payload pair, relative to the configured base topic. */
    struct TopicValue {
        std::string topic;    ///< Full topic.
        std::string payload;  ///< Payload.
    };

}
