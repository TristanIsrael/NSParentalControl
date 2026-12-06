# Changelog

## Release 2.6.1

### Sysmodule

- `settings.bin` is now replaced atomically: the new content is written and
  flushed into `settings.bin.tmp`, the current file becomes `settings.bin.bak`,
  then the temporary file is renamed. A power loss during a save can no longer
  lose the settings (PIN, limits, playtime window, blocked games). At start,
  a missing, empty or damaged `settings.bin` is recovered from the temporary
  file or the backup. The binary format is unchanged
  (see `docs/database-binary-format.md`).

### Home Assistant

- The extra time request notification (`ha/extra-time-request.yaml`) now has
  `+15 min`, `+30 min`, `+60 min` and `Dismiss` buttons: the parent answers
  from the phone without opening the dashboard.
- New script `ha/grant-bonus-script.yaml` (`script.pctrl_grant_bonus`): it
  waits for the console to be online before pressing the bonus button, so a
  grant made while the console sleeps is applied when it wakes up instead of
  being lost (commands are QoS 0).
- New step-by-step guide `docs/quick-start-home-assistant.md`.

## Release 2.6.0

### Sysmodule

- New **extra time request**: a child can ask for more play time from the
  overlay main menu (no PIN). The request is published to Home Assistant as one
  global `binary_sensor.pctrl_extra_time_request` with the user, the nickname,
  the age of the request and the remaining minutes as attributes. The parent
  grants `+15`, `+30` or `+60` minutes per user, or dismisses the request with a
  new global `button.pctrl_extra_time_dismiss`.
- The request is kept in memory only, expires after 30 minutes and is limited
  to one pending request at a time (no cooldown). A reboot drops it; the granted
  bonus still uses the existing day-scoped setting and does not change the
  bedtime or the earliest play time.
- New notifications `Extra time requested - waiting for a parent`,
  `Extra play time granted: ...` and `Extra time request dismissed`, translated
  in French and Simplified Chinese.
- New IPC commands `RequestExtraTime` and `GetExtraTimeRequestStatus` (the enum
  and the packed reply structure are kept identical in both `Command.hpp`).
- `Bridge::requestStateRefresh()` publishes a new request immediately instead of
  waiting for the next state interval; disabling the parental control drops any
  pending request.

### Overlay

- New `Request extra time` entry in the main menu while a game is running (no
  PIN). It shows `Waiting for approval` while a request is pending and explains
  why the request cannot be made (remote settings blocked, Home Assistant
  unavailable, parental control disabled).
- French and Simplified Chinese translations for the new strings.

### Home Assistant

- Extra time request sensor, dismiss button, `+30`/`+60` minute buttons, example
  automation (`ha/extra-time-request.yaml`) and an updated dashboard.

### Tools

- New `docs/mqtt-api.md` documents the MQTT bridge independently of Home
  Assistant, with `tools/mosquitto-websocket.conf` as a commented broker
  configuration.
- New standalone `tools/mqtt-dashboard.html` (MQTT.js vendored) for setups
  without Home Assistant: user discovery, limits, playtime window, extra-time
  approval and dismiss.
- New `docs/notifications.md` and `node-red/extra-time-request.json` describe and
  implement ntfy/Telegram notifications through a Node-RED relay.

## Release 2.5.1

### Sysmodule

- Home Assistant bridge hardening:
  - The command token must now be 16 to 128 characters from `A-Z a-z 0-9 . _ -`.
    A missing or invalid token keeps the bridge read-only: only the sensors are
    published and every command is rejected, so the discovery payload never
    contains an empty or broken command template. The public example values are
    rejected.
  - Command values are parsed strictly. A non-numeric limit such as `"abc"` is
    rejected instead of becoming `0` (which blocked the user), and `enabled`
    only accepts `0`/`1`, `true`/`false` and `ON`/`OFF` (as number, boolean or
    string). Times must be exactly `HH:MM` or `HH:MM:SS`.
  - A user removed from the console is now actually removed from Home Assistant:
    the bridge publishes the component removal form (platform only) required by
    MQTT device discovery before omitting the component.
  - The old availability topic receives a retained `offline` message when the
    bridge is disabled or its `base_topic` changes. A changed discovery prefix
    clears the previous retained discovery topic.
  - Broker connection failures are logged when the state changes and then at
    most every 5 minutes; the 5 second reconnection retry is unchanged.
  - The bridge thread stack is reduced from 384 KB to 64 KB. The application
    control data (~145 KB) is now read from the heap, with a single buffer
    serialised between the monitor, the IPC service and the bridge.
