# Test Plan — Playtime Window (v2.2)

Complete test plan for the playtime window feature (earliest allowed play time + bed time) and regression of the existing limit features.

The reference for the expected behavior is [`docs/playtime-window.md`](playtime-window.md).

## 1. Scope

**In scope (new feature):**
- Play start time ("Allow games from") per user
- Bed time ("Stop games after") per user
- Window enforcement in the sysmodule monitor, including windows crossing midnight
- Time tamper protection
- Overlay setup panel ("Playtime window" section) and main menu display
- Persistence in `settings.bin`

**Out of scope:**
- Blacklist, notifications content, history statistics (regression only)

## 2. Test environment

| Item | Requirement |
|---|---|
| Console | Nintendo Switch running Atmosphère (tested: 20.3.0 / 1.9.4) |
| Build | Sysmodule + overlay built from `feature-playtime-window` (v2.2.0) |
| Profiles | 2 user profiles: **User A** (limited) and **User B** (reference, no limits) |
| Game | Any game with a fast load (used for all "game running" preconditions) |
| Access | SD card readable (USB/MTP) to inspect `settings.bin` and `sysmodule.log` |

**Unit tests (host):** the pure logic — play window rule, tamper-protected time, the block/notify decision (`evaluatePlayRules`), the notification cadence (`shouldSendNotification`), per-user serialization — the IPC command contract, and the translation module (English/French strings, `%s` substitution, duration formatting, host fallback of the language detection) are covered by a host unit test suite that does not require the Switch: `make -C tests` (see section 6).

**Setup steps:**
1. Install the v2.2.0 sysmodule (`exefs.nsp` → `/atmosphere/contents/4200000000003103`) and the overlay (`parental_control.ovl` → `/switch/.overlays/`).
2. Reboot. Open the overlay → Admin (default PIN `A A A A`) → `Log level` = `DEBUG`.
3. For each test, reset User A's settings by setting: Daily = `0h 0mn` if "no daily limit" is not possible, otherwise use a high value (e.g. `12h 0mn`), and the window bounds as specified by the test.
4. The monitor loop runs every minute: **any behavior change takes effect within ~1 minute** after a precondition is met. Wait 2 minutes before concluding a failure. A game launched while the user is not allowed to play is detected within ~5 seconds, the block is confirmed ~10 seconds later, then the 60-second countdown starts.

**Verification means:**
- **Blocking**: the timeout screen is shown and the game is closed (working mode = `Blocking`).
- **Logs**: `/config/parental_control/sysmodule.log`, key lines:
  - `[Monitor] Current time HH:MM is outside the play window (HH:MM to HH:MM) for user NAME`
  - `[Monitor] Timeout for the user NAME`
  - `[Helpers] System time jump detected: ±N minutes, adjusting offset to N`
- **Settings**: `/config/parental_control/settings.bin` (keys `game_start_users`, `bedtime_users`, format `uid=minutes;...`).
- **Overlay**: main menu and setup panel contents.

Test result codes: **PASS / FAIL / BLOCKED / NEEDS-CONFIRMATION**.

## 3. Test cases

### A. Window start bound ("Allow games from")

| ID | Precondition (User A) | Steps | Expected |
|---|---|---|---|
| A1 | Start = 12:00, End = 0, no daily limit | Start a game at 11:50 | Game blocked (timeout screen). Log: "outside the play window" |
| A2 | Same | Start the same game at 12:05 | Game allowed, no block for 2 minutes. No "outside the play window" log line |
| A3 | Start = 0, End = 0 | Start a game at any time | Game allowed (no window restriction) |
| A4 | Start = 0, End = 0, no daily limit | Check `settings.bin` | `game_start_users` contains `uid=0` for User A (disabled) |
| A5 | Start = 12:00 | Start game at 11:50 (blocked), then wait until 12:01 | Block lifts: no new timeout screen within 2 minutes after 12:01 |

### B. Window end bound ("Stop games after")

| ID | Precondition (User A) | Steps | Expected |
|---|---|---|---|
| B1 | Start = 0, End = 22:00 | Start a game at 21:50 | Game blocked. Log: "outside the play window" |
| B2 | Same | Start the game at 21:55 | Game allowed for 2 minutes |
| B3 | Start = 0, End = 22:00, game running at 21:55 (allowed) | Change system time so the adjusted time passes 22:00 **without** a jump (normal flow) or re-test next day | Blocked after 22:00 |
| B4 | End = 0 | Start a game at 23:00 | Game allowed (end bound disabled) |

### C. Full window configurations

