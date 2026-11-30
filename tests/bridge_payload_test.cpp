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

#include "test_framework.h"
#include "bridge/bridge_payload.h"
#include "bridge/json.h"

#include <string>

using namespace alefbet::pctrl::bridge;
using namespace alefbet::pctrl::bridge::payload;

namespace {

    BridgeConfig makeConfig() {
        BridgeConfig config;
        config.enabled = true;
        config.remoteManagement = true;
        config.brokerHost = "192.168.1.10";
        config.brokerPort = 1883;
        config.baseTopic = "pctrl";
        config.discoveryPrefix = "homeassistant";
        config.token = "secret-token-1234";
        return config;
    }

    UserSnapshot makeUser() {
        UserSnapshot user;
        user.uid = "1234:5678";
        user.nickname = "Luis";
        user.usedMinutes = 30;
        user.dailyLimit = 120;
        user.bonusMinutes = 15;
        user.bedtime = 21 * 60 + 30;
        user.gameStart = 7 * 60;
        return user;
    }

    Snapshot makeSnapshot() {
        Snapshot snapshot;
        snapshot.enabled = true;
        snapshot.remoteManagement = true;
        snapshot.version = "2.5";
        snapshot.currentUser = "Luis";
        snapshot.currentUserUid = "1234:5678";
        snapshot.runningTitle = "Mario Kart 8";
        snapshot.runningTitleId = "0100152000022000";
        snapshot.users.push_back(makeUser());
        return snapshot;
    }

    const std::string* findState(const std::vector<TopicValue>& messages, const std::string& topic) {
        for(const auto& message : messages) {
            if(message.topic == topic) {
                return &message.payload;
            }
        }
        return nullptr;
    }

}

TEST(discovery_topic_uses_prefix) {
    CHECK_EQ(discoveryTopic(makeConfig()), std::string("homeassistant/device/pctrl_switch/config"));
}

TEST(availability_topic_uses_base_topic) {
    CHECK_EQ(availabilityTopic(makeConfig()), std::string("pctrl/availability"));
}

TEST(discovery_payload_is_valid_json) {
    const auto payload = buildDiscovery(makeSnapshot(), makeConfig());
    CHECK_TRUE(!payload.empty());

    json::Value root;
    CHECK_TRUE(json::parse(payload, root));
    CHECK_TRUE(root.isObject());
    CHECK_TRUE(root.get("dev") != nullptr);
    CHECK_TRUE(root.get("o") != nullptr);
    CHECK_TRUE(root.get("cmps") != nullptr);
    CHECK_EQ(root.getString("avty_t"), std::string("pctrl/availability"));
}

TEST(discovery_payload_exposes_global_entities) {
    const auto payload = buildDiscovery(makeSnapshot(), makeConfig());
    json::Value root;
    CHECK_TRUE(json::parse(payload, root));
    const json::Value* components = root.get("cmps");
    CHECK_TRUE(components != nullptr);
    if(components == nullptr) return;

    CHECK_TRUE(components->get("enabled") != nullptr);
    CHECK_TRUE(components->get("current_user") != nullptr);
    CHECK_TRUE(components->get("running_game") != nullptr);
    CHECK_TRUE(components->get("remote_management") != nullptr);
    CHECK_TRUE(components->get("extra_time_request") != nullptr);
    CHECK_TRUE(components->get("extra_time_dismiss") != nullptr);

    const json::Value* enabled = components->get("enabled");
    CHECK_EQ(enabled->getString("p"), std::string("switch"));
    CHECK_EQ(enabled->getString("cmd_t"), std::string("pctrl/cmd/enabled"));
    CHECK_TRUE(enabled->getString("pl_on").find("secret-token-1234") != std::string::npos);
}