- Fixed a cancelled screen timeout countdown disabling every later countdown
  until the sysmodule restarted (`timeout_cancelled_` is reset when a new
  countdown starts).
- Fixed the application name error message passing a `std::string` to `%s`.
- The admin PIN is no longer written to the sysmodule or overlay log at DEBUG
  level (the default `A A A A` PIN is unchanged; change it from the overlay).
- Fixed the documentation: the log file is `sysmodule.log`.

### Tools

- New `scripts/package.py`: builds the release ZIP and the `dist/` tree with
  portable `/` paths, the fixed `INSTALL.txt` and the disabled
  `bridge.json.example` template. The live `bridge.json` is never part of the
  package, so upgrading cannot overwrite an existing Home Assistant
  configuration. The GitHub Actions workflow uses it.

## Release 2.5.0

### Sysmodule

- New optional **Home Assistant bridge**: the sysmodule can publish the state
  (per-user usage, remaining time, limits, playtime window, current user, running
  game) to a local MQTT broker and apply write commands from Home Assistant
  (daily limit, bed time, play start, extra time, enabled). Disabled by default;
  configured in `/config/parental_control/bridge.json`. See
  `docs/home-assistant.md`
- The bridge runs in its own thread and uses the same helpers as the overlay, so
  the usage history, the storage format and the tamper protection are unchanged
- Remote writes require both the console opt-in (`Admin → Remote settings`) and a
  token; every change is notified on screen and logged
- New `bonus_time_users` / `bonus_time_date` settings: extra minutes granted for
  the current day only
- New IPC commands `GetBridgeStatus` and `SetRemoteManagement` (the enum is kept
  identical in both `Command.hpp`)

### Overlay

- New `Remote settings` switch in the Admin menu (only shown when the bridge is
  configured): allows or blocks the changes coming from Home Assistant

## Release 2.4.1

### Sysmodule

- Fixed the "This game is not allowed" warning (or the countdown) shown when a game asks "Who is playing?" after its launch: until the user is selected, the current user is still the previous one. No decision is taken while the user selection is displayed, nor during the first 30 seconds after the launch of a game whose user is not selected by the HOME menu (its loading screens come before the user selection). The wait ends as soon as the user is selected
- The minute spent on the user selection is no longer recorded for the previous user

## Release 2.4.0

### Overlay

- New `Blocked games` entry in the Admin menu: choose a user, then block or allow each game installed on the console
- In the limits setup screen, holding up or down changes the value continuously, faster and faster (about 7, then 15, then 30 steps per second)

### Sysmodule

- A game blocked for the user is stopped: the user is notified that the game is not allowed, then the game is closed after the usual countdown (detected within 5 seconds of its launch, then confirmed 10 seconds later with the current user)
- The blocked games commands of the IPC contract (`GetBlacklistedTitlesCount`, `GetBlacklistedTitle`, `AddTitleToBlacklist`, `RemoveTitleFromBlacklist`) are implemented
- The blocked games setting is parsed without throwing: an invalid title ID is ignored instead of aborting the sysmodule

## Release 2.3.3

### Sysmodule