| ID | Precondition (User A) | Steps | Expected |
|---|---|---|---|
| C1 | Start = 08:00, End = 20:00 | Start a game at 07:00 / 09:00 / 19:00 / 21:00 | Blocked / allowed / allowed / blocked |
| C2 | Start = 20:00, End = 08:00 (crosses midnight) | Start a game at 21:00, 23:30, 00:30, 07:00, 12:00 | allowed / allowed / allowed / blocked / blocked |
| C3 | Start = 08:00, End = 08:00 (empty window) | Start a game at any time | Blocked all day |
| C4 | Start = 23:59, End = 00:01 (14-minute night window) | Start a game at 23:59 / 00:00 / 00:01 / 00:30 | allowed / allowed / blocked / blocked |
| C5 | Start = 0, End = 12:00 | Start a game at 00:30 / 11:59 / 12:00 | allowed / allowed / blocked |
| C6 | Start = 12:00, End = 0 | Start a game at 11:59 / 12:00 / 23:59 | blocked / allowed / allowed |

### D. Interaction with the daily limit

| ID | Precondition (User A) | Steps | Expected |
|---|---|---|---|
| D1 | Daily = 30 mn, window 00:00–24:00 (or unset), usage = 0 | Start a game, wait 31 minutes | Blocked (daily limit used up) |
| D2 | Daily = 30 mn, window Start = 22:00, End = 08:00 | Start a game at 14:00 | Blocked **because of the window**, not the daily limit. Log shows the window line, not just "Timeout" |
| D3 | Daily = 30 mn, window open at 14:00 | Start a game at 14:00 | Allowed until 30 minutes of usage are reached, then blocked |
| D4 | Daily = 30 mn, window closed (e.g. Start = 20:00), usage = 0 | Start a game at 14:00, confirm block, close the game | Usage history must **not** show 30 mn of usage for the blocked session. **NEEDS-CONFIRMATION**: `addToHistory` is called before the rule check — confirm with the maintainer whether play time consumed while blocked should count toward the daily limit |
| D5 | Daily = 10 mn, window open | Start a game, wait until blocked, then wait for the window to close | Block stays active (OR of the two conditions) |

### E. Clock tamper protection

| ID | Precondition (User A) | Steps | Expected |
|---|---|---|---|
| E1 | Window Start = 08:00, End = 20:00, game running at 09:00 (allowed) | Set the system clock to 22:00 (jump +3h) | Block is **not** lifted by the jump: game blocked within 1–2 minutes. Log: `System time jump detected: +180 minutes`. The offset compensates, so the adjusted time stays near 09:00 |
| E2 | Game running at 19:00 (allowed), window End = 20:00 | Set the system clock back to 10:00 (jump −9h) | No unblock: the game keeps running as allowed (adjusted time ≈ 19:00). Log: `System time jump detected: −540 minutes` |
| E3 | Game blocked at 07:00 (window Start = 08:00) | Set the system clock forward by 3 hours (attempt to "wait for" the window) | Still blocked: adjusted time ≈ 07:00 |
| E4 | Any test above | After the jump, read the log | Exactly one `System time jump detected` line per detected jump, with the correct sign and magnitude |
| E5 | Window Start = 08:00 | Reboot the console at 09:00 (offset state reset), start a game | Allowed: `lastTime`/offset state is reset on start, the real time is used again |
| E6 | Window End = 22:00, game allowed | Put the console to sleep for 30 minutes or more, wake it up | No `System time jump detected` line; the window decisions use the real time |
| E7 | Any configuration | Let the sysmodule run across midnight | No `System time jump detected: -1439 minutes` line at midnight |
| E8 | User A's daily limit used up, User B has time left | Launch a game that asks for the user after its launch, choose User B | No countdown, or the countdown is cancelled (`timeout cancelled` in the log); User B keeps playing |
| E9 | Game X blocked for User A, User A played last | Launch X (a game that asks for the user after its launch), wait more than 30 seconds on "Who is playing?", then choose User B | No "This game is not allowed" warning and no countdown during the loading screens nor while the user is being selected; User B keeps playing |

### F. Per-user isolation

| ID | Precondition | Steps | Expected |
|---|---|---|---|
| F1 | User A: window Start = 08:00, End = 20:00. User B: no settings at all | Start the same game at 22:00 with User A, then with User B | User A blocked, User B allowed |
| F2 | Same | Switch to User B at 22:00 with the game already running | Block released within 1–2 minutes (no timeout screen for User B) |
| F3 | User A: Daily = 10 mn, window unset. User B: Daily = 120 mn | Both play the same game the same day | Each user is limited independently (10 mn vs 120 mn) |
| F4 | After F1–F3 | Check `settings.bin` | `game_start_users` contains only User A's entry, never User B's (or `uid=0` for B if B was explicitly set) |