TEST(discovery_payload_exposes_one_set_per_user) {
    const auto payload = buildDiscovery(makeSnapshot(), makeConfig());
    json::Value root;
    CHECK_TRUE(json::parse(payload, root));
    const json::Value* components = root.get("cmps");
    CHECK_TRUE(components != nullptr);
    if(components == nullptr) return;

    CHECK_TRUE(components->get("u_1234_5678_used") != nullptr);
    CHECK_TRUE(components->get("u_1234_5678_remaining") != nullptr);
    CHECK_TRUE(components->get("u_1234_5678_bonus") != nullptr);
    CHECK_TRUE(components->get("u_1234_5678_limit") != nullptr);
    CHECK_TRUE(components->get("u_1234_5678_bedtime") != nullptr);
    CHECK_TRUE(components->get("u_1234_5678_start") != nullptr);
    CHECK_TRUE(components->get("u_1234_5678_bonus_add") != nullptr);

    const json::Value* limit = components->get("u_1234_5678_limit");
    CHECK_EQ(limit->getString("p"), std::string("number"));
    CHECK_EQ(limit->getString("cmd_t"), std::string("pctrl/cmd/1234:5678/limit"));
    CHECK_EQ(limit->getInt("max"), 1440);
    CHECK_EQ(limit->getString("default_entity_id"), std::string("number.pctrl_1234_5678_limit"));
}

TEST(discovery_payload_has_no_writable_entities_when_token_is_empty) {
    auto config = makeConfig();
    config.token.clear();
    const auto payload = buildDiscovery(makeSnapshot(), config);
    json::Value root;
    CHECK_TRUE(json::parse(payload, root));
    const json::Value* components = root.get("cmps");
    CHECK_TRUE(components != nullptr);
    if(components == nullptr) return;

    // The bridge stays read-only: no command topic and no token template
    CHECK_TRUE(components->get("enabled") == nullptr);
    CHECK_TRUE(components->get("u_1234_5678_limit") == nullptr);
    CHECK_TRUE(components->get("u_1234_5678_bedtime") == nullptr);
    CHECK_TRUE(components->get("u_1234_5678_start") == nullptr);
    CHECK_TRUE(components->get("u_1234_5678_bonus_add") == nullptr);
    CHECK_TRUE(components->get("u_1234_5678_bonus_add_30") == nullptr);
    CHECK_TRUE(components->get("u_1234_5678_bonus_add_60") == nullptr);
    CHECK_TRUE(components->get("extra_time_dismiss") == nullptr);
    CHECK_TRUE(components->get("extra_time_request") != nullptr);
    CHECK_TRUE(components->get("u_1234_5678_used") != nullptr);
    CHECK_TRUE(payload.find("secret-token") == std::string::npos);
    CHECK_TRUE(payload.find("\"cmd_t\"") == std::string::npos);
}

TEST(discovery_payload_ignores_an_invalid_token) {
    auto config = makeConfig();
    config.token = "short";
    const auto payload = buildDiscovery(makeSnapshot(), config);
    json::Value root;
    CHECK_TRUE(json::parse(payload, root));
    const json::Value* components = root.get("cmps");
    CHECK_TRUE(components != nullptr);
    if(components == nullptr) return;
    CHECK_TRUE(components->get("enabled") == nullptr);
    CHECK_TRUE(components->get("u_1234_5678_limit") == nullptr);
    CHECK_TRUE(payload.find("short") == std::string::npos);
}

TEST(discovery_payload_reports_its_components) {
    std::vector<DiscoveryComponent> components;
    const auto payload = buildDiscovery(makeSnapshot(), makeConfig(), &components);
    CHECK_TRUE(!payload.empty());
    CHECK_TRUE(!components.empty());

    const auto has = [&components](const std::string& id, const std::string& platform) {
        for(const auto& component : components) {
            if(component.id == id) {
                return component.platform == platform;
            }
        }
        return false;
    };

    CHECK_TRUE(has("enabled", "switch"));
    CHECK_TRUE(has("current_user", "sensor"));
    CHECK_TRUE(has("remote_management", "binary_sensor"));
    CHECK_TRUE(has("extra_time_request", "binary_sensor"));
    CHECK_TRUE(has("extra_time_dismiss", "button"));
    CHECK_TRUE(has("u_1234_5678_limit", "number"));
    CHECK_TRUE(has("u_1234_5678_bedtime", "time"));
    CHECK_TRUE(has("u_1234_5678_bonus_add", "button"));
    CHECK_TRUE(has("u_1234_5678_bonus_add_30", "button"));
    CHECK_TRUE(has("u_1234_5678_bonus_add_60", "button"));
}

