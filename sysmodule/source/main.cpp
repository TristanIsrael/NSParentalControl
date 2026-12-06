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

#include <switch.h>
#include <switch/runtime/devices/fs_dev.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <chrono>
#include "logger.h"
#include "database/settings_db.h"
#include "utils.h"
#include "ipc/Server.hpp"
#include "service.h"
#include "monitor.h"
#include "i18n/i18n.h"
#include "bridge/bridge.h"

using namespace alefbet::pctrl::logger;
using namespace alefbet::pctrl::database::settings;
using namespace alefbet::pctrl::i18n;

#ifdef __cplusplus
extern "C" {
#endif

    constexpr size_t TotalHeapSize = ams::util::AlignUp(512_KB, ams::os::MemoryHeapUnitSize);

    constexpr size_t ThreadServiceStackRequiredSizeBytes = ams::util::AlignUp(256_KB, 128);
    constexpr size_t ThreadServiceStackRequiredSizeAligned = ams::util::AlignUp(ThreadServiceStackRequiredSizeBytes, ams::os::MemoryPageSize);

    constexpr size_t ThreadMonitorStackRequiredSizeBytes = ams::util::AlignUp(128_KB, 128);
    constexpr size_t ThreadMonitorStackRequiredSizeAligned = ams::util::AlignUp(ThreadMonitorStackRequiredSizeBytes, ams::os::MemoryPageSize);
    
    // The Home Assistant bridge only keeps small buffers on its stack: the
    // bridge configuration file (8 KB), the MQTT receive buffer (2 KB) and the
    // JSON parser. The application control data (~145 KB, NACP + icon) used for
    // the running game name is allocated on the heap by helpers, so 64 KB is
    // enough (previously 384 KB were reserved in BSS).
    constexpr size_t ThreadBridgeStackRequiredSizeBytes = ams::util::AlignUp(64_KB, 128);
    constexpr size_t ThreadBridgeStackRequiredSizeAligned = ams::util::AlignUp(ThreadBridgeStackRequiredSizeBytes, ams::os::MemoryPageSize);
    
    alignas(ams::os::MemoryPageSize) constinit u8 g_thread_service_memory[ThreadServiceStackRequiredSizeAligned];
    alignas(ams::os::MemoryPageSize) constinit u8 g_thread_monitor_memory[ThreadMonitorStackRequiredSizeAligned];
    alignas(ams::os::MemoryPageSize) constinit u8 g_thread_bridge_memory[ThreadBridgeStackRequiredSizeAligned];

    // Minimize fs resource usage
    u32 __nx_fsdev_direntry_cache_size = 1;
    bool __nx_fsdev_support_cwd = false;

    /*u32 __nx_applet_type = AppletType_None;
    ViLayerFlags __nx_vi_stray_layer_flags = (ViLayerFlags)0;

    alignas(ams::os::MemoryPageSize) constinit u8 g_nv_transfer_memory[0x40000];
    ::Result __nx_nv_create_tmem(TransferMemory *t, u32 *out_size, Permission perm) {
        *out_size = sizeof(g_nv_transfer_memory);
        
        ::Result rc = tmemCreateFromMemory(t, g_nv_transfer_memory, sizeof(g_nv_transfer_memory), perm);
        if(R_FAILED(rc)) {
            logError("[Main] Could not create TransferMemory\n");            
        } else {
            logDebug("[Main] Successfully created TransferMemory\n");
        }

        return rc;
    }*/

    void __libnx_initheap(void)
    {
        extern char* fake_heap_start;
        extern char* fake_heap_end;        
        void* addr = nullptr;
        Result rc = svcSetHeapSize(&addr, TotalHeapSize);
        if(R_SUCCEEDED(rc)) {
            fake_heap_start = (char*)addr;
            fake_heap_end   = fake_heap_start + TotalHeapSize;
        }
    }

    void __appInit(void)
    {
        Result rc;

        rc = smInitialize();
        if (R_FAILED(rc))
            fatalThrow(MAKERESULT(Module_HomebrewLoader, 1));

        rc = setsysInitialize();
        if (R_SUCCEEDED(rc)) {
            SetSysFirmwareVersion fw;
            rc = setsysGetFirmwareVersion(&fw);
            if (R_SUCCEEDED(rc))
                hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro));
            setsysExit();
        }

        rc = fsInitialize();
        if (R_FAILED(rc))
            fatalThrow(MAKERESULT(Module_HomebrewLoader, 2));

        // The default __appInit of libnx mounts the SD card on the "sdmc:" device
        // right after fsInitialize(). This custom initialization replaces it, so
        // the device is mounted here: the Home Assistant bridge reads its
        // configuration with stdio (sdmc:/config/parental_control/bridge.json).
        fsdevMountSdmc();

        
        if (hosversionAtLeast(16,0,0)) {
            plInitialize(PlServiceType_User);
        } else {
            plInitialize(PlServiceType_System);
        }

        i2cInitialize();
        bpcInitialize();
        hidInitialize();
        hidsysInitialize();
        pmdmntInitialize();
        nsInitialize();
        smExit();
    }

    void __wrap_exit(void)
    {
        smExit(); 
        svcExitProcess();        
        __builtin_unreachable();
    }

    void testMemory() {
        int on_stack = 0;
        int* on_heap = new int(0);

        extern char* fake_heap_start;
        extern char* fake_heap_end;

        //Memory allocation test
        /*for(int s = 0x1000 ; s <= 0x150000 ; s += 5000) {
            void* ptr = aligned_alloc(0x1000, s);
            if(ptr != nullptr) {
                logDebug("Allocation of %i bytes succeeded. @ptr=%p\n", s, (void*)ptr);
                free(ptr);
            } else {
                logDebug("Allocation of %i bytes failed\n", s);    
                break;                                            
            }            
        } */
    }


}