- Fixed the console sleep being detected as a system clock change: each wake-up shifted the tamper-protected time (by more than 15 hours after a few days), so the playtime window was evaluated on a wrong time. The real elapsed time is now measured with the steady clock, which keeps running while the console sleeps and cannot be changed by the user
- Fixed the change of day at midnight being detected as a clock change (-1439 minutes)
- Fixed a game being stopped because of the previous user: many games are launched before the user is selected. The block is now confirmed 10 seconds later with the current user, and the countdown is cancelled when the current user is allowed to play
- The tamper-protected time state is protected by a mutex (it is also read by the `GetAdjustedCurrentTime` IPC command)

## Release 2.3.2

### Sysmodule

- Fixed the playtime restarting from zero after a reboot: the history is now loaded before the usage is recorded (previously the usage already recorded that day was ignored and the history file was overwritten with the new entry only)
- Fixed concurrent accesses to the history between the monitor and the IPC service (the history is now loaded, read and updated under its mutex)
- An unreadable history file is moved to `sessions.corrupted.bin` and a new history is started, instead of blocking the usage recording
- The game is closed from the HOME menu with a virtual controller (HOME, X, A), so that the system no longer reports "The software was closed because an error occurred"; `ns:dev` then `pm:shell` are used as a fallback
- A game launched again while the user is not allowed to play is detected within 5 seconds instead of up to one minute
- The monitoring loop is scheduled on fixed deadlines (one counted minute is one real minute) and no longer spins without pausing when the usage cannot be recorded
- The usage time request now always replies a value, even when there is no current user
- Fixed an SD card file system handle leak when Ultrahand notifications are disabled
- Fixed the notifications always being in English: the console language was read after the connection to the service manager had been closed, so the SET service could not be opened

### Tools

- Added `scripts/migrate_json_to_bin.py` to convert the 1.x data files (`settings.json`, `sessions.json`) into the binary files, so that upgrading from 1.x keeps the PIN, the limits and the history

## Release 2.3.1

### Sysmodule

- Fixed a bug where, once the service was disabled, the monitoring thread exited and never resumed: after re-enabling the parental control, the playtime was no longer counted and the game was no longer interrupted (a reboot was previously required)
- Fixed a potential crash when the enable state was changed over IPC before the monitor thread had started

## Release 2.3

### Overlay

- The interface is displayed in the console language: English, French and Simplified Chinese are supported (other console languages fall back to English)
- The playtime window times (game start and bed time) are always displayed with two digits in hours and minutes (HH:MM, e.g. 01:09)

### Sysmodule

- The notifications are displayed in the console language: English, French and Simplified Chinese are supported (other console languages fall back to English)
- The language is detected from the console settings at startup; change the console language and restart the sysmodule to apply it

## Release 2.2

### Overlay

- Setup limits panel: new "Playtime window" section grouping the play start time ("Allow games from") and the bed time ("Stop games after")
- Main menu: shows the play start time ("Play from: HH:MM") when set

### Sysmodule

- New per-user setting: the earliest allowed play time (games are stopped before this time)
- The game is now stopped when the daily limit is used up, or when the current time is outside the playtime window (before the play start time or after the bed time), including windows crossing midnight
- The time used for the checks is protected against manipulations of the system clock

## Release 2.1

### Overlay

- Setup limits panel: bed time configuration (hours / minutes)
- Main menu: shows the bed time

### Sysmodule

- New per-user bed time: the game is stopped after the bed time

## Release 2.0

### Overlay

- Fixed small bugs

### Sysmodule

- Fix the bug that prevented from setting the users limits ("176h").
- Fix crashes.
- Changed the database from JSON to binary.
- Replaced the limit screen by notifications and the forced shutdown of the the game.
- Reduced the memory reserver from 2500 MB to 512 MB for the heap.

## Release 1.1

### Overlay

- #24 - Show the sysmodule current state (started / enabled / ...)
- #19 - Show the remaining time at the user level in the overlay, including when not playing a game
- #14 - Show usage history for all users

### Sysmodule

- #21 - After timeout blocking reboot to the payload
- #18 - When using takeover for a homebrew the title is not detected correctly
- #15 - No information (nor time couting) are shown in the overlay for some games