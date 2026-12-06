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

#include <sys/stat.h>
#include <switch.h>
#include <mutex>
#include <cstring>
#include <utility>
#include <vector>
#include <bit>
#include <ranges>
#include "settings_db.h"
#include "../logger.h"
#include "../helpers.h"

using namespace alefbet::pctrl::logger;
using namespace alefbet::pctrl::helpers;

static const char* DATA_DIR = "/config/parental_control";
static const char* SETTINGS_FILENAME = "/config/parental_control/settings.bin";
static const char* SETTINGS_TMP_FILENAME = "/config/parental_control/settings.bin.tmp";
static const char* SETTINGS_BAK_FILENAME = "/config/parental_control/settings.bin.bak";

namespace alefbet::pctrl::database::settings {

    // Binary format constants (see docs/database-binary-format.md for full spec)
    static constexpr u32 SETTINGS_MAGIC = 0x4E535053; // "NSPS"
    static constexpr u32 SETTINGS_VERSION = 1;

    struct BinHeader {
        u32 magic;
        u32 version;
        u64 entryCount;
    } __attribute__((packed));

    struct BinEntryHeader {
        u32 type;
        u32 keyLength;
    } __attribute__((packed));

    // The settings map and the SD card handles are shared by the IPC, monitor
    // and Home Assistant bridge threads. Every public function takes
    // mutex_settings_; the helpers suffixed with "Locked" assume the caller
    // already holds it.
    static FsFileSystem sdmc_;
    static std::mutex mutex_settings_;
    static bool ready_ = false;
    static bool settings_synchronized_ = false;
    static Settings settings_;

    static void saveSettingsLocked();

    /*! @brief Initializes the SD card filesystem access. The settings lock must be held.
     * @return true if successful, false otherwise. */
    static bool prepareLocked() {
        if(ready_) return true;

        ready_ = R_SUCCEEDED(fsOpenSdCardFileSystem(&sdmc_));
        if(!ready_) {
            logError("[Database] Could not get access to SD card\n");
        }

        return ready_;
    }

    /*! @brief Initializes the SD card filesystem access. */
    void prepare() {
        std::lock_guard<std::mutex> lock(mutex_settings_);
        prepareLocked();
    }

    /*! @brief Closes the SD card filesystem handle. */
    void freeFs() {
        std::lock_guard<std::mutex> lock(mutex_settings_);
        if(!ready_) return;

        fsFsClose(&sdmc_);
        ready_ = false;
    }

    /*! @brief Creates the data directory on the SD card if it doesn't exist. The settings lock must be held.
     * @return true if successful, false otherwise. */
    static bool createDataDirectoryLocked()
    {
        if(!prepareLocked()) return false;

        bool result = R_SUCCEEDED(fsFsCreateDirectory(&sdmc_, DATA_DIR));

        return result;
    }

