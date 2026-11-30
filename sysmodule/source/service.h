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
#include <vector>
#include <atomic>
#include <functional>
#include "ipc/Server.hpp"
//#include "gui_controller.h"
//#include "pctrl_screen.hpp"

namespace alefbet::pctrl::bridge {
    class Bridge;
}

namespace alefbet::pctrl::srv {

    class Monitor;
    constexpr SmServiceName service_name_ = smEncodeName("pctrl");    

    class Service {
        public:
            Service(Ipc::Server* ipcServer);
            ~Service();
            
            void listen();
            /*GuiController&& gui() {
                return std::move(gui_);
            }*/

            void setMonitor(Monitor* monitor) {
                monitor_ = monitor;
            }

            void setBridge(bridge::Bridge* bridge) {
                bridge_ = bridge;
            }

            void showScreenTimeout(u64 targetPid, const std::function<bool()>& stillBlocked = nullptr);

        private:
            Ipc::Result commandThread(Ipc::Request*);

            // Handlers            
            Ipc::Result getRunningApplication(Ipc::Request*);
            
            Ipc::Result getCurrentUserUid(Ipc::Request*);
            Ipc::Result getCurrentUserNickname(Ipc::Request*);       
            
            Ipc::Result getUserUsageTime(Ipc::Request*);
            Ipc::Result getUserRemainingTime(Ipc::Request*);
            Ipc::Result setUserDailyLimit(Ipc::Request*);
            Ipc::Result getUserDailyLimit(Ipc::Request*);

            Ipc::Result setAdminPin(Ipc::Request*);
            Ipc::Result verifyAdminPin(Ipc::Request*);

            Ipc::Result setWorkingMode(Ipc::Request*);
            Ipc::Result getWorkingMode(Ipc::Request*);
            
            Ipc::Result setShowRemainingTime(Ipc::Request*);
            Ipc::Result getShowRemainingTime(Ipc::Request*);

            Ipc::Result getBlacklistedTitlesCount(Ipc::Request*);
            Ipc::Result getBlacklistedTitle(Ipc::Request*);
            Ipc::Result addTitleToBlacklist(Ipc::Request*);
            Ipc::Result removeTitleFromBlacklist(Ipc::Request*);
            Ipc::Result setBedtime(Ipc::Request*);
            Ipc::Result getBedtime(Ipc::Request*);

            Ipc::Result setGameStartTime(Ipc::Request*);
            Ipc::Result getGameStartTime(Ipc::Request*);
            
            Ipc::Result isEnabled(Ipc::Request*);
            Ipc::Result setEnabled(Ipc::Request*);
            
            Ipc::Result getCurrentVersion(Ipc::Request*);
            Ipc::Result setLogLevel(Ipc::Request*);
            Ipc::Result getLogLevel(Ipc::Request*);
            
            Ipc::Result isDatabaseTampered(Ipc::Request*);
            Ipc::Result isMustUpgradeDatabase(Ipc::Request*);
            Ipc::Result cancelScreenTimeout(Ipc::Request*);
            Ipc::Result getAdjustedCurrentTime(Ipc::Request*);            

            Ipc::Result getBridgeStatus(Ipc::Request*);
            Ipc::Result setRemoteManagement(Ipc::Request*);

            Ipc::Result requestExtraTime(Ipc::Request*);
            Ipc::Result getExtraTimeRequestStatus(Ipc::Request*);

        private:
            bool is_ready_ = false;
            bool session_opened_ = false;
            Ipc::Server *ipcServer_ = nullptr;
            //GuiController gui_;
            bool enabled_ = true;
            Monitor* monitor_ = nullptr;
            bridge::Bridge* bridge_ = nullptr;
            std::atomic<bool> timeout_cancelled_ = false;
            u64 timeout_target_pid_ = 0;
    };

}

