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

#include "bridge.h"
#include "../helpers.h"
#include "../i18n/i18n.h"
#include "../logger.h"
#include "../notifications_controller.h"

#include <switch.h>

#include <set>

using namespace alefbet::pctrl::helpers;
using namespace alefbet::pctrl::i18n;
using namespace alefbet::pctrl::logger;

namespace {

    /*! @brief Delay before a new connection attempt when the broker is unreachable. */
    constexpr std::uint64_t kReconnectDelayNs = 5'000'000'000ULL;

    /*! @brief Period of the configuration file check while the bridge is idle. */
    constexpr std::uint64_t kIdleConfigCheckNs = 15'000'000'000ULL;

    /*! @brief Period of the configuration file check while connected. */
    constexpr std::uint64_t kConfigCheckPeriodNs = 30'000'000'000ULL;

    /*! @brief Timeout of a single wait for incoming data. */
    constexpr std::uint32_t kPollTimeoutMs = 1000;

    /*! @brief Returns the monotonic time in nanoseconds. */
    std::uint64_t nowNs() {
        return armTicksToNs(armGetSystemTick());
    }

}

namespace alefbet::pctrl::bridge {

    /*! @brief Reads the configuration file and keeps the current one on failure.
     *
     * A missing file is the normal state when the Home Assistant integration is
     * not used, so it only produces a debug trace.
     */
    void Bridge::loadConfiguration() {
        BridgeConfig loaded;
        if(!BridgeConfigStore::load(loaded)) {
            // A missing or unreadable file disables the bridge: removing
            // bridge.json must be enough to stop the network activity.
            std::lock_guard<std::mutex> lock(configMutex_);
            if(config_ != BridgeConfig{}) {
                config_ = BridgeConfig{};
                logInfo("[Bridge] No valid configuration, bridge disabled\n");
            }
            return;
        }

        {
            std::lock_guard<std::mutex> lock(configMutex_);
            if(config_ == loaded) {
                return;
            }
            config_ = loaded;
        }

        logInfo("[Bridge] Configuration loaded (enabled=%s, remote management=%s, broker=%s:%u)\n",
                loaded.enabled ? "yes" : "no",
                loaded.remoteManagement ? "yes" : "no",
                loaded.brokerHost.c_str(),
                static_cast<unsigned>(loaded.brokerPort));
    }

    /*! @brief Returns the configured state and the live connection state. */
    BridgeStatus Bridge::status() const {
        std::lock_guard<std::mutex> lock(configMutex_);

        BridgeStatus result;
        result.enabled = config_.enabled;
        result.remoteManagement = config_.remoteManagement;
        result.connected = connected_.load();
        return result;
    }

    /*! @brief Persists the opt-in and notifies the bridge thread.
     *
     * The in-memory value is reverted when the file cannot be written, so the
     * overlay switch and bridge.json can never disagree.
     */
    bool Bridge::setRemoteManagement(bool enabled) {
        BridgeConfig config;
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            config_.remoteManagement = enabled;
            config = config_;
        }

        const bool saved = BridgeConfigStore::save(config);
        if(!saved) {
            std::lock_guard<std::mutex> lock(configMutex_);
            config_.remoteManagement = !enabled;
            logError("[Bridge] Remote management not persisted, change reverted\n");
            return false;
        }