    /*! @brief Loads settings entries from a binary buffer in memory.
     * @param data Pointer to the binary data.
     * @param fileSize Size of the binary data in bytes.
     * @param out Map receiving the entries. It is only meaningful when the
     *        function returns true: a partially parsed file must be discarded.
     * @return true if parsing succeeded, false otherwise. */
    static bool loadEntriesFromBinary(const u8* data, s64 fileSize, Settings& out) {
        if(fileSize < static_cast<s64>(sizeof(BinHeader))) {
            logError("[Database] Settings file too small for header\n");
            return false;
        }

        const BinHeader* header = reinterpret_cast<const BinHeader*>(data);

        if(header->magic != SETTINGS_MAGIC) {
            logError("[Database] Invalid settings magic: %08X\n", header->magic);
            return false;
        }

        if(header->version != SETTINGS_VERSION) {
            logError("[Database] Unsupported settings version: %u (expected %u)\n",
                     header->version, SETTINGS_VERSION);
            return false;
        }

        s64 offset = sizeof(BinHeader);
        for(u64 i = 0; i < header->entryCount; i++) {
            if(offset + static_cast<s64>(sizeof(BinEntryHeader)) > fileSize) {
                logError("[Database] Entry %llu exceeds file bounds\n", i);
                return false;
            }

            const BinEntryHeader* entryHdr = reinterpret_cast<const BinEntryHeader*>(data + offset);
            offset += sizeof(BinEntryHeader);

            if(offset + entryHdr->keyLength > fileSize) {
                logError("[Database] Key string exceeds file bounds\n");
                return false;
            }

            std::string keyStr(reinterpret_cast<const char*>(data + offset), entryHdr->keyLength);
            offset += entryHdr->keyLength;

            Setting setting;
            setting.key = keyStr;
            setting.type = static_cast<SettingType>(entryHdr->type);

            switch(setting.type) {
                case INTEGER: {
                    if(offset + 8 > fileSize) {
                        logError("[Database] INTEGER value exceeds file bounds\n");
                        return false;
                    }
                    std::memcpy(&setting.int_value, data + offset, 8);
                    offset += 8;
                    break;
                }
                case DOUBLE: {
                    if(offset + 8 > fileSize) {
                        logError("[Database] DOUBLE value exceeds file bounds\n");
                        return false;
                    }
                    u64 bits;
                    std::memcpy(&bits, data + offset, 8);
                    setting.double_value = std::bit_cast<double>(bits);
                    offset += 8;
                    break;
                }
                case STRING: {
                    if(offset + 4 > fileSize) {
                        logError("[Database] STRING length exceeds file bounds\n");
                        return false;
                    }
                    u32 valueLength;
                    std::memcpy(&valueLength, data + offset, 4);
                    offset += 4;

                    if(offset + valueLength > fileSize) {
                        logError("[Database] STRING value exceeds file bounds\n");
                        return false;
                    }
                    setting.string_value = std::string(reinterpret_cast<const char*>(data + offset), valueLength);
                    offset += valueLength;

                    if(offset + 1 > fileSize) {
                        logError("[Database] STRING encrypted flag exceeds file bounds\n");
                        return false;
                    }
                    u8 encryptedFlag;
                    std::memcpy(&encryptedFlag, data + offset, 1);
                    setting.encrypted = encryptedFlag != 0;
                    offset += 1;
                    break;
                }
            }

            out[setting.key] = setting;
        }

        return true;
    }

    /*! @brief Outcome of reading one settings file. */
    enum class LoadResult {
        Loaded,   ///< The file exists and was parsed completely.
        Missing,  ///< The file does not exist.
        Empty,    ///< The file exists and is empty.
        Invalid   ///< The file could not be read or parsed.
    };

    /*! @brief Reads and parses one settings file. The settings lock must be held.
     * @param path Path of the file on the SD card.
     * @param out Map receiving the entries when the result is LoadResult::Loaded.
     * @return The outcome of the read. */
    static LoadResult loadFileLocked(const char* path, Settings& out) {
        FsFile file;
        if(R_FAILED(fsFsOpenFile(&sdmc_, path, FsOpenMode_Read, &file))) {
            return LoadResult::Missing;
        }

        s64 fileSize = 0;
        if(R_FAILED(fsFileGetSize(&file, &fileSize))) {
            logError("[Database] Could not get the size of %s\n", path);
            fsFileClose(&file);
            return LoadResult::Invalid;
        }

        logDebug("[Database] File %s size is %lli\n", path, fileSize);

        if(fileSize == 0) {
            fsFileClose(&file);
            return LoadResult::Empty;
        }

        std::vector<u8> buffer(fileSize);
        u64 dataRead = 0;
        const bool read = R_SUCCEEDED(fsFileRead(&file, 0, buffer.data(), fileSize, FsReadOption_None, &dataRead));
        fsFileClose(&file);

        if(!read || dataRead != static_cast<u64>(fileSize)) {
            logError("[Database] Could not read %s\n", path);
            return LoadResult::Invalid;
        }

        Settings parsed;
        if(!loadEntriesFromBinary(buffer.data(), fileSize, parsed)) {
            logError("[Database] Failed to parse the settings entries of %s\n", path);
            return LoadResult::Invalid;
        }

        out = std::move(parsed);
        return LoadResult::Loaded;
    }