TEST(discovery_removal_payload_uses_the_platform_only_form) {
    std::vector<DiscoveryComponent> removed = {
        {"u_1234_5678_used", "sensor"},
        {"u_1234_5678_limit", "number"},
        {"u_1234_5678_bedtime", "time"}
    };
    const auto payload = buildDiscoveryRemoval(removed, makeSnapshot());
    CHECK_TRUE(!payload.empty());

    json::Value root;
    CHECK_TRUE(json::parse(payload, root));
    CHECK_TRUE(root.get("dev") != nullptr);
    CHECK_TRUE(root.get("o") != nullptr);
    const json::Value* components = root.get("cmps");
    CHECK_TRUE(components != nullptr);
    if(components == nullptr) return;

    const json::Value* used = components->get("u_1234_5678_used");
    CHECK_TRUE(used != nullptr);
    if(used == nullptr) return;
    CHECK_EQ(used->getString("p"), std::string("sensor"));
    CHECK_TRUE(used->get("unique_id") == nullptr);
    CHECK_TRUE(used->get("stat_t") == nullptr);

    const json::Value* limit = components->get("u_1234_5678_limit");
    CHECK_TRUE(limit != nullptr);
    if(limit == nullptr) return;
    CHECK_EQ(limit->getString("p"), std::string("number"));
}

TEST(discovery_removal_payload_is_empty_without_components) {
    CHECK_TRUE(buildDiscoveryRemoval({}, makeSnapshot()).empty());
}

TEST(discovery_removed_components_are_the_ones_that_disappeared) {
    const std::vector<DiscoveryComponent> previous = {
        {"enabled", "switch"},
        {"u_1111_2222_used", "sensor"},
        {"u_1111_2222_limit", "number"}
    };
    const std::vector<DiscoveryComponent> current = {
        {"enabled", "switch"},
        {"u_1111_2222_used", "sensor"}
    };

    const auto removed = removedComponents(previous, current);
    CHECK_EQ(removed.size(), std::size_t(1));
    if(removed.size() != 1) return;
    CHECK_EQ(removed[0].id, std::string("u_1111_2222_limit"));
    CHECK_EQ(removed[0].platform, std::string("number"));

    CHECK_TRUE(removedComponents(current, current).empty());
    CHECK_TRUE(removedComponents({}, current).empty());

    const std::vector<DiscoveryComponent> replaced = {
        {"enabled", "binary_sensor"}
    };
    const std::vector<DiscoveryComponent> replacedWith = {
        {"enabled", "switch"}
    };
    const auto changed = removedComponents(replaced, replacedWith);
    CHECK_EQ(changed.size(), std::size_t(1));
    if(changed.size() != 1) return;
    CHECK_EQ(changed[0].id, std::string("enabled"));
    CHECK_EQ(changed[0].platform, std::string("binary_sensor"));
}

TEST(token_validation_enforces_length_and_charset) {
    CHECK_TRUE(isValidToken("0123456789abcdef"));       // exactly 16 characters
    CHECK_TRUE(isValidToken("A-Z_a-z.0123456789"));
    CHECK_TRUE(!isValidToken("0123456789abcde"));       // 15 characters
    CHECK_TRUE(!isValidToken(""));
    CHECK_TRUE(!isValidToken("0123456789abcdef\""));
    CHECK_TRUE(!isValidToken("0123456789abcdef\\"));
    CHECK_TRUE(!isValidToken("0123456789 abcdef"));
    CHECK_TRUE(!isValidToken("0123456789abcdef\n"));

    const std::string maximum(128, 'a');                // exactly 128 characters
    CHECK_TRUE(isValidToken(maximum));
    CHECK_TRUE(!isValidToken(maximum + "a"));           // 129 characters
}

TEST(token_validation_rejects_the_public_examples) {
    CHECK_TRUE(!isValidToken("change-this-token-0123456789"));
    CHECK_TRUE(!isValidToken("a-long-random-token"));
}

