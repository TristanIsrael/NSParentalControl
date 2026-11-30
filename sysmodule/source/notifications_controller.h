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

#include <chrono>
#include <string>

class NotificationsController {
public:
    NotificationsController() = delete;

    static void notifyMonitoringStarted();
    static void notifyRemainingTime(int remainingTimeInMinutes);
    static void notifyRemainingSeconds(int remainingSeconds);
    static void notifyTitleNotAllowed();

    /*! @brief Sends an attention notification telling that the settings were changed remotely.
     * @param message The (already translated) message to display. */
    static void notifyRemoteSettingsChanged(const std::string& message);

    /*! @brief Sends an attention notification telling that extra time was requested. */
    static void notifyExtraTimeRequested();

    /*! @brief Sends an attention notification telling that the extra time request was dismissed. */
    static void notifyExtraTimeDismissed();
};
