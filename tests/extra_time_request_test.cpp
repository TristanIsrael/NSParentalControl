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

// Host tests for the in-memory extra time request store.

#include "test_framework.h"
#include "extra_time_request.h"

using namespace alefbet::pctrl::extra_time;

TEST(request_is_accepted_when_the_store_is_empty) {
    reset();

    CHECK_TRUE(request("1234:5678", 1000) == RequestResult::Accepted);

    const auto stored = pending(1000);
    CHECK_TRUE(stored.has_value());
    if(!stored.has_value()) return;
    CHECK_EQ(stored->uid, std::string("1234:5678"));
    CHECK_EQ(stored->requestedAt, std::uint64_t(1000));
}

TEST(a_second_request_is_refused_while_one_is_pending) {
    reset();

    CHECK_TRUE(request("1234:5678", 1000) == RequestResult::Accepted);
    CHECK_TRUE(request("1234:5678", 1010) == RequestResult::Pending);
    CHECK_TRUE(request("9999:0000", 1020) == RequestResult::Pending);

    // The first request is preserved, including its age.
    const auto stored = pending(1030);
    CHECK_TRUE(stored.has_value());
    if(!stored.has_value()) return;
    CHECK_EQ(stored->uid, std::string("1234:5678"));
    CHECK_EQ(stored->requestedAt, std::uint64_t(1000));
}

TEST(a_request_expires_after_thirty_minutes) {
    reset();

    CHECK_TRUE(request("1234:5678", 0) == RequestResult::Accepted);

    // One second before the timeout the request is still pending.
    CHECK_TRUE(pending(kRequestTimeoutSeconds - 1).has_value());

    // At the timeout it is dropped.
    CHECK_TRUE(!pending(kRequestTimeoutSeconds).has_value());
    CHECK_TRUE(!pending(kRequestTimeoutSeconds + 3600).has_value());
    CHECK_EQ(pendingMinutes(kRequestTimeoutSeconds), std::uint16_t(0));
}

TEST(an_expired_request_does_not_block_the_next_one) {
    reset();

    CHECK_TRUE(request("1234:5678", 100) == RequestResult::Accepted);
    CHECK_TRUE(!pending(100 + kRequestTimeoutSeconds).has_value());

    // No cooldown: a new request is accepted immediately after the expiry.
    CHECK_TRUE(request("1234:5678", 100 + kRequestTimeoutSeconds) == RequestResult::Accepted);
    CHECK_TRUE(pending(100 + kRequestTimeoutSeconds).has_value());
}

TEST(clear_only_removes_the_matching_user) {
    reset();

    CHECK_TRUE(request("1234:5678", 500) == RequestResult::Accepted);

    CHECK_TRUE(!clear("9999:0000"));
    CHECK_TRUE(pending(500).has_value());

    CHECK_TRUE(clear("1234:5678"));
    CHECK_TRUE(!pending(500).has_value());

    // Clearing twice is harmless.
    CHECK_TRUE(!clear("1234:5678"));
}

TEST(clear_all_removes_any_request) {
    reset();

    CHECK_TRUE(request("1234:5678", 500) == RequestResult::Accepted);
    clearAll();
    CHECK_TRUE(!pending(500).has_value());

    // A new request is accepted after a clear all.
    CHECK_TRUE(request("9999:0000", 600) == RequestResult::Accepted);
    const auto stored = pending(600);
    CHECK_TRUE(stored.has_value());
    if(!stored.has_value()) return;
    CHECK_EQ(stored->uid, std::string("9999:0000"));
}

TEST(pending_minutes_reports_the_age_of_the_request) {
    reset();

    CHECK_EQ(pendingMinutes(0), std::uint16_t(0));

    CHECK_TRUE(request("1234:5678", 0) == RequestResult::Accepted);
    CHECK_EQ(pendingMinutes(0), std::uint16_t(0));
    CHECK_EQ(pendingMinutes(59), std::uint16_t(0));
    CHECK_EQ(pendingMinutes(60), std::uint16_t(1));
    CHECK_EQ(pendingMinutes(125), std::uint16_t(2));
    CHECK_EQ(pendingMinutes(29 * 60 + 59), std::uint16_t(29));

    // A non-monotonic time never reports a negative age.
    CHECK_EQ(pendingMinutes(0), std::uint16_t(0));
}

TEST(reset_clears_the_store) {
    reset();

    CHECK_TRUE(request("1234:5678", 500) == RequestResult::Accepted);
    reset();
    CHECK_TRUE(!pending(500).has_value());
}

int main() {
    return tf::runAll();
}
