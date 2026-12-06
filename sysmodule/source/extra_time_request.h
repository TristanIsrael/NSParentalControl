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
#include <optional>
#include <string>

namespace alefbet::pctrl::extra_time {

    /*! @brief Lifetime of a pending request, in seconds (30 minutes). */
    constexpr std::uint64_t kRequestTimeoutSeconds = 30 * 60;

    /*! @brief A request waiting for a parent decision. */
    struct PendingRequest {
        std::string uid;              ///< Account UID of the child who asked.
        std::uint64_t requestedAt = 0; ///< Request time, in steady-clock seconds.
    };

    /*! @brief Outcome of a new request. */
    enum class RequestResult {
        Accepted,  ///< The request was recorded.
        Pending    ///< Another request is already pending.
    };

    /*! @brief Records a request for the user, unless one is already pending.
     *
     * A request that already expired does not block the new one: there is no
     * cooldown, so a child can ask again as soon as the previous request was
     * granted, dismissed or expired.
     *
     * @param uid Account UID of the requesting user.
     * @param now Current steady-clock time, in seconds.
     * @return Accepted when the request was recorded, Pending when another
     *         request is still waiting for a decision.
     */
    RequestResult request(const std::string& uid, std::uint64_t now);

    /*! @brief Returns the pending request, or an empty value.
     *
     * The request is dropped (and an empty value returned) when it is at least
     * kRequestTimeoutSeconds old.
     *
     * @param now Current steady-clock time, in seconds.
     */
    std::optional<PendingRequest> pending(std::uint64_t now);

    /*! @brief Returns the age of the pending request in minutes (0 when none).
     *
     * @param now Current steady-clock time, in seconds.
     */
    std::uint16_t pendingMinutes(std::uint64_t now);

    /*! @brief Clears the pending request when it belongs to @p uid.
     *
     * @param uid Account UID expected to own the request.
     * @return true when a matching request was cleared.
     */
    bool clear(const std::string& uid);

    /*! @brief Clears the pending request, whoever asked. */
    void clearAll();

    /*! @brief Clears the store between two tests. */
    void reset();

}