namespace alefbet::pctrl {

    void startIpc(void* service) {
        alefbet::pctrl::srv::Service* srv = static_cast<alefbet::pctrl::srv::Service*>(service);        
        srv->listen();            
    }

    void startMonitor(void* args) {
        void** _args = (void**)args;
        alefbet::pctrl::srv::Monitor* monitor = static_cast<alefbet::pctrl::srv::Monitor*>(_args[0]);
        alefbet::pctrl::srv::Service* service = static_cast<alefbet::pctrl::srv::Service*>(_args[1]);

        monitor->setService(service);
        monitor->loop();
    }

    void startBridge(void* bridge) {
        static_cast<alefbet::pctrl::bridge::Bridge*>(bridge)->loop();
    }

}

int main(int argc, char **argv)
{    
    if (hosversionBefore(9,0,0))
        exit(1);

    clearLog();
    auto settings = loadSettings();
    if(settings.contains(SETTING_LOGLEVEL)) {
        const auto& logLevel = settings[SETTING_LOGLEVEL].int_value;
        setLogLevel(static_cast<LogLevel>(logLevel));
    } else {
        setLogLevel(INFO);
    }

    logInfo("[Main] Parental control starting\n");

    //testMemory();

    // Detect the console language for the notifications. The connection to the
    // service manager has been closed at the end of __appInit(): it is needed to
    // open the SET service, otherwise the detection falls back to English.
    smInitialize();
    if(R_SUCCEEDED(setInitialize())) {
        detectSystemLanguage();
        setExit();
    } else {
        logError("[Main] Could not initialize the SET service\n");
    }
    smExit();
    logInfo("[Main] Notification language: %s\n", current() == Language::French ? "French" : "English");

    ::Result rc = 0;

    // Loop processing the IPC server.        
    Ipc::Server* ipcServer = new Ipc::Server("pctrl");
    alefbet::pctrl::srv::Service* service = new alefbet::pctrl::srv::Service(ipcServer);    

    alefbet::pctrl::bridge::Bridge* bridge = new alefbet::pctrl::bridge::Bridge();
    service->setBridge(bridge);

    Thread threadIpc;
    rc = threadCreate(&threadIpc, alefbet::pctrl::startIpc, service, g_thread_service_memory, ThreadServiceStackRequiredSizeAligned, 0x2c, -2);               
    if(R_FAILED(rc)) {
        logError("Could not create the service thread, error %i:%i.\n", R_MODULE(rc), R_DESCRIPTION(rc));
        return 2;
    }
    rc = threadStart(&threadIpc);
    if(R_FAILED(rc)) {
        logError("Could not start the service thread, error %i:%i.\n", R_MODULE(rc), R_DESCRIPTION(rc));
        return 3;
    }
        
    Thread threadMonitor;
    alefbet::pctrl::srv::Monitor* monitor = new alefbet::pctrl::srv::Monitor();
    void* monitorArgs[2] { monitor, service };
    rc = threadCreate(&threadMonitor, alefbet::pctrl::startMonitor, &monitorArgs, g_thread_monitor_memory, ThreadMonitorStackRequiredSizeAligned, 0x2c, -2);
    if(R_FAILED(rc)) {
        logError("Could not create the monitor thread, error %i:%i.\n", R_MODULE(rc), R_DESCRIPTION(rc));
        return 4;
    }
    rc = threadStart(&threadMonitor); // Run the monitor's loop
    if(R_FAILED(rc)) {
        logError("Could not start the monitor thread, error %i:%i.\n", R_MODULE(rc), R_DESCRIPTION(rc));
        return 5;
    }

    // Start monitoring
    monitor->start(); 

    Thread threadBridge;
    rc = threadCreate(&threadBridge, alefbet::pctrl::startBridge, bridge, g_thread_bridge_memory, ThreadBridgeStackRequiredSizeAligned, 0x2c, -2);
    if(R_FAILED(rc)) {
        logError("Could not create the bridge thread, error %i:%i.\n", R_MODULE(rc), R_DESCRIPTION(rc));
        return 6;
    }
    rc = threadStart(&threadBridge);
    if(R_FAILED(rc)) {
        logError("Could not start the bridge thread, error %i:%i.\n", R_MODULE(rc), R_DESCRIPTION(rc));
        return 7;
    }

    rc = threadWaitForExit(&threadIpc);
    if(R_FAILED(rc)) {
        logError("Could not wait for the service thread to end, error %i:%i.\n", R_MODULE(rc), R_DESCRIPTION(rc));
        return 6;
    }

    rc = threadWaitForExit(&threadMonitor);
    if(R_FAILED(rc)) {
        logError("Could not wait for the monitor thread to end, error %i:%i.\n", R_MODULE(rc), R_DESCRIPTION(rc));
        return 7;
    }

    delete monitor;
    delete service;

    logInfo("Parental control ended\n");

    return 0;
}