    /*! @brief Writes a whole buffer into a new file. The settings lock must be held.
     *
     * The file is created (an existing file with the same name must have been
     * deleted first), written in one call with FsWriteOption_Flush and closed.
     *
     * @param path Path of the file on the SD card.
     * @param buffer Bytes to write.
     * @return true if the whole buffer was written and flushed. */
    static bool writeFileLocked(const char* path, const std::vector<u8>& buffer) {
        if(R_FAILED(fsFsCreateFile(&sdmc_, path, 0, 0))) {
            logError("[Database] Could not create %s\n", path);
            return false;
        }

        FsFile file;
        if(R_FAILED(fsFsOpenFile(&sdmc_, path, FsOpenMode_Write | FsOpenMode_Append, &file))) {
            logError("[Database] Could not open %s for writing\n", path);
            return false;
        }

        const bool written = R_SUCCEEDED(fsFileWrite(&file, 0, buffer.data(), buffer.size(), FsWriteOption_Flush));
        fsFileClose(&file);

        if(!written) {
            logError("[Database] Could not write into %s\n", path);
        }

        return written;
    }

    /*! @brief Loads the settings from the SD card file and returns a copy of the map.
     *
     * The copy lets the caller use the settings without holding the lock: the
     * map is owned by this module and is shared by the IPC, monitor and bridge
     * threads.
     *
     * @return Snapshot of the settings map. */
    Settings loadSettings() {
        std::lock_guard<std::mutex> lock(mutex_settings_);

        if(settings_synchronized_) return settings_;

        logDebug("[Database] Loading settings at %s\n", SETTINGS_FILENAME);

        if(!prepareLocked()) return settings_;

        Settings loaded;
        const LoadResult result = loadFileLocked(SETTINGS_FILENAME, loaded);
        bool persistDefaults = false;
        bool recovered = false;

        if(result != LoadResult::Loaded) {
            // A power loss during a save can leave the new settings in the
            // temporary file (written, not yet renamed) or only the previous
            // version in the backup. The temporary file is the newest one.
            for(const char* candidate : {SETTINGS_TMP_FILENAME, SETTINGS_BAK_FILENAME}) {
                if(loadFileLocked(candidate, loaded) == LoadResult::Loaded) {
                    logInfo("[Database] Settings recovered from %s\n", candidate);
                    recovered = true;
                    break;
                }
            }
        }

        if(result == LoadResult::Loaded || recovered) {
            settings_ = std::move(loaded);
            logInfo("[Database] Loaded %llu settings from file\n", settings_.size());
        } else if(result == LoadResult::Missing || result == LoadResult::Empty) {
            logError("Could not open settings file. Initializing default settings.\n");

            FsDirEntryType type;
            if(R_FAILED(fsFsGetEntryType(&sdmc_, DATA_DIR, &type))) {
                if(!createDataDirectoryLocked()) {
                    logError("[Database] The data directory could not be created.\n");
                    return settings_;
                }
            }

            settings_[SETTING_ENABLED] = Setting {
                .key = SETTING_ENABLED,
                .type = INTEGER,
                .int_value = 1
            };
            persistDefaults = true;
        } else {
            // Unreadable file and no usable copy: keep the file untouched so
            // that it can be inspected, and retry at the next access.
            logError("[Database] The settings file is invalid and no backup could be used\n");
            return settings_;
        }

        settings_synchronized_ = true;

        if(recovered) {
            // Drop the damaged file first, so that the save below does not
            // replace the good backup with it
            fsFsDeleteFile(&sdmc_, SETTINGS_FILENAME);
        }

        if(persistDefaults || recovered) {
            saveSettingsLocked();
        }

        return settings_;
    }

    /*! @brief Saves a single setting to the settings map and persists to disk.
     * @param setting The setting to save. */
    void saveSetting(Setting setting) {
        std::lock_guard<std::mutex> lock(mutex_settings_);
        settings_[setting.key] = std::move(setting);
        saveSettingsLocked();
    }

    /*! @brief Applies a read-modify-write update atomically.
     *
     * The callback runs with the settings lock held, so two writers (the
     * overlay and the Home Assistant bridge) cannot lose each other's changes
     * to the same setting. The file is only rewritten when the callback
     * reports a modification.
     *
     * @param update Callback that edits the settings map and returns true when
     *        the map changed.
     */
    void updateSettings(const std::function<bool(Settings&)>& update) {
        std::lock_guard<std::mutex> lock(mutex_settings_);

        if(update(settings_)) {
            saveSettingsLocked();
        }
    }