TEST(discovery_payload_escapes_the_nickname) {
    auto snapshot = makeSnapshot();
    snapshot.users[0].nickname = "Lu\"is\\";
    const auto payload = buildDiscovery(snapshot, makeConfig());
    json::Value root;
    CHECK_TRUE(json::parse(payload, root));
    const json::Value* components = root.get("cmps");
    CHECK_TRUE(components != nullptr);
    if(components == nullptr) return;
    const json::Value* used = components->get("u_1234_5678_used");
    CHECK_TRUE(used != nullptr);
    if(used == nullptr) return;
    CHECK_EQ(used->getString("name"), std::string("Lu\"is\\ used today"));
}

TEST(discovery_payload_exposes_the_extra_time_request) {
    const auto payload = buildDiscovery(makeSnapshot(), makeConfig());
    json::Value root;
    CHECK_TRUE(json::parse(payload, root));
    const json::Value* components = root.get("cmps");
    CHECK_TRUE(components != nullptr);
    if(components == nullptr) return;

    const json::Value* request = components->get("extra_time_request");
    CHECK_TRUE(request != nullptr);
    if(request == nullptr) return;

    CHECK_EQ(request->getString("p"), std::string("binary_sensor"));
    CHECK_EQ(request->getString("name"), std::string("Extra time requested"));
    CHECK_EQ(request->getString("uniq_id"), std::string("pctrl_extra_time_request"));
    CHECK_EQ(request->getString("default_entity_id"), std::string("binary_sensor.pctrl_extra_time_request"));
    CHECK_EQ(request->getString("stat_t"), std::string("pctrl/state/extra_time_request"));
    CHECK_EQ(request->getString("json_attr_t"), std::string("pctrl/state/extra_time_request/attributes"));
    CHECK_EQ(request->getString("pl_on"), std::string("ON"));
    CHECK_EQ(request->getString("pl_off"), std::string("OFF"));
    CHECK_EQ(request->getString("icon"), std::string("mdi:timer-alert"));

    // The dismiss button is writable and only carries the token
    const json::Value* dismiss = components->get("extra_time_dismiss");
    CHECK_TRUE(dismiss != nullptr);
    if(dismiss == nullptr) return;
    CHECK_EQ(dismiss->getString("p"), std::string("button"));
    CHECK_EQ(dismiss->getString("name"), std::string("Dismiss extra time request"));
    CHECK_EQ(dismiss->getString("uniq_id"), std::string("pctrl_extra_time_dismiss"));
    CHECK_EQ(dismiss->getString("default_entity_id"), std::string("button.pctrl_extra_time_dismiss"));
    CHECK_EQ(dismiss->getString("cmd_t"), std::string("pctrl/cmd/extra_time/dismiss"));
    CHECK_EQ(dismiss->getString("pl_prs"), std::string("{\"token\":\"secret-token-1234\"}"));
    CHECK_EQ(dismiss->getString("icon"), std::string("mdi:timer-off-outline"));
}

TEST(discovery_payload_exposes_the_bonus_buttons) {
    const auto payload = buildDiscovery(makeSnapshot(), makeConfig());
    json::Value root;
    CHECK_TRUE(json::parse(payload, root));
    const json::Value* components = root.get("cmps");
    CHECK_TRUE(components != nullptr);
    if(components == nullptr) return;

    const json::Value* add15 = components->get("u_1234_5678_bonus_add");
    const json::Value* add30 = components->get("u_1234_5678_bonus_add_30");
    const json::Value* add60 = components->get("u_1234_5678_bonus_add_60");
    CHECK_TRUE(add15 != nullptr);
    CHECK_TRUE(add30 != nullptr);
    CHECK_TRUE(add60 != nullptr);
    if(add15 == nullptr || add30 == nullptr || add60 == nullptr) return;

    CHECK_EQ(add15->getString("name"), std::string("Luis add 15 minutes"));
    CHECK_EQ(add30->getString("name"), std::string("Luis add 30 minutes"));
    CHECK_EQ(add60->getString("name"), std::string("Luis add 60 minutes"));
    CHECK_EQ(add15->getString("pl_prs"), std::string("{\"token\":\"secret-token-1234\",\"value\":15}"));
    CHECK_EQ(add30->getString("pl_prs"), std::string("{\"token\":\"secret-token-1234\",\"value\":30}"));
    CHECK_EQ(add60->getString("pl_prs"), std::string("{\"token\":\"secret-token-1234\",\"value\":60}"));
    CHECK_EQ(add30->getString("cmd_t"), std::string("pctrl/cmd/1234:5678/bonus"));
    CHECK_EQ(add30->getString("default_entity_id"), std::string("button.pctrl_1234_5678_bonus_add_30"));
    CHECK_EQ(add60->getString("default_entity_id"), std::string("button.pctrl_1234_5678_bonus_add_60"));
}