### G. Overlay UI

| ID | Steps | Expected |
|---|---|---|
| G1 | Admin → Set limits → select User A → open the panel | Two sections: "Play limits" (Daily) and "Playtime window" (Allow games from / Stop games after) |
| G2 | Navigate with ← / → across all six fields (daily h/mn, start h/mn, end h/mn) | Selection cycles Daily-h → Daily-mn → Start-h → Start-mn → End-h → End-mn → Daily-h, and the reverse with ← |
| G3 | Increase/decrease hours and minutes at the boundaries (23→24, −1 at 0, 59→60) | Hours wrap 0–23, minutes wrap 0–59 (valueRanged cycling) |
| G4 | Set Start = 13:37, End = 22:05, press B to exit, reopen the panel | Values are reloaded as 13:37 / 22:05 (round-trip through IPC + settings.bin) |
| G5 | With a game running and User A selected in the main menu, set Start = 10:00 (future time) | Main menu shows `Play from: 10:00` and `Bedtime: HH:MM` (only when the value is > 0) |
| G6 | Set Start = 0:00, End = 0:00 | Main menu shows neither `Play from:` nor `Bedtime:` line |
| G7 | Set a time to 0:00 for one bound only | The "Set time to 0h 0mn to disable." hint remains accurate; only the non-zero bound is shown in the main menu |
| G8 | Change the window while a game is running (e.g. set End to the current time) | New bound applies within 1–2 minutes (monitor reads settings every loop) |

### H. Persistence and migration

| ID | Steps | Expected |
|---|---|---|
| H1 | Set User A: Start = 09:00, End = 21:00, reboot the console | After reboot, the setup panel and `settings.bin` still hold 09:00 / 21:00 |
| H2 | Start a game 10 minutes before reboot (inside the window), reboot, restart the game | The adjusted-time state is reset (E5): behavior follows the real clock |
| H3 | Copy a `settings.bin` produced by v2.1 (no `game_start_users` key) to the console and reboot | Loads without error. Window disabled for all users. No crash, no data loss in the existing keys |
| H4 | After H3, set a window for User A and reboot | `game_start_users` created with the `uid=minutes` format, other keys intact |
| H5 | Change any setting (2.6.1+), then list `/config/parental_control/` | `settings.bin` and `settings.bin.bak` exist; no `settings.bin.tmp` is left |
| H6 | Console off: delete `settings.bin` (keep `settings.bin.bak`), boot | Log `Settings recovered from /config/parental_control/settings.bin.bak`; the PIN and the limits of the previous save are back; `settings.bin` is recreated |
| H7 | Console off: replace `settings.bin` with a 0-byte or truncated file, rename a valid copy to `settings.bin.tmp`, boot | The settings are recovered from `settings.bin.tmp` (log line), saved as `settings.bin`, and the temporary file is gone after the next save |

### I. Regression (existing features)

| ID | Steps | Expected |
|---|---|---|
| R1 | No window set (both bounds 0:00), Daily = 30 mn | Behavior identical to v2.1: block after 30 mn of usage, notifications every 15 mn and every minute during the last 5 mn (with Ultrahand) |
| R2 | Enable/disable the parental control from the admin menu | Monitoring stops/resumes; no block when disabled |
| R3 | Usage history after a session | Session recorded with correct date, title and duration |
| R4 | Admin PIN: wrong PIN rejected, correct PIN accepted | No change |
| R5 | Main menu without a game running | Shows "No user / app started", warnings still displayed on top |
| R6 | Working mode / log level / show-remaining-time settings | No change, values persist |

### J. Blocked games

| ID | Steps | Expected |
|---|---|---|
| J1 | Admin → `Blocked games` → User A | Every installed game is listed by name, sorted, with its current state (`Blocked` / `Allowed`) |
| J2 | Block game X for User A, launch X with User A (time left, inside the window) | Notification "This game is not allowed" within ~15 s, then the countdown, then the game is closed. Log: `The title is blocked for the user` |
| J3 | Same game X launched with User B (X not blocked for B) | No block |
| J4 | Unblock X for User A, launch X with User A | No block |
| J5 | Block X for User A, reboot, reopen the panel | X is still `Blocked` for User A |

### K. Home Assistant bridge (2.5)

Setup used below: Mosquitto add-on, `bridge.json` with `enabled: true`,
`remote_management: false`, the broker IPv4 address, a Mosquitto login and a
token. See `docs/home-assistant.md`.

