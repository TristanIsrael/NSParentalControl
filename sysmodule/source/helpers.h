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
#include <string>
#include <vector>
#include <switch.h>
#include "logger.h"
#include "playtime_rules.h"

namespace alefbet::pctrl {

    #define TRY_AND_LOG(res_expr, message)                                      \
    {                                                                           \
        const auto _tmp_r_try_rc = (res_expr);                                  \
        if (R_FAILED(_tmp_r_try_rc)) {                                          \
            logger::logError("%s. Error %i:%i\n", message, R_MODULE(_tmp_r_try_rc), R_DESCRIPTION(_tmp_r_try_rc));     \
            return;                                                             \
        }                                                                       \
    } 

    #define TRY_AND_RETURN(res_expr, message)                                   \
    {                                                                           \
        const auto _tmp_r_try_rc = (res_expr);                                  \
        if (R_FAILED(_tmp_r_try_rc)) {                                          \
            logger::logError("%s. Error %i:%i\n", message, R_MODULE(_tmp_r_try_rc), R_DESCRIPTION(_tmp_r_try_rc));     \
            return _tmp_r_try_rc;                                               \
        }                                                                       \
        return 0;                                                               \
    }

    using UserUid = std::string;
    using UserNickname = std::string;
    constexpr u16 USERID_MAXSIZE = 129; //64*2+1    

    namespace structs {

        struct UserData {
            AccountUid uid;
            UserNickname nickname;

            bool isValid() const {
                return accountUidIsValid(&uid) && nickname.substr(0, 4) != "ERR#";
            }

            bool operator==(const UserData& other) const {
                return uid.uid[0] == other.uid.uid[0] && uid.uid[1] == other.uid.uid[1];
            }

            void clear() {
                uid.uid[0] = 0;
                uid.uid[1] = 0;
                nickname.clear();
            }
            
        };

    }

    namespace helpers {        
        std::string titleIdToString(u64 titleId);
        UserUid accountUidToString(AccountUid uid);
        AccountUid accountUidFromString(const UserUid& uid);

        structs::UserData getCurrentUser();
        structs::UserData getUserFromAccountUid(AccountUid uid);
        u64 getRunningApplicationPid();
        bool isUserSelectionInProgress();
        bool isUserSelectedBeforeLaunch(u64 titleId);
        u64 getRunningApplicationTitleId(u64 process_id);
        std::string getApplicationName(u64 title_id);
        u16 getUserUsageTimeForToday(const AccountUid& uid);

        std::string today();
        u16 getCurrentTimeInMinutesSinceMidnight();
        std::string formatTimeInMinutes(u16 minutesSinceMidnight);
        s64 getSteadyClockSeconds();
        u16 getAdjustedTime(u16 currTime, u16& lastTime, s64& lastSteadySeconds, s32& offset);
        void resetAdjustedTimeState(u16& lastTime, s64& lastSteadySeconds, s32& offset);

        //bool shutdown();
        bool rebootToPayload();

        bool terminateCurrentApplication();

        // Blacklist management
        bool isCurrentTitleBlacklisted();
        bool isTitleBlacklistedForUser(const std::string& userId, u64 titleId);
        std::vector<u64> getBlacklistedTitlesForUser(const std::string& userId);
        void addToBlacklist(const std::string& userId, u64 titleId);
        void removeFromBlacklist(const std::string& userId, u64 titleId);

        // Limits management
        u16 getDailyLimitForUser(const std::string& userId);
        void setDailyLimitForUser(const std::string& userId, u16 limit_in_minutes);

        // Users management
        std::vector<structs::UserData> getUsersList();

        // Enabled state management
        bool isEnabled();
        void setEnabled(bool enabled);

        // Bonus time management (extra minutes granted for the current day)
        u16 getBonusTimeForUser(const std::string& userId);
        void addBonusTimeForUser(const std::string& userId, u16 minutes);
        u16 getEffectiveDailyLimit(const std::string& userId);

        // Bed time management
        u16 getBedtime(const std::string& userId);
        void setBedtime(const std::string& userId, u16 bedtime_in_minutes);

        // Game start time management
        u16 getGameStartTime(const std::string& userId);
        void setGameStartTime(const std::string& userId, u16 game_start_in_minutes);

        // Authentication management
        std::string encodePassword(const std::vector<u64>&);
        std::vector<u64> decodePassword(const std::string&);
    }
}   
