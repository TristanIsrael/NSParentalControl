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

#include "extra_time_request.h"

#include <mutex>

namespace {

    /*! @brief The single pending request, shared by the IPC and bridge threads.
     *
     * The store is intentionally not persisted: a reboot drops the request,
     * while the granted bonus minutes stay in the existing day-scoped setting.
     */
    std::mutex& storeMutex() {
        static std::mutex mutex;
        return mutex;
    }

    /*! @brief The single pending request (empty when there is none). */
    std::optional<alefbet::pctrl::extra_time::PendingRequest>& store() {
        static std::optional<alefbet::pctrl::extra_time::PendingRequest> request;
        return request;
    }

    /*! @brief Returns the elapsed seconds since a request, never negative. */
    std::uint64_t elapsedSeconds(const alefbet::pctrl::extra_time::PendingRequest& request,
                                 std::uint64_t now) {
        return now >= request.requestedAt ? now - request.requestedAt : 0;
    }

    /*! @brief Tells whether a request reached its timeout.
     *
     * @param request The request to check.
     * @param now Current steady-clock time, in seconds.
     */
    bool isExpired(const alefbet::pctrl::extra_time::PendingRequest& request, std::uint64_t now) {
        return elapsedSeconds(request, now) >= alefbet::pctrl::extra_time::kRequestTimeoutSeconds;
    }

}

namespace alefbet::pctrl::extra_time {

    /*! @brief Records a new request, replacing an expired one.
     *
     * Only one request can wait for a decision at a time, across all users: a
     * second request is refused while the first one is still pending. An
     * expired request is discarded, so there is no cooldown after the timeout.
     *
     * @param uid Account UID of the requesting user.
     * @param now Current steady-clock time, in seconds.
     * @return Accepted when the request was recorded, Pending otherwise.
     */
    RequestResult request(const std::string& uid, std::uint64_t now) {
        std::lock_guard<std::mutex> lock(storeMutex());

        if(store().has_value()) {
            if(!isExpired(*store(), now)) {
                return RequestResult::Pending;
            }
            store().reset();
        }

        store() = PendingRequest{uid, now};
        return RequestResult::Accepted;
    }

    /*! @brief Returns the pending request, dropping it once it expired.
     *
     * @param now Current steady-clock time, in seconds.
     * @return The pending request, or an empty value.
     */
    std::optional<PendingRequest> pending(std::uint64_t now) {
        std::lock_guard<std::mutex> lock(storeMutex());

        if(store().has_value() && isExpired(*store(), now)) {
            store().reset();
        }

        return store();
    }

    /*! @brief Returns the age of the pending request in whole minutes.
     *
     * @param now Current steady-clock time, in seconds.
     * @return Minutes since the request, or 0 when no request is pending.
     */
    std::uint16_t pendingMinutes(std::uint64_t now) {
        std::lock_guard<std::mutex> lock(storeMutex());

        if(!store().has_value() || isExpired(*store(), now)) {
            return 0;
        }

        return static_cast<std::uint16_t>(elapsedSeconds(*store(), now) / 60);
    }

    /*! @brief Clears the request only when it was made by @p uid.
     *
     * A parent granting time to another user must not silently drop the
     * pending request of a different child.
     *
     * @param uid Account UID expected to own the request.
     * @return true when a matching request was cleared.
     */
    bool clear(const std::string& uid) {
        std::lock_guard<std::mutex> lock(storeMutex());

        if(!store().has_value() || store()->uid != uid) {
            return false;
        }

        store().reset();
        return true;
    }

    /*! @brief Clears the pending request, whoever asked.
     *
     * Used by the Home Assistant "Dismiss request" button and when the
     * parental control is disabled from the console.
     */
    void clearAll() {
        std::lock_guard<std::mutex> lock(storeMutex());
        store().reset();
    }

    /*! @brief Clears the store; only meant for the host tests.
     *
     * The production code calls clearAll(), which carries the same behaviour
     * with an explicit intent.
     */
    void reset() {
        clearAll();
    }

}