| ID | Steps | Expected |
|---|---|---|
| K1 | No `bridge.json` (fresh install) | The log has no `[Bridge]` error loop; the console works exactly as before; no MQTT connection |
| K2 | `enabled: true`, valid broker, console awake for 1 min | Broker log shows the client `switch-pctrl`; `pctrl/#` shows `online`, the discovery payload and the state topics (retained) |
| K3 | Open Home Assistant → Devices & services → MQTT | A `Parental Control` device exists with one set of entities per console user |
| K4 | Change `number.pctrl_<uid>_limit` with remote management `Blocked` | The value snaps back; the log shows `Remote management is disabled, command ignored` |
| K5 | Admin → `Remote settings` → `Allowed`, then change the limit in Home Assistant | The limit is applied on the console (Admin → `Set limits`), a notification appears, the log shows `Daily limit of <user> changed remotely: X -> Y` |
| K6 | Press `Add 15 minutes` for a user | The remaining time increases by 15 min; after a reboot the bonus is still there; the next day the bonus is 0 |
| K7 | Set the bed time / play start from Home Assistant | The playtime window is applied (a game launched outside it is stopped) |
| K8 | Toggle `switch.pctrl_enabled` from Home Assistant | The parental control is enabled/disabled on the console (Admin → `State`) |
| K9 | Put the console to sleep | Entities become `offline`; when it wakes up the bridge reconnects within ~5 s and the state is published again |
| K10 | Stop the broker for 10 min, then restart it | The console keeps enforcing the rules; the bridge retries every 5 s, logs the failure on the state change and then at most every 5 min; it reconnects and republishes the discovery and the state |
| K11 | Send a command with a wrong token | Rejected, log `Command rejected ... invalid token`, no setting changed |
| K12 | Add a new console user, wait one state interval | A new set of entities appears without restarting Home Assistant |
| K13 | Set a short/invalid token (or the `CHANGE_ME` example), restart the sysmodule | The log reports the invalid token once; only the sensors are discovered; no limit/time/bonus/switch entity; every command is rejected |
| K14 | Send `{"value":"abc"}` on a limit topic and on the enabled topic | Both are rejected with `invalid value`; the limit is not reset to 0 and the parental control state is unchanged. `{"value":"ON"}` / `{"value":"OFF"}` on the enabled topic are accepted |
| K15 | Send `{"value":"21:30:00x"}` on a bedtime topic | Rejected with `invalid time`; the bed time is unchanged |
| K16 | Remove a console user while the bridge is connected, wait one state interval | The user's entities disappear from Home Assistant (not only their state); log `Home Assistant discovery removal published` |
| K17 | Change `base_topic` in `bridge.json`, wait for the reconnect | The old availability topic becomes retained `offline`; the new topic becomes `online`; no stale `online` remains |
| K18 | Home Assistant older than 2026.5 | The `time` entities are absent; the sensors, limit and bonus button still work (see the requirement in `docs/home-assistant.md`) |

### L. Extra time requests (2.6)

Prerequisites: same `bridge.json` as section K with a valid token and
`remote_management: true`, a game running with User A, the overlay main menu
open (no PIN), Home Assistant connected.

| ID | Steps | Expected |
|---|---|---|
| L1 | Overlay → `Request extra time` | Notification `Extra time requested - waiting for a parent`; the entry shows `Waiting for approval`; `binary_sensor.pctrl_extra_time_request` becomes `on`; attributes contain User A's UID, nickname, `pending_minutes` 0 and the remaining minutes |
| L2 | Press `+15` for User A in Home Assistant | Bonus +15 min, remaining +15; the request becomes `off` with `{}` attributes; notification `Extra play time granted: 0h 15mn`; log `[Bridge] 15 bonus minutes granted remotely to ...` |
| L3 | Repeat L1 then press `+30`, then L1 and `+60` | Same as L2 with the matching duration; the three buttons keep their 15/30/60 payloads |
| L4 | Repeat L1 then press `Dismiss extra time request` | Request cleared, sensor `off`, notification `Extra time request dismissed`, no bonus added |
| L5 | Repeat L1, wait 31 minutes without answering | Sensor back to `off` and attributes `{}`; the overlay entry is clickable again; a new request is accepted immediately (no cooldown) |
| L6 | Request with User A, then (without answering) request again from the same or another user | The second request is refused (`Waiting for approval`, IPC result 1); only one request exists |
| L7 | Set `enabled: false` in `bridge.json` (or rename the file), open the overlay with a game running | The `Request extra time` entry is hidden; a direct IPC request returns result 3; no request is published |
| L8 | Admin → `Remote settings` → `Blocked`, open the overlay with a game running | The entry shows `Remote settings are blocked`; a direct IPC request returns result 4 |
| L9 | Request, then reboot the console and reopen the overlay | The request is gone (memory only); no `on` state after the bridge reconnects; the previously granted bonus is still there |
| L10 | Stop the broker, request extra time, then restart the broker | The request is kept in memory; the console keeps enforcing the rules; on reconnection the state topic/attributes are published and Home Assistant shows the request (if not expired) |
| L11 | Request extra time, put the console to sleep, press `+15` while it sleeps, wake it | The command is not queued (QoS 0): no bonus is applied; the request expires after 30 min |
| L12 | Set User A's bed time to the current time + 2 minutes, request and grant `+60` | The game is still closed at the bed time: the bonus only extends the daily limit, it does not move the playtime window |
| L13 | Disable the parental control from the admin menu with the bridge enabled, then reopen the overlay with a game running | The `Request extra time` entry is hidden and nothing is published; a direct IPC request returns result 5 |
| L14 | Use an invalid token, restart the sysmodule | The dismiss button is not discovered; a dismiss command is rejected with `invalid token`; the request sensor stays read-only |