        dirty_ = true;
        logInfo("[Bridge] Remote management %s\n", enabled ? "enabled" : "disabled");
        return true;
    }

    /*! @brief Builds the state published to Home Assistant.
     *
     * The usage is read with the same helper as the monitor, so the values shown
     * in Home Assistant are exactly the ones the console enforces.
     */
    Snapshot Bridge::buildSnapshot() {
        Snapshot snapshot;
        snapshot.enabled = helpers::isEnabled();
        snapshot.remoteManagement = status().remoteManagement;
#ifdef VERSION
        snapshot.version = VERSION;
#else
        snapshot.version = "unknown";
#endif

        const auto users = helpers::getUsersList();
        snapshot.users.reserve(users.size());

        for(const auto& user : users) {
            UserSnapshot entry;
            entry.uid = helpers::accountUidToString(user.uid);
            entry.nickname = user.nickname;
            entry.usedMinutes = helpers::getUserUsageTimeForToday(user.uid);
            entry.dailyLimit = helpers::getDailyLimitForUser(entry.uid);
            entry.bonusMinutes = helpers::getBonusTimeForUser(entry.uid);
            entry.bedtime = helpers::getBedtime(entry.uid);
            entry.gameStart = helpers::getGameStartTime(entry.uid);
            snapshot.users.push_back(entry);
        }

        const u64 pid = helpers::getRunningApplicationPid();
        if(pid != 0) {
            const u64 titleId = helpers::getRunningApplicationTitleId(pid);
            if(titleId != 0) {
                snapshot.runningTitleId = helpers::titleIdToString(titleId);
                if(titleId != cachedTitleId_) {
                    // The application control data is large: only read it when the title changes
                    cachedTitleId_ = titleId;
                    cachedTitleName_ = helpers::getApplicationName(titleId);
                }
                snapshot.runningTitle = cachedTitleName_;
            }

            const auto current = helpers::getCurrentUser();
            if(current.isValid()) {
                snapshot.currentUser = current.nickname;
                snapshot.currentUserUid = helpers::accountUidToString(current.uid);
            }
        }

        return snapshot;
    }

    /*! @brief Publishes the discovery payload when it changed (retained). */
    void Bridge::publishDiscovery(const Snapshot& snapshot) {
        BridgeConfig config;
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            config = config_;
        }

        const std::string text = payload::buildDiscovery(snapshot, config);
        if(text.empty() || text == publishedDiscovery_) {
            return;
        }

        if(client_.publish(payload::discoveryTopic(config), text, true)) {
            publishedDiscovery_ = text;
            logInfo("[Bridge] Home Assistant discovery published\n");
        }
    }

    /*! @brief Publishes the state topics whose payload changed.
     *
     * The topics of the users that disappeared from the console are cleared, so
     * Home Assistant does not keep entities for a removed profile.
     */
    void Bridge::publishStates(const Snapshot& snapshot, bool force) {
        BridgeConfig config;
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            config = config_;
        }

        const auto messages = payload::buildStates(snapshot, config);
        std::set<std::string> current;

        for(const auto& message : messages) {
            current.insert(message.topic);

            const auto it = published_.find(message.topic);
            if(!force && it != published_.end() && it->second == message.payload) {
                continue;
            }

            if(client_.publish(message.topic, message.payload, true)) {
                published_[message.topic] = message.payload;
            }
        }

        for(auto it = published_.begin() ; it != published_.end() ; ) {
            if(current.count(it->first) == 0) {
                if(client_.publish(it->first, "", true)) {
                    it = published_.erase(it);
                } else {
                    ++it;
                }
            } else {
                ++it;
            }
        }
    }

    /*! @brief Returns the nickname of a user, or the UID when it is unknown. */
    std::string Bridge::nicknameOf(const std::string& uid) const {
        const auto user = helpers::getUserFromAccountUid(helpers::accountUidFromString(uid));
        return user.isValid() ? user.nickname : uid;
    }

    /*! @brief Applies a command received from Home Assistant.
     *
     * Every change goes through the same helper as the overlay: the usage
     * history, the serialized formats and the tamper protection are untouched.
     * The change is notified on the console and written to the log, so a remote
     * modification is always visible.
     */
    void Bridge::applyCommand(const payload::Command& command) {
        const std::string nickname = nicknameOf(command.uid);

        switch(command.kind) {
            case payload::CommandKind::DailyLimit: {
                const u16 previous = helpers::getDailyLimitForUser(command.uid);
                helpers::setDailyLimitForUser(command.uid, static_cast<u16>(command.value));
                logInfo("[Bridge] Daily limit of %s changed remotely: %u -> %i\n", nickname.c_str(), previous, command.value);
                NotificationsController::notifyRemoteSettingsChanged(trf("%s settings updated remotely", nickname));
                break;
            }
            case payload::CommandKind::Bedtime: {
                const u16 previous = helpers::getBedtime(command.uid);
                helpers::setBedtime(command.uid, static_cast<u16>(command.value));
                logInfo("[Bridge] Bed time of %s changed remotely: %u -> %i\n", nickname.c_str(), previous, command.value);
                NotificationsController::notifyRemoteSettingsChanged(trf("%s settings updated remotely", nickname));
                break;
            }
            case payload::CommandKind::GameStart: {
                const u16 previous = helpers::getGameStartTime(command.uid);
                helpers::setGameStartTime(command.uid, static_cast<u16>(command.value));
                logInfo("[Bridge] Play start of %s changed remotely: %u -> %i\n", nickname.c_str(), previous, command.value);
                NotificationsController::notifyRemoteSettingsChanged(trf("%s settings updated remotely", nickname));
                break;
            }
            case payload::CommandKind::Bonus: {
                helpers::addBonusTimeForUser(command.uid, static_cast<u16>(command.value));
                logInfo("[Bridge] %i bonus minutes granted remotely to %s\n", command.value, nickname.c_str());
                NotificationsController::notifyRemoteSettingsChanged(trf("%s settings updated remotely", nickname));
                break;
            }
            case payload::CommandKind::Enabled: {
                helpers::setEnabled(command.value != 0);
                logInfo("[Bridge] Parental control changed remotely: %s\n", command.value != 0 ? "enabled" : "disabled");
                NotificationsController::notifyRemoteSettingsChanged(tr("Parental control settings updated remotely"));
                break;
            }
            default:
                return;
        }

        dirty_ = true;
    }

    /*! @brief Decodes a message received from the broker and applies it.
     *
     * Retained commands are ignored: the broker replays them whenever the
     * subscription is recreated (for example when the console wakes up), and a
     * command like "add 15 minutes" must not be applied twice.
     */
    void Bridge::handleMessage(const mqtt::IncomingPacket& packet) {
        if(packet.retain) {
            logInfo("[Bridge] Retained command on %s ignored\n", packet.topic.c_str());
            return;
        }

        BridgeConfig config;
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            config = config_;
        }

        payload::Command command = payload::decodeTopic(packet.topic, config);
        if(command.kind == payload::CommandKind::None) {
            return;
        }

        // The console opt-in comes first: the token is not even looked at when
        // the administrator did not allow remote changes.
        if(!config.remoteManagement) {
            logInfo("[Bridge] Remote management is disabled, command ignored\n");
            return;
        }

        if(!payload::decodePayload(command, packet.payload, config)) {
            logError("[Bridge] Command rejected on %s: %s\n", packet.topic.c_str(), command.error.c_str());
            return;
        }

        // A command for a profile that does not exist must not insert a phantom
        // entry in the settings (the UID comes from the network)
        if(command.kind != payload::CommandKind::Enabled) {
            const auto user = helpers::getUserFromAccountUid(helpers::accountUidFromString(command.uid));
            if(!user.isValid()) {
                logError("[Bridge] Unknown user '%s', command ignored\n", command.uid.c_str());
                return;
            }
        }

        applyCommand(command);
    }

    /*! @brief Publishes the availability and remembers the last value. */
    static void publishAvailability(MqttClient& client, BridgeConfig& config, std::string& published, const char* value) {
        if(published == value) {
            return;
        }

        if(client.publish(payload::availabilityTopic(config), value, true)) {
            published = value;
        }
    }

    /*! @brief Main loop of the bridge thread.
     *
     * The loop never returns: when the bridge is disabled it stays idle, which
     * lets the administrator enable it from the console without a reboot.
     */
    void Bridge::loop() {
        logInfo("[Bridge] Bridge thread started\n");
        loadConfiguration();

        while(true) {
            BridgeConfig config;
            {
                std::lock_guard<std::mutex> lock(configMutex_);
                config = config_;
            }

            if(!config.isUsable()) {
                svcSleepThread(kIdleConfigCheckNs);
                loadConfiguration();
                continue;
            }

            MqttOptions options;
            options.host = config.brokerHost;
            options.port = config.brokerPort;
            options.clientId = config.clientId;
            options.username = config.username;
            options.password = config.password;
            options.willTopic = payload::availabilityTopic(config);
            options.willPayload = "offline";
            options.keepAliveSeconds = 60;

            if(!client_.connectTo(options)) {
                svcSleepThread(kReconnectDelayNs);
                loadConfiguration();
                continue;
            }

            connected_ = true;
            published_.clear();
            publishedDiscovery_.clear();
            publishedAvailability_.clear();

            publishAvailability(client_, config, publishedAvailability_, "online");

            auto snapshot = buildSnapshot();
            publishDiscovery(snapshot);
            publishStates(snapshot, true);

            if(!client_.subscribe(config.baseTopic + "/cmd/#")) {
                logError("[Bridge] Could not subscribe to the command topics\n");
            }

            std::uint64_t lastState = nowNs();
            std::uint64_t lastConfigCheck = nowNs();

            while(client_.isConnected()) {
                if(!client_.poll(kPollTimeoutMs, [this](const mqtt::IncomingPacket& packet) {
                        handleMessage(packet);
                    })) {
                    break;
                }

                client_.keepAlive();

                if(client_.isTimedOut()) {
                    logError("[Bridge] The broker stopped answering\n");
                    break;
                }

                const std::uint64_t now = nowNs();
                const std::uint64_t statePeriod = static_cast<std::uint64_t>(config.stateIntervalSeconds) * 1'000'000'000ULL;

                if(dirty_.exchange(false) || now - lastState >= statePeriod) {
                    const auto current = buildSnapshot();
                    publishDiscovery(current);
                    publishStates(current, false);
                    lastState = now;
                }

                if(now - lastConfigCheck >= kConfigCheckPeriodNs) {
                    lastConfigCheck = now;
                    loadConfiguration();

                    bool changed = false;
                    {
                        std::lock_guard<std::mutex> lock(configMutex_);
                        changed = config_ != config;
                        config = config_;
                    }

                    if(changed) {
                        logInfo("[Bridge] Configuration changed, reconnecting\n");
                        break;
                    }
                }
            }

            publishAvailability(client_, config, publishedAvailability_, "offline");
            client_.disconnect();
            connected_ = false;
            dirty_ = false;

            svcSleepThread(kReconnectDelayNs);
            loadConfiguration();
        }
    }

}