TEST(state_topics_and_values) {
    const auto messages = buildStates(makeSnapshot(), makeConfig());
    const auto* remaining = findState(messages, "pctrl/state/1234:5678/remaining");
    const auto* limit = findState(messages, "pctrl/state/1234:5678/limit");
    const auto* used = findState(messages, "pctrl/state/1234:5678/used");
    const auto* bonus = findState(messages, "pctrl/state/1234:5678/bonus");
    const auto* bedtime = findState(messages, "pctrl/state/1234:5678/bedtime");

    CHECK_TRUE(remaining != nullptr);
    CHECK_TRUE(limit != nullptr);
    CHECK_TRUE(used != nullptr);
    CHECK_TRUE(bonus != nullptr);
    CHECK_TRUE(bedtime != nullptr);
    if(remaining == nullptr || limit == nullptr || used == nullptr || bonus == nullptr || bedtime == nullptr) return;

    CHECK_EQ(*limit, std::string("120"));
    CHECK_EQ(*used, std::string("30"));
    CHECK_EQ(*bonus, std::string("15"));
    CHECK_EQ(*remaining, std::string("105")); // 120 + 15 - 30
    CHECK_EQ(*bedtime, std::string("21:30:00"));
}

TEST(state_remaining_never_negative) {
    auto snapshot = makeSnapshot();
    snapshot.users[0].usedMinutes = 500;
    const auto messages = buildStates(snapshot, makeConfig());
    const auto* remaining = findState(messages, "pctrl/state/1234:5678/remaining");
    CHECK_TRUE(remaining != nullptr);
    if(remaining == nullptr) return;
    CHECK_EQ(*remaining, std::string("0"));
}

TEST(state_running_game_is_none_when_idle) {
    auto snapshot = makeSnapshot();
    snapshot.runningTitle.clear();
    snapshot.currentUser.clear();
    const auto messages = buildStates(snapshot, makeConfig());
    const auto* game = findState(messages, "pctrl/state/running_game");
    const auto* user = findState(messages, "pctrl/state/current_user");
    CHECK_TRUE(game != nullptr);
    CHECK_TRUE(user != nullptr);
    if(game == nullptr || user == nullptr) return;
    CHECK_EQ(*game, std::string("none"));
    CHECK_EQ(*user, std::string("none"));
}

TEST(state_extra_time_request_is_on_with_attributes) {
    auto snapshot = makeSnapshot();
    snapshot.extraTimeRequest.pending = true;
    snapshot.extraTimeRequest.uid = "1234:5678";
    snapshot.extraTimeRequest.nickname = "Luis";
    snapshot.extraTimeRequest.pendingMinutes = 5;
    snapshot.extraTimeRequest.remainingMinutes = 105;

    const auto messages = buildStates(snapshot, makeConfig());
    const auto* state = findState(messages, "pctrl/state/extra_time_request");
    const auto* attributes = findState(messages, "pctrl/state/extra_time_request/attributes");
    CHECK_TRUE(state != nullptr);
    CHECK_TRUE(attributes != nullptr);
    if(state == nullptr || attributes == nullptr) return;
    CHECK_EQ(*state, std::string("ON"));

    json::Value root;
    CHECK_TRUE(json::parse(*attributes, root));
    CHECK_TRUE(root.isObject());
    CHECK_EQ(root.getString("uid"), std::string("1234:5678"));
    CHECK_EQ(root.getString("nickname"), std::string("Luis"));
    CHECK_EQ(root.getInt("pending_minutes"), 5);
    CHECK_EQ(root.getInt("remaining_minutes"), 105);
}