## 4. Acceptance criteria

The feature is accepted when:

1. All tests of sections **A, B, C, E, F, G** are PASS.
2. All tests of sections **D, H, I** are PASS, except items marked **NEEDS-CONFIRMATION** which must have an explicit maintainer decision recorded (and the behavior documented in `docs/playtime-window.md` accordingly).
3. For the Home Assistant bridge, K1, K2, K3, K5, K6 and K10 are PASS; the others are PASS with a broker available.
4. For the extra time requests, L1, L2, L4, L5, L6 and L12 are PASS; the others are PASS with a broker and a console available.
5. No regression in section I.
6. `sysmodule.log` at DEBUG level shows consistent window/tamper lines for every blocked session (no missing log, no crash, no duplicated entries per minute).

## 5. Known limitations to keep in mind

- The monitor granularity is **1 minute**: boundary tests (e.g. exactly 20:00) have a ±1 minute tolerance.
- The adjusted-time offset accumulates across the sysmodule lifetime and is reset when the sysmodule restarts (reboot).
- While a game is blocked, it is **counted** in the daily usage (see D4, NEEDS-CONFIRMATION).
- The overlay never blocks by itself: a block can only be observed with the sysmodule loaded and enabled.

## 6. Host and toolchain tests (compiled tests)

In addition to the on-device cases of sections 3–5, the logic is covered by compiled tests:

| Suite | Build / run | Coverage |
|---|---|---|
| `tests/playtime_rules_test.cpp` | Host — `make -C tests` | Window check (incl. crossing midnight), tamper-protected time, the `evaluatePlayRules` block/notify decision, the `shouldSendNotification` cadence, per-user serialization |
| `tests/command_test.cpp` | Host — `make -C tests` | IPC command contract: command count, first/last ordinals, `commandToString` covers every enumerator |
| `tests/i18n_test.cpp` | Host — `make -C tests` | Translation module (sysmodule `i18n.{h,cpp}`): English/French strings, `%s` substitution, duration formatting in both languages, host fallback of `detectSystemLanguage()` |
| `tests/switch_only_test.cpp` | Toolchain only — `make -C tests switch` (needs devkitPro, not run on the host) | Checks the libnx base types (`u8`/`u16`/`u32`/`u64`/`s32`/`s64`) have the target ABI sizes, and that the pure logic + command contract also build and run under the real AArch64 toolchain |
| `tests/json_test.cpp` | Host — `make -C tests` | JSON writer/parser of the bridge: escaping, nested containers, unicode escapes incl. surrogate pairs, invalid/truncated input, depth and size limits |
| `tests/mqtt_packet_test.cpp` | Host — `make -C tests` | MQTT 3.1.1 codec: remaining-length varint, exact CONNECT bytes, PUBLISH/SUBSCRIBE/PUBACK, round-trips, incomplete vs malformed packets |
| `tests/bridge_payload_test.cpp` | Host — `make -C tests` | Discovery payload (valid JSON, one component per user, token template, escaped names), state topics, remaining time with bonus, command topic/payload decoding, token and range validation, extra time request sensor/attributes, global dismiss command and the +15/+30/+60 buttons |
| `tests/extra_time_request_test.cpp` | Host — `make -C tests` | In-memory extra time request store: acceptance, one pending request, 30-minute expiry without cooldown, `clear` by UID, `clearAll`, `pendingMinutes` |

The on-device **integration** tests — an IPC round-trip against the running service, `Monitor::loop` with real time/account, and actual game blocking — are the cases of sections 3–5 above. They require a console and cannot be compiled or run on the development host.
