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

#include "helpers.h"
#include <charconv>
#include <sstream>
#include <iomanip>
#include <cinttypes>
#include <iostream>
#include <vector>
#include <list>
#include <string_view>
#include <ranges>
#include <codecvt>
#include <switch.h>
#include <algorithm>
#include <memory>
#include <mutex>
#include <new>
#include "logger.h"
#include "database/history_db.h"
#include "database/settings_db.h"
#include "ams_bpc.h"

using namespace alefbet::pctrl::logger;
using namespace alefbet::pctrl::structs;
using namespace alefbet::pctrl::database::history;
using namespace alefbet::pctrl::database::settings;
using std::operator""sv;

namespace alefbet::pctrl::helpers {
    static FsFileSystem sdmc;

    namespace {
        /*! @brief Serialises the application control data buffer.
         *
         * The NACP and its icon are ~145 KB. They are read from the heap (the
         * bridge thread stack is small), and only one buffer is kept alive at a
         * time so that concurrent calls from the monitor, the IPC service and
         * the bridge cannot exhaust the 512 KB heap.
         */
        std::mutex g_applicationControlMutex;
    }

    /*! @brief Converts a title ID to a hexadecimal string representation.
     *
     * @param titleId The title ID to convert.
     * @return Hexadecimal string (16 chars uppercase), or "None" if titleId is 0.
     */
    std::string titleIdToString(u64 titleId) {
        if(titleId == 0) {
            return std::string("None");        
        }
        
        std::stringstream ss;
        ss << std::uppercase << std::setfill('0') << std::setw(16) << std::hex << titleId;
        return ss.str();
    }

    /*! @brief Converts an AccountUid struct to a colon-separated string.
     *
     * @param uid The AccountUid to convert.
     * @return String in format "uid[0]:uid[1]".
     */
    UserUid accountUidToString(AccountUid uid) {
        return std::to_string(uid.uid[0]) + ":" + std::to_string(uid.uid[1]);
    }

    /*! @brief Parses a colon-separated string into an AccountUid struct.
     *
     * @param uid_str String in format "uid[0]:uid[1]".
     * @return Parsed AccountUid, or zeros on failure.
     */
    /*! @brief Parses an unsigned decimal integer without throwing.
     *
     * @param text The text to parse.
     * @param value Receives the value.
     * @return true when the whole text is a valid unsigned integer.
     */
    bool parseUnsigned(const std::string& text, u64& value) {
        if(text.empty()) {
            return false;
        }

        value = 0;
        const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        return result.ec == std::errc() && result.ptr == text.data() + text.size();
    }

    AccountUid accountUidFromString(const UserUid& uid_str) {
        AccountUid uid = {0};

        std::vector<std::string> parts;
        for (const auto part : std::views::split(uid_str, ":"sv)) {
            parts.push_back(std::string(part.begin(), part.end()));
        }
        
        if(parts.size() != 2) {
            logError("[Helpers] Incorrect split of AccountUid %s.\n", uid_str.c_str());
            return uid;
        }

        // from_chars instead of stoull: the UID may come from the network (Home
        // Assistant) and exceptions are disabled in the sysmodule
        if(!parseUnsigned(parts[0], uid.uid[0]) || !parseUnsigned(parts[1], uid.uid[1])) {
            logError("[Helpers] Invalid AccountUid %s.\n", uid_str.c_str());
            uid.uid[0] = 0;
            uid.uid[1] = 0;
            return uid;
        }

        return uid;
    }

    /*! @brief Retrieves full user data (UID and nickname) from an AccountUid.
     *
     * Initializes the account service, fetches the profile, and returns
     * a UserData struct with the retrieved information.
     *
     * @param uid The AccountUid to query.
     * @return UserData struct with uid and nickname, or error nickname on failure.
     */
    UserData getUserFromAccountUid(AccountUid uid) {
        UserData user;

        ::Result rc = accountInitialize(AccountServiceType_Administrator);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not initialize account service: %i:%i\n", R_MODULE(rc), R_DESCRIPTION(rc));
            user.nickname = UserNickname("ERR#003");
            return user;
        }

