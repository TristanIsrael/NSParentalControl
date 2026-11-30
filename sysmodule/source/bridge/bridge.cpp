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
#include "../extra_time_request.h"

#include <switch.h>

#include <set>

using namespace alefbet::pctrl::helpers;
using namespace alefbet::pctrl::i18n;
using namespace alefbet::pctrl::logger;

namespace {

    /*! @brief Delay before a new connection attempt when the broker is unreachable. */
    constexpr std::uint64_t kReconnectDelayNs = 5'000'000'000ULL;

    /*! @brief Minimum interval between two detailed connection failure messages.
     *
     * A broker that stays offline for hours must not make the sysmodule write
     * to the SD card every 5 seconds: the failure is logged on the state change,
     * then only every 5 minutes. The reconnection attempts keep their 5 second
     * period.
     */
    constexpr std::uint64_t kConnectionFailureLogPeriodNs = 5 * 60'000'000'000ULL;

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

        if(loaded.enabled && !loaded.hasValidToken()) {
            // The token is never printed. Without a valid token the bridge can
            // still publish the state, but it must stay read-only.
            if(loaded.token.empty()) {
                logError("[Bridge] No token configured: only the read-only state is published, remote commands are rejected\n");
            } else {
                logError("[Bridge] Invalid token (16-128 characters from A-Z a-z 0-9 . _ - required): only the read-only state is published, remote commands are rejected\n");
            }
        }
    }

    /*! @brief Requests a state refresh on the next loop iteration.
     *
     * Called by the IPC service when the extra time request changes, so Home
     * Assistant sees the request immediately instead of waiting for the state
     * publication interval.
     */
    void Bridge::requestStateRefresh() {
        dirty_ = true;
    }

    /*! @brief Refreshes the state and forces the request sensor to toggle.
     *
     * The bridge publishes an OFF payload before the regular state, so a new
     * request always produces an off-to-on transition that the Home Assistant
     * automation can trigger on, even when the previous request expired but had
     * not been published as OFF yet.
     */
    void Bridge::requestExtraTimeStateReset() {
        resetExtraTimeState_ = true;
        dirty_ = true;
    }

    /*! @brief Returns the configured state and the live connection state. */
    BridgeStatus Bridge::status() const {
        std::lock_guard<std::mutex> lock(configMutex_);

        BridgeStatus result;
        result.enabled = config_.enabled;
        // Without a valid token no command can be authenticated: report the
        // remote management as blocked even if the opt-in is set in the file.
        result.remoteManagement = config_.remoteManagement && config_.hasValidToken();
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
            config = config_;
        }

        if(enabled && !config.hasValidToken()) {
            logError("[Bridge] Remote management requires a valid token (16-128 characters from A-Z a-z 0-9 . _ -)\n");
            return false;
        }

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

        // Pending extra time request. The store and the service share the same
        // steady clock; when it is unavailable the request cannot be aged, so
        // it is not published at all.
        const s64 steadySeconds = helpers::getSteadyClockSeconds();
        if(steadySeconds >= 0) {
            const auto now = static_cast<std::uint64_t>(steadySeconds);
            const auto pending = extra_time::pending(now);
            if(pending.has_value()) {
                snapshot.extraTimeRequest.pending = true;
                snapshot.extraTimeRequest.uid = pending->uid;
                // Default to the UID when the profile disappeared meanwhile.
                snapshot.extraTimeRequest.nickname = pending->uid;
                snapshot.extraTimeRequest.pendingMinutes = extra_time::pendingMinutes(now);
                snapshot.extraTimeRequest.remainingMinutes = 0;

                for(const auto& user : snapshot.users) {
                    if(user.uid != pending->uid) {
                        continue;
                    }
                    snapshot.extraTimeRequest.nickname = user.nickname.empty() ? user.uid : user.nickname;
                    const int remaining = static_cast<int>(user.dailyLimit) +
                                          static_cast<int>(user.bonusMinutes) -
                                          static_cast<int>(user.usedMinutes);
                    snapshot.extraTimeRequest.remainingMinutes = remaining > 0 ? static_cast<std::uint16_t>(remaining) : 0;
                    break;
                }
            }
        } else {
            logDebug("[Bridge] Extra time request not published: the monotonic clock is unavailable\n");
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

    /*! @brief Publishes the discovery payload when it changed (retained).
     *
     * Home Assistant does not remove a component that merely disappears from
     * the device payload: the component must first be published with only its
     * platform (`p`) option. The components of a user removed from the console,
     * or the writable entities hidden when the token is invalid, are therefore
     * removed explicitly before the regular payload is published.
     */
    void Bridge::publishDiscovery(const Snapshot& snapshot) {
        BridgeConfig config;
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            config = config_;
        }

        const std::string topic = payload::discoveryTopic(config);
        std::vector<payload::DiscoveryComponent> components;
        const std::string text = payload::buildDiscovery(snapshot, config, &components);
        if(text.empty()) {
            return;
        }

        // A changed discovery prefix leaves a retained payload under the old
        // topic, which would create a second, stale copy of the device. Clear
        // it before publishing the new one.
        if(!publishedDiscoveryTopic_.empty() && publishedDiscoveryTopic_ != topic) {
            if(!client_.publish(publishedDiscoveryTopic_, "", true)) {
                return;
            }
            logInfo("[Bridge] Previous discovery topic %s cleared\n", publishedDiscoveryTopic_.c_str());
            publishedDiscovery_.clear();
            publishedDiscoveryTopic_.clear();
            publishedComponents_.clear();
        }

        // Components present in the previous payload but absent from the new
        // one must be removed with the platform-only form.
        const auto removed = payload::removedComponents(publishedComponents_, components);

        if(!removed.empty()) {
            const std::string removal = payload::buildDiscoveryRemoval(removed, snapshot);
            if(removal.empty() || !client_.publish(topic, removal, true)) {
                // The regular payload is not published yet: the next discovery
                // refresh must retry the removal, otherwise Home Assistant
                // would keep the entities of the removed user.
                return;
            }
            logInfo("[Bridge] Home Assistant discovery removal published for %u component(s)\n",
                    static_cast<unsigned>(removed.size()));
        }

        if(text == publishedDiscovery_ && topic == publishedDiscoveryTopic_) {
            return;
        }

        if(client_.publish(topic, text, true)) {
            publishedDiscovery_ = text;
            publishedDiscoveryTopic_ = topic;
            publishedComponents_ = components;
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
                // Granting the bonus fulfils the request of that child only.
                extra_time::clear(command.uid);
                logInfo("[Bridge] %i bonus minutes granted remotely to %s\n", command.value, nickname.c_str());
                NotificationsController::notifyRemoteSettingsChanged(
                    trf("Extra play time granted: %s", formatDuration(command.value)));
                break;
            }
            case payload::CommandKind::DismissExtraTime: {
                extra_time::clearAll();
                logInfo("[Bridge] Extra time request dismissed remotely\n");
                NotificationsController::notifyExtraTimeDismissed();
                break;
            }
            case payload::CommandKind::Enabled: {
                helpers::setEnabled(command.value != 0);
                if(command.value == 0) {
                    // A disabled control cannot grant anything: drop the request
                    // so Home Assistant does not show an action that cannot be
                    // applied.
                    extra_time::clearAll();
                }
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
        // entry in the settings (the UID comes from the network). The global
        // commands (enabled, dismiss) carry no UID.
        if(command.kind != payload::CommandKind::Enabled &&
           command.kind != payload::CommandKind::DismissExtraTime) {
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
                // The bridge is disabled: the next connection attempt (after a
                // re-enable) is a new state change and must be logged in full.
                connectionFailure_ = false;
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

            const std::uint64_t connectTime = nowNs();
            const bool logDetails = !connectionFailure_ ||
                                    connectTime - lastConnectionFailureLogNs_ >= kConnectionFailureLogPeriodNs;

            if(!client_.connectTo(options, 5000, logDetails)) {
                if(!connectionFailure_) {
                    // State change: report the failure once with its details.
                    logError("[Bridge] The broker is unreachable, retrying every 5 seconds\n");
                    connectionFailure_ = true;
                    lastConnectionFailureLogNs_ = connectTime;
                } else if(logDetails) {
                    // Still offline: repeat the details at most every 5 minutes.
                    logInfo("[Bridge] The broker is still unreachable\n");
                    lastConnectionFailureLogNs_ = connectTime;
                }

                svcSleepThread(kReconnectDelayNs);
                loadConfiguration();
                continue;
            }

            if(connectionFailure_) {
                logInfo("[Bridge] The broker is reachable again\n");
                connectionFailure_ = false;
            }

            connected_ = true;
            published_.clear();
            // The retained discovery payload is republished after a
            // reconnection, but the remembered components are kept: a user
            // removed while the bridge was offline must still be removed from
            // Home Assistant with the platform-only form.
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

                // A new request may replace an expired one before the periodic
                // state publish turned the sensor OFF. Force the transition so
                // the Home Assistant notification automation fires again.
                if(resetExtraTimeState_.exchange(false)) {
                    const std::string requestTopic = config.baseTopic + "/state/extra_time_request";
                    if(client_.publish(requestTopic, "OFF", true)) {
                        published_[requestTopic] = "OFF";
                        dirty_ = true;
                    } else {
                        resetExtraTimeState_ = true;
                    }
                }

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
                    }

                    if(changed) {
                        // Keep the session configuration (`config`) until the
                        // cleanup below: after a base_topic change, or when the
                        // bridge is disabled, the old availability topic must
                        // receive the retained "offline" message.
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