    /*! @brief Persists all settings from the map to the SD card file. */
    void saveSettings() {
        std::lock_guard<std::mutex> lock(mutex_settings_);
        saveSettingsLocked();
    }

    /*! @brief Writes the settings map to the SD card file. The settings lock must be held. */
    static void saveSettingsLocked() {
        logDebug("[Database] Saving settings\n");

        if(!prepareLocked()) return;

        const auto& values = settings_ | std::views::values;
        u64 entryCount = settings_.size();

        s64 totalSize = sizeof(BinHeader);
        for(const auto& setting : values) {
            totalSize += sizeof(BinEntryHeader);
            totalSize += setting.key.length();

            switch(setting.type) {
                case INTEGER:
                    totalSize += 8;
                    break;
                case DOUBLE:
                    totalSize += 8;
                    break;
                case STRING:
                    totalSize += 4;
                    totalSize += setting.string_value.length();
                    totalSize += 1;
                    break;
            }
        }

        std::vector<u8> buffer(totalSize);
        u8* writePtr = buffer.data();

        BinHeader header;
        header.magic = SETTINGS_MAGIC;
        header.version = SETTINGS_VERSION;
        header.entryCount = entryCount;
        std::memcpy(writePtr, &header, sizeof(BinHeader));
        writePtr += sizeof(BinHeader);

        for(const auto& setting : values) {
            BinEntryHeader entryHdr;
            entryHdr.type = static_cast<u32>(setting.type);
            entryHdr.keyLength = static_cast<u32>(setting.key.length());
            std::memcpy(writePtr, &entryHdr, sizeof(BinEntryHeader));
            writePtr += sizeof(BinEntryHeader);

            std::memcpy(writePtr, setting.key.data(), setting.key.length());
            writePtr += setting.key.length();

            switch(setting.type) {
                case INTEGER: {
                    std::memcpy(writePtr, &setting.int_value, 8);
                    writePtr += 8;
                    break;
                }
                case DOUBLE: {
                    u64 bits = std::bit_cast<u64>(setting.double_value);
                    std::memcpy(writePtr, &bits, 8);
                    writePtr += 8;
                    break;
                }
                case STRING: {
                    u32 valueLength = static_cast<u32>(setting.string_value.length());
                    std::memcpy(writePtr, &valueLength, 4);
                    writePtr += 4;
                    std::memcpy(writePtr, setting.string_value.data(), valueLength);
                    writePtr += valueLength;
                    u8 encryptedFlag = setting.encrypted ? 1 : 0;
                    std::memcpy(writePtr, &encryptedFlag, 1);
                    writePtr += 1;
                    break;
                }
            }
        }

        logDebug("[Database] Writing %llu bytes (%llu settings) to settings file\n", totalSize, entryCount);

        // Atomic replacement: the new content is written and flushed into a
        // temporary file, the current file becomes the backup, then the
        // temporary file is renamed. A power loss at any step leaves a
        // complete copy that loadSettings() can recover.
        fsFsDeleteFile(&sdmc_, SETTINGS_TMP_FILENAME); // A leftover of an interrupted save

        if(!writeFileLocked(SETTINGS_TMP_FILENAME, buffer)) {
            fsFsDeleteFile(&sdmc_, SETTINGS_TMP_FILENAME);
            logError("[Database] The settings were not saved, the current file is kept\n");
            return;
        }

        FsDirEntryType type;
        if(R_SUCCEEDED(fsFsGetEntryType(&sdmc_, SETTINGS_FILENAME, &type))) {
            fsFsDeleteFile(&sdmc_, SETTINGS_BAK_FILENAME);
            if(R_FAILED(fsFsRenameFile(&sdmc_, SETTINGS_FILENAME, SETTINGS_BAK_FILENAME))) {
                // The new content is safe in the temporary file
                logError("[Database] Could not back up the settings file\n");
                fsFsDeleteFile(&sdmc_, SETTINGS_FILENAME);
            }
        }

        if(R_FAILED(fsFsRenameFile(&sdmc_, SETTINGS_TMP_FILENAME, SETTINGS_FILENAME))) {
            logError("[Database] Could not rename the temporary settings file; it will be recovered at the next start\n");
            return;
        }

        logDebug("[Database] Successfully wrote %llu bytes to settings\n", totalSize);
    }

}
