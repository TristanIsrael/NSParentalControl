#pragma once

#include <cstdint>
#include <string>

namespace Ipc {
    enum class Command {
        Version,                    /*! Queries the server version. Result: the version as a string. */
        Test,                       /*! Triggers a test of the service. Result: none. */
        Initialize,                 /*! Triggers the initialization of the system. */
        GetUserUsageTime,           /*! Queries a user's usage data. Returns a data structure with the information of the user. */
        GetUserRemainingTime,       /*! Queries a user's remaining time. Returns the remaining time in minutes as an integer. */
        GetCurrentUserUid,          /*! Returns the current profile Uid as a string. */
        GetCurrentUserNickname,     /*! Returns the current profile label as a string. */
        GetRunningApplication,      /*! Returns the currently running application title as an integer. */
        SetUserDailyLimit,          /*! Sets a users limits. */
        SetAdminPin,                /*! Sets the administrator PIN. */
        VerifyAdminPin,             /*! Verifies the PIN entered by the admin. */  
        SetWorkingMode,             /*! Sets the working mode (information, blocking) */   
        GetWorkingMode,             /*! Returns the current working mode as an integer. */
        SetShowRemainingTime,       /*! Activate the remaining time panel in the upper right corner */
        GetShowRemainingTime,       /*! Returns the current state of the remaining time panel setting. Returns 1 if the panel is set to be visible. */
        IsEnabled,                  /*! Returns the current state of the parental control service. Returns 1 if the service is enabled. */
        SetEnabled,                 /*! Sets the state of the parental control service. 1 to enable the service. 0 to disable. */
        SetLogLevel,                /*! Sets the log level */
        GetLogLevel,                /*! Returns the current log level */
        IsTampered,                 /*! Returns true if the database or the settings have been modified externally */
        MustUpgradeDatabase,        /*! Returns true if the database must be upgraded */
        GetBlacklistedTitlesCount,  /*! Returns the number of blacklisted titles for a user */
        GetBlacklistedTitle,        /*! Returns the blacklisted title ID at index (starting at 0) for a user */
        AddTitleToBlacklist,        /*! Adds a title to a users's blacklist */
        RemoveTitleFromBlacklist,   /*! Removes a title from a users's blacklist */
        GetUserDailyLimit,          /*! Gets a users limits. */
        SetAuthenticationActive,    /*! Sets the authentication active or not */
        IsAuthenticationActive,     /*! Returns true if authentication is enabled */
        CancelScreenTimeout,        /*! Cancels the active screen timeout countdown */
        SetBedtime,                 /*! Sets the bed time for a user */
        GetBedtime,                 /*! Gets the bed time for a user */
        SetGameStartTime,           /*! Sets the earliest allowed play time for a user */
        GetGameStartTime,           /*! Gets the earliest allowed play time for a user */
        GetAdjustedCurrentTime,     /*! Gets the current time adjusted for time jumps */
        GetBridgeStatus,            /*! Returns the Home Assistant bridge state: bit 0 enabled, bit 1 remote management allowed, bit 2 connected. */
        SetRemoteManagement,        /*! Enables or disables the remote settings (Home Assistant). Argument: u8 (0 or 1). */
        RequestExtraTime,           /*! Requests more play time for the current user. Reply: ExtraTimeRequestStatus. */
        GetExtraTimeRequestStatus   /*! Returns the pending extra time request. Reply: ExtraTimeRequestStatus. */
    };


    /*! @brief Reply of the extra time request commands (RequestExtraTime, GetExtraTimeRequestStatus).
     *
     * Both Command.hpp files must keep this structure identical: it is copied
     * as-is into the IPC reply buffer.
     */
    struct ExtraTimeRequestStatus {
        std::uint8_t result;          ///< 0 Ok, 1 already pending, 2 no user/game, 3 bridge unavailable,
                                      ///< 4 remote settings blocked, 5 parental control disabled, 6 internal error/clock.
        std::uint8_t pending;         ///< 1 when a request is pending.
        std::uint16_t pendingMinutes; ///< Minutes since the request (0 when none).
    } __attribute__((packed));

};