TEST(state_extra_time_request_is_off_without_a_request) {
    const auto messages = buildStates(makeSnapshot(), makeConfig());
    const auto* state = findState(messages, "pctrl/state/extra_time_request");
    const auto* attributes = findState(messages, "pctrl/state/extra_time_request/attributes");
    CHECK_TRUE(state != nullptr);
    CHECK_TRUE(attributes != nullptr);
    if(state == nullptr || attributes == nullptr) return;
    CHECK_EQ(*state, std::string("OFF"));
    CHECK_EQ(*attributes, std::string("{}"));

    // The testable helper returns the same empty object.
    CHECK_EQ(buildExtraTimeRequestAttributes(ExtraTimeRequestSnapshot{}), std::string("{}"));
}

TEST(decode_topic_daily_limit) {
    const auto command = decodeTopic("pctrl/cmd/1234:5678/limit", makeConfig());
    CHECK_TRUE(command.kind == CommandKind::DailyLimit);
    CHECK_EQ(command.uid, std::string("1234:5678"));
}

TEST(decode_topic_all_kinds) {
    CHECK_TRUE(decodeTopic("pctrl/cmd/1234:5678/bedtime", makeConfig()).kind == CommandKind::Bedtime);
    CHECK_TRUE(decodeTopic("pctrl/cmd/1234:5678/start", makeConfig()).kind == CommandKind::GameStart);
    CHECK_TRUE(decodeTopic("pctrl/cmd/1234:5678/bonus", makeConfig()).kind == CommandKind::Bonus);
    CHECK_TRUE(decodeTopic("pctrl/cmd/enabled", makeConfig()).kind == CommandKind::Enabled);
}

TEST(decode_topic_rejects_unknown_topics) {
    CHECK_TRUE(decodeTopic("pctrl/cmd/1234:5678/unknown", makeConfig()).kind == CommandKind::None);
    CHECK_TRUE(decodeTopic("pctrl/cmd/", makeConfig()).kind == CommandKind::None);
    CHECK_TRUE(decodeTopic("other/cmd/1234:5678/limit", makeConfig()).kind == CommandKind::None);
    CHECK_TRUE(decodeTopic("pctrl/state/enabled", makeConfig()).kind == CommandKind::None);
}

TEST(decode_topic_extra_time_dismiss_is_global) {
    const auto command = decodeTopic("pctrl/cmd/extra_time/dismiss", makeConfig());
    CHECK_TRUE(command.kind == CommandKind::DismissExtraTime);
    CHECK_TRUE(command.uid.empty());

    // The global command never accepts a user segment.
    CHECK_TRUE(decodeTopic("pctrl/cmd/1234:5678/extra_time/dismiss", makeConfig()).kind == CommandKind::None);
    CHECK_TRUE(decodeTopic("pctrl/cmd/extra_time/dismiss/1234:5678", makeConfig()).kind == CommandKind::None);
    CHECK_TRUE(decodeTopic("pctrl/cmd/extra_time/other", makeConfig()).kind == CommandKind::None);
}

TEST(decode_payload_extra_time_dismiss_requires_only_the_token) {
    auto config = makeConfig();

    auto command = decodeTopic("pctrl/cmd/extra_time/dismiss", config);
    CHECK_TRUE(decodePayload(command, "{\"token\":\"secret-token-1234\"}", config));
    CHECK_TRUE(command.authorized);
    CHECK_TRUE(command.kind == CommandKind::DismissExtraTime);

    command = decodeTopic("pctrl/cmd/extra_time/dismiss", config);
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"nope\"}", config));
    CHECK_EQ(command.error, std::string("invalid token"));

    command = decodeTopic("pctrl/cmd/extra_time/dismiss", config);
    CHECK_TRUE(!decodePayload(command, "{}", config));
    CHECK_EQ(command.error, std::string("invalid token"));

    // An unexpected value is rejected: the dismiss action carries none.
    command = decodeTopic("pctrl/cmd/extra_time/dismiss", config);
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":15}", config));
    CHECK_EQ(command.error, std::string("unexpected value"));
    CHECK_TRUE(!command.authorized);
}