        AccountProfile profile;
        AccountUserData user_data;
        AccountProfileBase base;
        rc = accountGetProfile(&profile, uid); 
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not get account profile: %i\n", rc);
            accountExit();
            user.nickname = UserNickname("ERR#005");
            return user;
        } else {
            logDebug("[Helpers] accountGetProfile() ok\n");
        }

        rc = accountProfileGet(&profile, &user_data, &base);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not get user data: %i\n", rc);
            accountProfileClose(&profile);
            accountExit();
            user.nickname = UserNickname("ERR#006");
            return user;
        } else {
            logDebug("[Helpers] accountProfileGet() ok\n");
        }
        
        user.uid = uid;
        user.nickname = UserNickname(base.nickname);
        UserUid uidstr = accountUidToString(uid);
        logDebug("[Helpers] uid=%s, Nickname=%s\n", uidstr.c_str(), user.nickname.c_str());

        accountProfileClose(&profile);
        accountExit();

        return user;
    }

    /*! @brief Retrieves the currently active user's data.
     *
     * Queries the last opened user account and returns their UID and nickname.
     *
     * @return UserData struct, or error nickname on failure.
     */
    UserData getCurrentUser() {
        UserData user;

        ::Result rc = accountInitialize(AccountServiceType_Administrator);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not initialize account service: %i:%i\n", R_MODULE(rc), R_DESCRIPTION(rc));
            user.nickname = UserNickname("ERR#003");
            return user;
        }

        AccountUid uid;
        rc = accountGetPreselectedUser(&uid);
        //logToFile("rc=%i, Uid=%i.%i\n", rc, uid.uid[0], uid.uid[1]);
        rc = accountGetLastOpenedUser(&uid);            
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not get preselected user: %i:%i\n", R_MODULE(rc), R_DESCRIPTION(rc));
            accountExit();
            user.nickname = UserNickname("ERR#004");
            return user;
        }

        logDebug("[Helpers] user uid: %i.%i\n", uid.uid[0], uid.uid[1]);
        user.uid = uid;

        AccountProfile profile;
        AccountUserData user_data;
        AccountProfileBase base;
        rc = accountGetProfile(&profile, uid); 
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not get account profile: %i\n", rc);
            accountExit();
            user.nickname = UserNickname("ERR#005");
            return user;
        } else {
            logDebug("[Helpers] accountGetProfile() ok\n");
        }

        rc = accountProfileGet(&profile, &user_data, &base);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not get user data: %i\n", rc);
            accountProfileClose(&profile);
            accountExit();
            user.nickname = UserNickname("ERR#006");
            return user;
        } else {
            logDebug("[Helpers] accountProfileGet() ok\n");
        }
        
        user.nickname = UserNickname(base.nickname);
        logDebug("[Helpers] uid=%i:%i, Nickname=%s\n", user.uid.uid[0], user.uid.uid[1], user.nickname.c_str());

        accountProfileClose(&profile);
        accountExit();

        return user;
    }

    /*! @brief Retrieves the process ID of the currently running application.
     *
     * @return The application process ID, or 0 on failure.
     */
    u64 getRunningApplicationPid() {
        u64 process_id = 0;                        

        ::Result rc = pmdmntGetApplicationProcessId(&process_id);
        if(R_FAILED(rc)) {
            //logToFile("[Helpers] Could not get application process ID: %i:%i\n", R_MODULE(rc), R_DESCRIPTION(rc));
            return 0;
        }

        //logToFile("[Helpers] process ID=%i\n", process_id);

        return process_id;
    }

    /*! @brief Checks whether the user selection ("Who is playing?") is displayed.
     *
     * Many games ask for the user after their launch, with the player select
     * library applet. While it is displayed, the current user returned by the
     * account service is still the previous one: no decision can be taken on it.
     *
     * @return true if the player select applet is running, false otherwise.
     */
    bool isUserSelectionInProgress() {
        constexpr u64 PlayerSelectAppletProgramId = 0x0100000000001007; // psel

        u64 process_id = 0;
        return R_SUCCEEDED(pmdmntGetProcessId(&process_id, PlayerSelectAppletProgramId)) && process_id != 0;
    }

    /*! @brief Checks whether the user of a title is selected before its launch.
     *
     * Reads the StartupUserAccount field of the title control data (NACP): when
     * it is set, the HOME menu asks for the user before launching the game, so
     * the current user is known as soon as the game runs. Otherwise the game
     * may ask for the user itself after its launch, or never.
     *
     * @param titleId The title ID.
     * @return true if the user is selected before the launch, false if not or unknown.
     */
    bool isUserSelectedBeforeLaunch(u64 titleId) {
        // The control data includes the icon (~145 KB): allocate it on the heap,
        // not on the thread stack, and serialise the allocation so that only one
        // such buffer exists at a time.
        std::lock_guard<std::mutex> lock(g_applicationControlMutex);
        auto control = std::unique_ptr<NsApplicationControlData>(new (std::nothrow) NsApplicationControlData());
        if(!control) {
            logError("[Helpers] Not enough memory for the application control data\n");
            return false;
        }
        u64 actual_size = 0;

        ::Result rc = nsGetApplicationControlData(NsApplicationControlSource_Storage, titleId, control.get(), sizeof(NsApplicationControlData), &actual_size);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not get application control data for title %s\n", titleIdToString(titleId).c_str());
            return false;
        }

        return control->nacp.startup_user_account != 0;
    }

    /*! @brief Retrieves the title ID for a given process ID.
     *
     * @param process_id The process ID to query.
     * @return The title ID, or 0 on failure.
     */
    u64 getRunningApplicationTitleId(u64 process_id) {
        u64 title_id = 0;

        ::Result rc = pmdmntGetProgramId(&title_id, process_id);
        if(R_FAILED(rc)) {
            //logToFile("[Helpers] Could not get the title ID for the process %i:%i\n", R_MODULE(rc), R_DESCRIPTION(rc));
            return 0;
        }
        
        auto formatted_title_id = titleIdToString(title_id);
        //logToFile("[Helpers] title formatted ID=%s, ID=%i, pid=%i\n", formatted_title_id.c_str(), title_id, process_id);

        return title_id;
    }

    /*! @brief Retrieves the application name for a given title ID.
     *
     * @param title_id The title ID to query.
     * @return The application name, or "Unknown" on failure.
     */
    std::string getApplicationName(u64 title_id) {
        // Same ~145 KB buffer as isUserSelectedBeforeLaunch: keep it on the heap
        // so the bridge thread does not need a 384 KB stack.
        std::lock_guard<std::mutex> lock(g_applicationControlMutex);
        auto control = std::unique_ptr<NsApplicationControlData>(new (std::nothrow) NsApplicationControlData());
        if(!control) {
            logError("[Helpers] Not enough memory for the application control data\n");
            return "Unknown";
        }
        u64 actual_size = 0;

        ::Result rc = nsGetApplicationControlData(NsApplicationControlSource_Storage, title_id, control.get(), sizeof(NsApplicationControlData), &actual_size);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not get application control data for title %s\n", titleIdToString(title_id).c_str());
            return "Unknown";
        }

        NacpLanguageEntry* langEntry = nullptr;
        rc = nacpGetLanguageEntry(&control->nacp, &langEntry);
        if(R_FAILED(rc) || langEntry == nullptr) {
            return "Unknown";
        }

        return std::string(langEntry->name);
    }

    /*! @brief Retrieves today's date as a string in YYYYMMDD format.
     *
     * @return Date string, or empty string on failure.
     */
    std::string today() {        
        ::Result rc = timeInitialize();
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not connect to time service\n");
            return "";
        }

        u64 ts;
        TimeCalendarTime time;
        TimeCalendarAdditionalInfo info;
        rc = timeGetCurrentTime(TimeType_LocalSystemClock, &ts);        
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not get current time (err %i:%i)\n", R_MODULE(rc), R_DESCRIPTION(rc));
            return "";
        }

        rc = timeToCalendarTimeWithMyRule(ts, &time, &info);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not convert timestamp\n");
            return "";
        }
        
        char buffer[13] = {0};
        std::snprintf(buffer, sizeof(buffer), "%04d%02d%02d",
            time.year,
            time.month,
            time.day
        );

        return std::string(buffer);
    }

    /*! @brief Retrieves the current time in minutes since midnight.
     *
     * @return Current time in minutes since midnight (0-1439).
     */
    u16 getCurrentTimeInMinutesSinceMidnight() {
        ::Result rc = timeInitialize();
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not connect to time service\n");
            return 0;
        }

        u64 ts;
        TimeCalendarTime time;
        TimeCalendarAdditionalInfo info;
        rc = timeGetCurrentTime(TimeType_LocalSystemClock, &ts);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not get current time (err %i:%i)\n", R_MODULE(rc), R_DESCRIPTION(rc));
            return 0;
        }

        rc = timeToCalendarTimeWithMyRule(ts, &time, &info);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not convert timestamp\n");
            return 0;
        }

        return static_cast<u16>(time.hour * 60 + time.minute);
    }

    /*! @brief Formats minutes since midnight as HH:mm string.
     *
     * @param minutesSinceMidnight Minutes since midnight (0-1439).
     * @return Formatted time string (e.g. "21:30").
     */
         std::string formatTimeInMinutes(u16 minutesSinceMidnight) {
             return core::formatTimeInMinutes(minutesSinceMidnight);
         }

    /*! @brief Reads the standard steady clock.
     *
     * The steady clock keeps running while the console sleeps and cannot be
     * changed by the user, unlike the system clock.
     *
     * @return The steady clock time point in seconds, or -1 on failure.
     */
    s64 getSteadyClockSeconds() {
        if(R_FAILED(timeInitialize())) {
            logError("[Helpers] Could not connect to time service\n");
            return -1;
        }

        TimeSteadyClockTimePoint timePoint;
        if(R_FAILED(timeGetStandardSteadyClockTimePoint(&timePoint))) {
            logError("[Helpers] Could not read the steady clock\n");
            return -1;
        }

        return timePoint.time_point;
    }

    /*! @brief Computes the tamper-protected time and updates the observation state.
     *
     * The real time elapsed since the previous observation is measured with the
     * steady clock, so that a console sleep or the change of day at midnight is
     * not mistaken for a system clock change (see core::computeAdjustedTime).
     *
     * @param currTime The current system time in minutes since midnight.
     * @param lastTime The previous observed time, updated in place.
     * @param lastSteadySeconds The steady clock at the previous observation (-1 if none), updated in place.
     * @param offset Cumulative compensation offset, updated in place.
     * @return The adjusted time in minutes since midnight.
     */
         u16 getAdjustedTime(u16 currTime, u16& lastTime, s64& lastSteadySeconds, s32& offset) {
             const s64 steadySeconds = getSteadyClockSeconds();

             s64 elapsedMinutes = core::kElapsedUnknown;
             if(lastSteadySeconds >= 0 && steadySeconds >= lastSteadySeconds) {
                 elapsedMinutes = (steadySeconds - lastSteadySeconds) / 60;
             }

             const auto result = core::computeAdjustedTime(currTime, lastTime, elapsedMinutes, offset);

             if(result.jump != 0) {
                 logInfo("[Helpers] System time jump detected: %+d minutes, adjusting offset to %d\n", result.jump, offset);
             }

             lastTime = currTime;
             lastSteadySeconds = steadySeconds;

             return result.time;
         }

         void resetAdjustedTimeState(u16& lastTime, s64& lastSteadySeconds, s32& offset) {
             core::resetAdjustedTimeState(lastTime, offset);
             lastSteadySeconds = -1;
         }

    /*! @brief Reads the reboot payload file from the SD card.
     *
     * @param buffer Output buffer to receive the payload data.
     * @param buffer_size Size of the output buffer.
     * @return true on success, false on failure.
     */
    bool readPayloadFile(u8* buffer, u64 buffer_size) {
        FsFile handle;
        
        ::Result res = fsOpenSdCardFileSystem(&sdmc);
        if(R_FAILED(res)) {
            logError("[Helpers] Could not open SDMC\n");
            return false;
        }

        res = fsFsOpenFile(&sdmc, "/atmosphere/reboot_payload.bin", FsOpenMode_Read, &handle);
        if(R_FAILED(res)) {
            logError("[Helpers] Could not open payload file\n");
            return false;
        }

        s64 fileSize = 0;
        res = fsFileGetSize(&handle, &fileSize);
        if(R_FAILED(res)) {
            logError("[Helpers] Could not get file size\n");
            fsFileClose(&handle);
            return false;
        }

        logDebug("[Helpers] Payload file size is %i bytes\n", fileSize);

        u64 dataRead = 0;
        res = fsFileRead(&handle, 0, buffer, buffer_size, FsReadOption_None, &dataRead);
        if(R_FAILED(res)) {
            logError("[Helpers] Could not read %i bytes from payload file\n", buffer_size);
            fsFileClose(&handle);
            return false;
        }

        fsFileClose(&handle);

        logDebug("[Helpers] Read %i bytes from payload file\n", dataRead);
        return true;
    }

    #define IRAM_PAYLOAD_MAX_SIZE 0x24000
    /*! @brief Configures and reboots the console to the recovery payload.
     *
     * Initializes SPSM and AMS:BPC services, loads the payload from SD card,
     * and triggers a reboot. Shuts down the system if payload is missing.
     *
     * @return true on success, false on failure.
     */
    bool rebootToPayload() {
        logInfo("[Helpers] Try to reboot to payload\n");
      
        u8 *g_reboot_payload = new u8[IRAM_PAYLOAD_MAX_SIZE];
        smInitialize();
        if(!readPayloadFile(g_reboot_payload, IRAM_PAYLOAD_MAX_SIZE)) {
            logError("[Helpers] No payload, shutting down.");
            bpcShutdownSystem();
            return false;
        }

        ::Result rc = spsmInitialize();        
        if(R_FAILED(rc)) {
            logError("[Helpers] Failed to initialize SPSM\n");
            bpcShutdownSystem();
            return false;
        }
        
        smExit(); //Required to connect to ams:bpc       

        rc = amsBpcInitialize();
        if (R_FAILED(rc)) {
            logError("[Helpers] Failed to initialize ams:bpc: %i\n", rc);
            logError("[Helpers] Shutting down.\n");
            bpcShutdownSystem();
            return false;
        }    

        logDebug("[Helpers] Calling amsBpcSetRebootPayload\n");        
        if (R_FAILED(amsBpcSetRebootPayload(g_reboot_payload, IRAM_PAYLOAD_MAX_SIZE))) {
            logError("[Helpers] Failed to set reboot to payload: %i\n", rc);
            logError("[Helpers] Shutting down.\n");

            bpcShutdownSystem();
        } else {
            logInfo("[Helpers] Rebooting to payload\n");

            spsmShutdown(true);
        }

        return true;
    }

    namespace {
        constexpr size_t HdlsWorkBufferSize = 0x1000;

        /*! @brief Waits until the application process exits.
         *
         * @param pid Process ID of the application.
         * @param timeoutInMillis Maximum waiting time in milliseconds.
         * @return true if the application is no longer running, false otherwise.
         */
        bool waitForApplicationExit(u64 pid, u64 timeoutInMillis) {
            for(u64 elapsed = 0 ; elapsed < timeoutInMillis ; elapsed += 100) {
                if(getRunningApplicationPid() != pid) return true;
                svcSleepThread(100'000'000); // 100 ms
            }

            return getRunningApplicationPid() != pid;
        }

        /*! @brief Presses then releases a button of a virtual controller.
         *
         * @param handle Handle of the virtual controller.
         * @param state State of the virtual controller, updated in place.
         * @param button Button to press (HidNpadButton or HiddbgNpadButton).
         */
        void pressButton(HiddbgHdlsHandle handle, HiddbgHdlsState& state, u64 button) {
            state.buttons = button;
            hiddbgSetHdlsState(handle, &state);
            svcSleepThread(100'000'000); // 100 ms
            state.buttons = 0;
            hiddbgSetHdlsState(handle, &state);
        }

        /*! @brief Closes the running application as a user would do it in the HOME menu.
         *
         * A virtual Pro Controller presses HOME, then X (close software) and A
         * (confirm). As the HOME menu closes the application itself, it does not
         * report that the application exited with an error, unlike a termination
         * through ns or pm.
         *
         * @param pid Process ID of the application.
         * @return true if the application has been closed, false otherwise.
         */
        bool closeApplicationFromHomeMenu(u64 pid) {
            if(R_FAILED(hiddbgInitialize())) {
                logError("[Helpers] Could not initialize hiddbg\n");
                return false;
            }

            void* workBuffer = aligned_alloc(0x1000, HdlsWorkBufferSize);
            if(workBuffer == nullptr) {
                logError("[Helpers] Could not allocate the HDLS work buffer\n");
                hiddbgExit();
                return false;
            }

            bool closed = false;
            HiddbgHdlsSessionId sessionId = {0};
            HiddbgHdlsHandle handle = {0};

            if(R_SUCCEEDED(hiddbgAttachHdlsWorkBuffer(&sessionId, workBuffer, HdlsWorkBufferSize))) {
                HiddbgHdlsDeviceInfo device = {0};
                device.deviceType = HidDeviceType_FullKey3; // Pro Controller
                device.npadInterfaceType = HidNpadInterfaceType_Bluetooth;
                device.singleColorBody = RGBA8_MAXALPHA(255, 255, 255);
                device.singleColorButtons = RGBA8_MAXALPHA(0, 0, 0);
                device.colorLeftGrip = RGBA8_MAXALPHA(255, 255, 255);
                device.colorRightGrip = RGBA8_MAXALPHA(255, 255, 255);

                if(R_SUCCEEDED(hiddbgAttachHdlsVirtualDevice(&handle, &device))) {
                    HiddbgHdlsState state = {0};
                    state.battery_level = 4;
                    hiddbgSetHdlsState(handle, &state);
                    svcSleepThread(500'000'000); // Let the system register the controller

                    pressButton(handle, state, HiddbgNpadButton_Home);
                    svcSleepThread(2'000'000'000); // HOME menu animation
                    pressButton(handle, state, HidNpadButton_X);
                    svcSleepThread(3'000'000'000); // Let the user see the confirmation dialog
                    pressButton(handle, state, HidNpadButton_A);

                    closed = waitForApplicationExit(pid, 5000);

                    hiddbgDetachHdlsVirtualDevice(handle);
                } else {
                    logError("[Helpers] Could not attach the virtual controller\n");
                }

                hiddbgReleaseHdlsWorkBuffer(sessionId);
            } else {
                logError("[Helpers] Could not attach the HDLS work buffer\n");
            }

            hiddbgExit();
            free(workBuffer);

            return closed;
        }
    }

    /*! @brief Terminates the currently running application title.
     *
     * The application is closed from the HOME menu first (no error reported by
     * the system). If it is still running, it is terminated through ns:dev, then
     * through pm:shell.
     *
     * @return true on success, false on failure.
     */
    bool terminateCurrentApplication() {
        logInfo("[Helpers] Trying to terminate the current title\n");

        //Get the current title
        u64 pid = getRunningApplicationPid();
        if(pid == 0) {
            logDebug("[Helpers] No PID found (No running app?)\n");
            return false;
        }

        u64 titleId = getRunningApplicationTitleId(pid);
        if(titleId == 0) {
            logDebug("[Helpers] No title id found for PID %llu\n", pid);
            return false;
        }

        if(closeApplicationFromHomeMenu(pid)) {
            logInfo("[Helpers] Application closed from the HOME menu\n");
            return true;
        }

        logError("[Helpers] The application could not be closed from the HOME menu, terminating it\n");

        // The application may have exited meanwhile
        if(getRunningApplicationPid() != pid) {
            return true;
        }

        if(R_SUCCEEDED(nsdevInitialize())) {
            ::Result rc = nsdevTerminateApplication();
            nsdevExit();

            if(R_SUCCEEDED(rc)) {
                logInfo("[Helpers] Application terminated by ns:dev\n");
                return true;
            }

            logError("[Helpers] ns:dev could not terminate the application (err %i:%i)\n", R_MODULE(rc), R_DESCRIPTION(rc));
        }

        pmshellInitialize();
        ::Result rc = pmshellTerminateProgram(titleId);
        pmshellExit();

        if(R_FAILED(rc)) {
            logError("[Helpers] Could not terminate the title with titleId %s\n", titleIdToString(titleId).c_str());
            return false;
        }

        logInfo("[Helpers] Application terminated by pm:shell\n");
        return true;
    }

    /*! @brief Checks whether the currently running title is blacklisted for the current user.
     *
     * @return true if the title is blacklisted, false otherwise.
     */
    bool isCurrentTitleBlacklisted() {
        logDebug("[Helpers] Checking whether the current title is blacklisted\n");

        const auto& user = getCurrentUser();
        u64 pid = getRunningApplicationPid();

        if(pid > 0) {
            const auto& titleId = getRunningApplicationTitleId(pid);

            if(titleId > 0) {
                const auto& userId = accountUidToString(user.uid);
                const auto& blacklist = getBlacklistedTitlesForUser(userId);

                const auto& val = std::find_if(blacklist.begin(), blacklist.end(), [titleId](const u64& title) {
                    return titleId == title;
                });

                return val != blacklist.end();
            }
        }

        return false;
    }

    /*! @brief Checks whether a title is blocked for a user.
     *
     * @param userId The user ID string.
     * @param titleId The title ID to check.
     * @return true if the title is in the user's blacklist, false otherwise.
     */
    bool isTitleBlacklistedForUser(const std::string& userId, u64 titleId) {
        const auto& blacklist = getBlacklistedTitlesForUser(userId);
        return std::find(blacklist.begin(), blacklist.end(), titleId) != blacklist.end();
    }

    /*!
        \brief Returns the list of blacklisted titles for a user
    */
    std::vector<u64> getBlacklistedTitlesForUser(const std::string& userId) {
        auto settings = loadSettings();
        if(!settings.contains(SETTING_BLACKLIST)) {
            return {};
        }

        const auto& blacklist = core::deserializeUserTitles(settings[SETTING_BLACKLIST].string_value);
        const auto& userTitles = blacklist.find(userId);
        if(userTitles == blacklist.end()) {
            return {};
        }

        return userTitles->second;
    }

    /*! @brief Adds a title to the blacklist for a specific user.
     *
     * @param userId The user ID string.
     * @param titleId The title ID to black list.
     */
    void addToBlacklist(const std::string& userId, u64 titleId) {
        updateSettings([&userId, titleId](Settings& settings) {
            std::map<std::string, std::vector<u64>> blacklistMap;
            if(settings.contains(SETTING_BLACKLIST)) {
                blacklistMap = core::deserializeUserTitles(settings[SETTING_BLACKLIST].string_value);
            }

            auto& userTitles = blacklistMap[userId];
            const auto title = std::find_if(userTitles.begin(), userTitles.end(), [titleId](u64 title) {
                return title == titleId;
            });

            if(title == userTitles.end()) {
                logDebug("[Database] add title\n");
                userTitles.push_back(titleId);
            }

            settings[SETTING_BLACKLIST] = Setting {
                .key = SETTING_BLACKLIST,
                .type = STRING,
                .string_value = core::serializeUserTitles(blacklistMap)
            };
            return true;
        });
    }
        
    /*! @brief Removes a title from the blacklist for a specific user.
     *
     * @param userId The user ID string.
     * @param titleId The title ID to remove from the blacklist.
     */
    void removeFromBlacklist(const std::string& userId, u64 titleId) {
        updateSettings([&userId, titleId](Settings& settings) {
            if(!settings.contains(SETTING_BLACKLIST)) {
                logDebug("[Helpers] Title %llu not found in blacklist\n", titleId);
                return false;
            }

            std::map<std::string, std::vector<u64>> blacklistMap =
                core::deserializeUserTitles(settings[SETTING_BLACKLIST].string_value);

            auto userTitles = blacklistMap.find(userId);
            if(userTitles == blacklistMap.end()) {
                logDebug("[Helpers] Title %llu not found in blacklist\n", titleId);
                return false;
            }

            const auto& title = std::find_if(userTitles->second.begin(), userTitles->second.end(), [titleId](u64 title) {
                return title == titleId;
            });

            if(title == userTitles->second.end()) {
                logDebug("[Helpers] Title %llu not found in blacklist\n", titleId);
                return false;
            }

            logDebug("[Helpers]  Remove title\n");
            userTitles->second.erase(std::remove_if(userTitles->second.begin(), userTitles->second.end(), [titleId](u64 title) {
                return titleId == title;
            }), userTitles->second.end());

            settings[SETTING_BLACKLIST] = Setting {
                .key = SETTING_BLACKLIST,
                .type = STRING,
                .string_value = core::serializeUserTitles(blacklistMap)
            };
            return true;
        });
    }

    static std::string serializeDailyLimits(const std::map<std::string, u16>& limitsMap) {
        return core::serializeUserValues(limitsMap);
    }

    static std::map<std::string, u16> deserializeDailyLimits(const std::string& data) {
        return core::deserializeUserValues(data);
    }

    static std::string serializeBedtimes(const std::map<std::string, u16>& bedtimesMap) {
        return core::serializeUserValues(bedtimesMap);
    }

    static std::map<std::string, u16> deserializeBedtimes(const std::string& data) {
        return core::deserializeUserValues(data);
    }

    static std::string serializeGameStartTimes(const std::map<std::string, u16>& gameStartsMap) {
        return core::serializeUserValues(gameStartsMap);
    }

    static std::map<std::string, u16> deserializeGameStartTimes(const std::string& data) {
        return core::deserializeUserValues(data);
    }

    /*! @brief Retrieves the daily usage limit for a specific user.
     *
     * @param userId The user ID string.
     * @return The daily limit in minutes, or 0 if not set.
     */
    u16 getDailyLimitForUser(const std::string& userId) {
        auto settings = loadSettings();

        if(!settings.contains(SETTING_DAILY_LIMIT_USERS)) {
            return 0;
        }

        const auto& limitsStr = settings[SETTING_DAILY_LIMIT_USERS].string_value;
        if(limitsStr.empty()) {
            logDebug("[Helpers] No daily limit for user %s\n", userId.c_str());
            return 0;
        }

        auto limitsMap = deserializeDailyLimits(limitsStr);
        auto it = limitsMap.find(userId);
        if(it != limitsMap.end()) {
            return it->second;
        }

        logDebug("[Helpers] No daily limit for user %s\n", userId.c_str());
        return 0;
    }

    /*! @brief Sets the daily usage limit for a specific user.
     *
     * @param userId The user ID string.
     * @param limit_in_minutes The daily limit in minutes.
     */
    void setDailyLimitForUser(const std::string& userId, u16 limit_in_minutes) {
        updateSettings([&userId, limit_in_minutes](Settings& settings) {
            std::map<std::string, u16> limitsMap;
            if(settings.contains(SETTING_DAILY_LIMIT_USERS)) {
                limitsMap = deserializeDailyLimits(settings[SETTING_DAILY_LIMIT_USERS].string_value);
            }

            limitsMap[userId] = limit_in_minutes;

            settings[SETTING_DAILY_LIMIT_USERS] = Setting {
                .key = SETTING_DAILY_LIMIT_USERS,
                .type = STRING,
                .string_value = serializeDailyLimits(limitsMap)
            };
            return true;
        });
    }

    /*! @brief Gets the bed time for a user
     *
     * @param userId The user ID string.
     */
    u16 getBedtime(const std::string& userId) {
        auto settings = loadSettings();

        if(!settings.contains(SETTING_BEDTIME_USERS)) {
            return 0;
        }

        const auto& bedtimesStr = settings[SETTING_BEDTIME_USERS].string_value;
        if(bedtimesStr.empty()) {
            logDebug("[Helpers] No bedtime for user %s\n", userId.c_str());
            return 0;
        }

        auto limitsMap = deserializeBedtimes(bedtimesStr);
        auto it = limitsMap.find(userId);
        if(it != limitsMap.end()) {
            return it->second;
        }

        logDebug("[Helpers] No bedtime for user %s\n", userId.c_str());
        return 0;
    }
        
    /*! @brief Sets the bed time for a specific user.
     *
     * @param userId The user ID string.
     * @param bedtime_in_minutes The bed time in minutes from midnight.
     */
    void setBedtime(const std::string& userId, u16 bedtime_in_minutes) {
        updateSettings([&userId, bedtime_in_minutes](Settings& settings) {
            std::map<std::string, u16> bedtimesMap;
            if(settings.contains(SETTING_BEDTIME_USERS)) {
                bedtimesMap = deserializeBedtimes(settings[SETTING_BEDTIME_USERS].string_value);
            }

            bedtimesMap[userId] = bedtime_in_minutes;

            settings[SETTING_BEDTIME_USERS] = Setting {
                .key = SETTING_BEDTIME_USERS,
                .type = STRING,
                .string_value = serializeBedtimes(bedtimesMap)
            };
            return true;
        });
    }

    /*! @brief Gets the earliest allowed play time for a user
      *
      * @param userId The user ID string.
      */
    u16 getGameStartTime(const std::string& userId) {
        auto settings = loadSettings();

        if(!settings.contains(SETTING_GAME_START_USERS)) {
            return 0;
        }

        const auto& gameStartsStr = settings[SETTING_GAME_START_USERS].string_value;
        if(gameStartsStr.empty()) {
            logDebug("[Helpers] No game start time for user %s\n", userId.c_str());
            return 0;
        }

        auto gameStartsMap = deserializeGameStartTimes(gameStartsStr);
        auto it = gameStartsMap.find(userId);
        if(it != gameStartsMap.end()) {
            return it->second;
        }

        logDebug("[Helpers] No game start time for user %s\n", userId.c_str());
        return 0;
    }
        
    /*! @brief Sets the earliest allowed play time for a specific user.
      *
      * @param userId The user ID string.
      * @param game_start_in_minutes The earliest allowed play time in minutes from midnight.
      */
    void setGameStartTime(const std::string& userId, u16 game_start_in_minutes) {
        updateSettings([&userId, game_start_in_minutes](Settings& settings) {
            std::map<std::string, u16> gameStartsMap;
            if(settings.contains(SETTING_GAME_START_USERS)) {
                gameStartsMap = deserializeGameStartTimes(settings[SETTING_GAME_START_USERS].string_value);
            }

            gameStartsMap[userId] = game_start_in_minutes;

            settings[SETTING_GAME_START_USERS] = Setting {
                .key = SETTING_GAME_START_USERS,
                .type = STRING,
                .string_value = serializeGameStartTimes(gameStartsMap)
            };
            return true;
        });
    }

    /*! @brief Encodes a 4-digit PIN vector into a comma-separated string.
     *
     * @param password Vector of 4 u64 values representing the PIN digits.
     * @return Comma-separated string (e.g., "1234,5678,9012,3456"), or empty on failure.
     */
    std::string encodePassword(const std::vector<u64>& password) {
        std::string pin;

        if(password.size() != 4) {
            logError("[Helpers] The PIN size is wrong.");
            return pin;
        }

        pin = std::to_string(password[0]) +"," +std::to_string(password[1]) +"," +std::to_string(password[2]) +"," +std::to_string(password[3]);        

        return pin;    
    }

    /*! @brief Decodes a comma-separated PIN string into a vector of 4 u64 values.
     *
     * @param str Comma-separated PIN string (e.g., "1234,5678,9012,3456").
     * @return Vector of 4 u64 values, or empty vector on failure.
     */
    std::vector<u64> decodePassword(const std::string& str) {
        std::vector<u64> password;
        password.reserve(4);

        std::stringstream ss(str);
        std::string part;

        while (std::getline(ss, part, ',')) {
            password.push_back(static_cast<u64>(std::stoull(part)));
        }

        if (password.size() != 4) {
            // Incorrect format
            logError("[Helpers] The PIN size is wrong.");
            return {};
        }

        return password;
    }
    
    /*! @brief Retrieves the total usage time in minutes for a user today.
     *
     * @param uid The AccountUid of the user.
     * @return Total usage time in minutes for today.
     */
    u16 getUserUsageTimeForToday(const AccountUid& uid) {
        const auto history = getHistory(uid, today());
        auto usage_time_in_minutes = (u16)0;        

        // Compute the total usage for today 
        for(const auto& entry: history) {
            usage_time_in_minutes += entry.durationInMinutes();
        }

        return usage_time_in_minutes;
    }

    /*! @brief Retrieves the list of the console users with their nickname.
     *
     * The overlay has its own implementation (it is a separate component); the
     * sysmodule needs it to publish one entity set per user to Home Assistant.
     *
     * @return The list of valid users, empty on error.
     */
    std::vector<structs::UserData> getUsersList() {
        std::vector<structs::UserData> users;

        ::Result rc = accountInitialize(AccountServiceType_Administrator);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not connect to the account service (%i:%i)\n", R_MODULE(rc), R_DESCRIPTION(rc));
            return users;
        }

        AccountUid uids[ACC_USER_LIST_SIZE] = {0};
        s32 count = 0;
        rc = accountListAllUsers(uids, ACC_USER_LIST_SIZE, &count);
        if(R_FAILED(rc)) {
            logError("[Helpers] Could not enumerate the users (%i:%i)\n", R_MODULE(rc), R_DESCRIPTION(rc));
            accountExit();
            return users;
        }

        for(s32 i = 0 ; i < count ; i++) {
            structs::UserData user = getUserFromAccountUid(uids[i]);
            if(user.isValid()) {
                users.push_back(user);
            }
        }

        accountExit();
        logDebug("[Helpers] %i user(s) found\n", static_cast<int>(users.size()));

        return users;
    }

    /*! @brief Tells whether the parental control service is enabled.
     *
     * @return true when the service is enabled (the default when the setting is absent).
     */
    bool isEnabled() {
        auto settings = loadSettings();
        return !settings.contains(SETTING_ENABLED) || settings[SETTING_ENABLED].int_value != 0;
    }

    /*! @brief Enables or disables the parental control service.
     *
     * @param enabled The new state.
     */
    void setEnabled(bool enabled) {
        saveSetting(Setting {
            .key = SETTING_ENABLED,
            .type = INTEGER,
            .int_value = static_cast<u64>(enabled ? 1 : 0)
        });
        logInfo("[Helpers] Parental control %s\n", enabled ? "enabled" : "disabled");
    }

    /*! @brief Retrieves the extra minutes granted to a user for the current day.
     *
     * The bonus is stored with the date it was granted on: it is ignored when
     * the date changes, so it does not carry over to the next day.
     *
     * @param userId The user ID string.
     * @return The bonus in minutes (0 if none or if it was granted another day).
     */
    u16 getBonusTimeForUser(const std::string& userId) {
        auto settings = loadSettings();

        if(!settings.contains(SETTING_BONUS_TIME_DATE) || !settings.contains(SETTING_BONUS_TIME_USERS)) {
            return 0;
        }

        if(settings[SETTING_BONUS_TIME_DATE].string_value != today()) {
            return 0;
        }

        const auto values = core::deserializeUserValues(settings[SETTING_BONUS_TIME_USERS].string_value);
        const auto it = values.find(userId);
        return it == values.end() ? 0 : it->second;
    }

    /*! @brief Grants extra minutes to a user for the current day.
     *
     * @param userId The user ID string.
     * @param minutes The number of minutes to add.
     */
    void addBonusTimeForUser(const std::string& userId, u16 minutes) {
        // A bonus is only valid for the day it was granted on
        const auto currentDate = today();
        u16 totalAfter = 0;

        updateSettings([&userId, minutes, &currentDate, &totalAfter](Settings& settings) {
            std::map<std::string, u16> values;
            if(settings.contains(SETTING_BONUS_TIME_USERS)) {
                values = core::deserializeUserValues(settings[SETTING_BONUS_TIME_USERS].string_value);
            }

            const bool sameDay = settings.contains(SETTING_BONUS_TIME_DATE) &&
                                 settings[SETTING_BONUS_TIME_DATE].string_value == currentDate;
            if(!sameDay) {
                values.clear();
            }

            const u32 total = static_cast<u32>(values[userId]) + static_cast<u32>(minutes);
            values[userId] = static_cast<u16>(std::min<u32>(total, 1440));
            totalAfter = values[userId];

            settings[SETTING_BONUS_TIME_DATE] = Setting {
                .key = SETTING_BONUS_TIME_DATE,
                .type = STRING,
                .string_value = currentDate
            };
            settings[SETTING_BONUS_TIME_USERS] = Setting {
                .key = SETTING_BONUS_TIME_USERS,
                .type = STRING,
                .string_value = core::serializeUserValues(values)
            };
            return true;
        });

        logInfo("[Helpers] %u bonus minute(s) granted to %s (total %u)\n", minutes, userId.c_str(), totalAfter);
    }

    /*! @brief Retrieves the daily limit including the bonus granted for today.
     *
     * @param userId The user ID string.
     * @return The effective daily limit in minutes.
     */
    u16 getEffectiveDailyLimit(const std::string& userId) {
        const u32 limit = static_cast<u32>(getDailyLimitForUser(userId)) +
                          static_cast<u32>(getBonusTimeForUser(userId));
        return static_cast<u16>(std::min<u32>(limit, 1440));
    }
}