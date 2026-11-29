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
#include <switch.h>
#include <atomic>
#include <mutex>
#include "database/history.h"
#include "service.h"
#include "helpers.h"

using namespace alefbet::pctrl::helpers;

namespace alefbet::pctrl::srv {

    /*! \brief The monitor class is used to monitor applications usage and update the database records.
    */
    class Monitor {
        public:            
            void start();
            void stop();
            void loop();
            bool isRunning() const {
                return running_;
            }            

            void setService(alefbet::pctrl::srv::Service* service) {
                service_ = service;
                service->setMonitor(this);
            }

            // Called by the monitor and by the IPC service threads
            u16 getAdjustedCurrentTime() {
                std::lock_guard<std::mutex> lock(timeMutex_);
                const auto currentTime = getCurrentTimeInMinutesSinceMidnight();
                return getAdjustedTime(currentTime, lastTime_, lastSteadySeconds_, timeJumpOffset_);
            }

            void resetTimeJumpState() {
                std::lock_guard<std::mutex> lock(timeMutex_);
                resetAdjustedTimeState(lastTime_, lastSteadySeconds_, timeJumpOffset_);
            }

        private:
            void waitForNextIteration(u64& nextIterationNs);
            void enforceRulesForRunningApplication();
            bool isRunningApplicationBlocked(u64 pid, bool* titleBlocked = nullptr);
            void stopApplication(u64 pid);
            bool isUserContextSettled(u64 pid);

        private:
            alefbet::pctrl::srv::Service* service_ = nullptr;
            std::atomic<bool> running_{false};
            std::atomic<bool> notified_{false};
            u64 currentTitle_ = 0;
            std::mutex timeMutex_;
            u16 lastTime_ = 0;
            s64 lastSteadySeconds_ = -1; // Steady clock at the last time observation, -1 if none
            s32 timeJumpOffset_ = 0;

            // Launch of the running application (used only by the monitor thread)
            u64 launchPid_ = 0;
            u64 launchTimeNs_ = 0;
            bool userSelectionSeen_ = false;
            bool userSelectedBeforeLaunch_ = false;
    };    

};