TEST(decode_payload_accepts_the_configured_token) {
    auto command = decodeTopic("pctrl/cmd/1234:5678/limit", makeConfig());
    CHECK_TRUE(decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":90}", makeConfig()));
    CHECK_TRUE(command.authorized);
    CHECK_EQ(command.value, 90);
}

TEST(decode_payload_rejects_a_wrong_token) {
    auto command = decodeTopic("pctrl/cmd/1234:5678/limit", makeConfig());
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"nope\",\"value\":90}", makeConfig()));
    CHECK_TRUE(!command.authorized);
    CHECK_EQ(command.error, std::string("invalid token"));
}

TEST(decode_payload_rejects_a_missing_token) {
    auto command = decodeTopic("pctrl/cmd/1234:5678/limit", makeConfig());
    CHECK_TRUE(!decodePayload(command, "{\"value\":90}", makeConfig()));
    CHECK_TRUE(!command.authorized);
}

TEST(decode_payload_rejects_an_empty_configured_token) {
    auto config = makeConfig();
    config.token.clear();
    auto command = decodeTopic("pctrl/cmd/1234:5678/limit", config);
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"\",\"value\":90}", config));
    CHECK_TRUE(!command.authorized);
}

TEST(decode_payload_limit_accepts_a_float_rendered_by_home_assistant) {
    auto command = decodeTopic("pctrl/cmd/1234:5678/limit", makeConfig());
    CHECK_TRUE(decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":75.0}", makeConfig()));
    CHECK_EQ(command.value, 75);
}

TEST(decode_payload_limit_range_is_enforced) {
    auto config = makeConfig();
    auto command = decodeTopic("pctrl/cmd/1234:5678/limit", config);
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":1441}", config));
    CHECK_EQ(command.error, std::string("limit out of range"));

    command = decodeTopic("pctrl/cmd/1234:5678/limit", config);
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":-5}", config));

    command = decodeTopic("pctrl/cmd/1234:5678/limit", config);
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":\"1441\"}", config));
    CHECK_EQ(command.error, std::string("limit out of range"));
}

TEST(decode_payload_limit_rejects_non_numeric_strings) {
    auto config = makeConfig();

    // A string that is not a complete decimal integer must not become 0
    // (which would block the user).
    for(const char* value : {"abc", "90abc", "90 ", " 90", "9.0", "+90", "-0", "-5", "0x10", "90min", ""}) {
        auto command = decodeTopic("pctrl/cmd/1234:5678/limit", config);
        const std::string payload = std::string("{\"token\":\"secret-token-1234\",\"value\":\"") + value + "\"}";
        CHECK_TRUE(!decodePayload(command, payload, config));
        CHECK_EQ(command.error, std::string("invalid value"));
        CHECK_TRUE(!command.authorized);
    }

    // A JSON number must be integral to be accepted
    auto command = decodeTopic("pctrl/cmd/1234:5678/limit", config);
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":75.5}", config));
    CHECK_EQ(command.error, std::string("invalid value"));
}

TEST(decode_payload_bonus_rejects_non_numeric_strings) {
    auto config = makeConfig();
    auto command = decodeTopic("pctrl/cmd/1234:5678/bonus", config);
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":\"abc\"}", config));
    CHECK_EQ(command.error, std::string("invalid value"));

    command = decodeTopic("pctrl/cmd/1234:5678/bonus", config);
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":\"15abc\"}", config));
    CHECK_EQ(command.error, std::string("invalid value"));
}

TEST(decode_payload_bonus_defaults_to_fifteen_minutes) {
    auto command = decodeTopic("pctrl/cmd/1234:5678/bonus", makeConfig());
    CHECK_TRUE(decodePayload(command, "{\"token\":\"secret-token-1234\"}", makeConfig()));
    CHECK_EQ(command.value, 15);
}

TEST(decode_payload_bonus_rejects_an_absurd_value) {
    auto command = decodeTopic("pctrl/cmd/1234:5678/bonus", makeConfig());
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":5000}", makeConfig()));
}

TEST(decode_payload_time_accepts_seconds_and_minutes) {
    auto config = makeConfig();

    auto command = decodeTopic("pctrl/cmd/1234:5678/bedtime", config);
    CHECK_TRUE(decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":\"21:30:00\"}", config));
    CHECK_EQ(command.value, 21 * 60 + 30);

    command = decodeTopic("pctrl/cmd/1234:5678/start", config);
    CHECK_TRUE(decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":\"07:05\"}", config));
    CHECK_EQ(command.value, 7 * 60 + 5);
}

TEST(decode_payload_time_rejects_invalid_values) {
    auto command = decodeTopic("pctrl/cmd/1234:5678/bedtime", makeConfig());
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":\"24:00:00\"}", makeConfig()));
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":\"9pm\"}", makeConfig()));
    CHECK_TRUE(!decodePayload(command, "{\"token\":\"secret-token-1234\",\"value\":90}", makeConfig()));

    // Strict field/trailing validation: no partial conversion
    for(const char* value : {"21:30:00x", "21:30 ", " 21:30", "7:05", "21:5", "21:30:0", "21-30", "aa:bb"}) {
        auto cmd = decodeTopic("pctrl/cmd/1234:5678/bedtime", makeConfig());
        const std::string payload = std::string("{\"token\":\"secret-token-1234\",\"value\":\"") + value + "\"}";
        CHECK_TRUE(!decodePayload(cmd, payload, makeConfig()));
        CHECK_EQ(cmd.error, std::string("invalid time"));
    }
}

TEST(decode_payload_enabled_accepts_the_documented_forms) {
    auto config = makeConfig();

    const auto check = [&config](const std::string& value, int expected) {
        auto command = decodeTopic("pctrl/cmd/enabled", config);
        const std::string payload = "{\"token\":\"secret-token-1234\",\"value\":" + value + "}";
        CHECK_TRUE(decodePayload(command, payload, config));
        CHECK_EQ(command.value, expected);
        CHECK_TRUE(command.authorized);
    };

    check("1", 1);
    check("0", 0);
    check("1.0", 1);
    check("true", 1);
    check("false", 0);
    check("\"1\"", 1);
    check("\"0\"", 0);
    check("\"true\"", 1);
    check("\"false\"", 0);
    check("\"ON\"", 1);
    check("\"OFF\"", 0);
}

TEST(decode_payload_enabled_rejects_unknown_values) {
    auto config = makeConfig();

    // An invalid value must not silently disable the parental control.
    for(const char* value : {"2", "-1", "0.5", "\"abc\"", "\"2\"", "\"TRUE\"", "\"on\"", "\"OFF \"", "null", "[]"}) {
        auto command = decodeTopic("pctrl/cmd/enabled", config);
        const std::string payload = std::string("{\"token\":\"secret-token-1234\",\"value\":") + value + "}";
        CHECK_TRUE(!decodePayload(command, payload, config));
        CHECK_EQ(command.error, std::string("invalid value"));
        CHECK_TRUE(!command.authorized);
    }
}

TEST(decode_payload_rejects_malformed_json) {
    auto command = decodeTopic("pctrl/cmd/1234:5678/limit", makeConfig());
    CHECK_TRUE(!decodePayload(command, "{not json", makeConfig()));
    CHECK_EQ(command.error, std::string("invalid payload"));
}

TEST(decode_payload_rejects_oversized_payloads) {
    auto config = makeConfig();

    // A compact array would allocate one value per element before the token
    // check: it must be rejected by the size limit.
    auto command = decodeTopic("pctrl/cmd/1234:5678/limit", config);
    std::string payload = "[";
    for (int i = 0; i < 500; ++i) {
        payload += "0,";
    }
    payload += "0]";
    CHECK_TRUE(!decodePayload(command, payload, config));
    CHECK_EQ(command.error, std::string("payload too large"));

    // A small document that is not an object is rejected before being expanded
    command = decodeTopic("pctrl/cmd/1234:5678/limit", config);
    CHECK_TRUE(!decodePayload(command, "[1,2,3]", config));
    CHECK_EQ(command.error, std::string("invalid payload"));

    // Surrounding whitespace is allowed around a valid command
    command = decodeTopic("pctrl/cmd/1234:5678/limit", config);
    CHECK_TRUE(decodePayload(command, " {\"token\":\"secret-token-1234\",\"value\":90}\n", config));
}

int main() {
    return ::tf::runAll();
}
