# User manual

This document describes how to use Parental Control for the Switch.

## What happens when the limit has been reached?

The last version (> 2.0.0) has a different behaviour from the versions before, it shows a notification every 10 seconds during the last minute and finally it closes the running game. The versions before showed a bug "Time's up" screen and forced the user to reboot the console.

Since version 2.3.2, the game is closed from the HOME menu, as a user would do it: the HOME menu is shown, then the "Close software" dialog, which is confirmed automatically a few seconds later. Do not use the controller during this sequence. A game launched again while the user is not allowed to play is detected within a few seconds and closed after the same countdown.

## Language

Since version 2.3, the overlay interface and the notifications are shown in the language configured on the console. English, French and Simplified Chinese are supported; any other console language falls back to English.

- The overlay picks up the console language each time it is opened.
- The notifications use the language detected when the sysmodule started: after changing the console language, restart the sysmodule to apply it to the notifications.

## Overlay

Interactions with the Parental Control are made thru the overlay.

First open the overlay using the combo defined in your Overlay manager.

### Main menu

When there are warnings they are shown at the top of the list:
```
ⓘ Database tampered! ---> Means that the database or settings data have been manually modified
ⓘ Database need upgrade! ---> Means that the database format has changed and you have to change a value in the admin section to upgrade it (for example reset your PIN to the same value).
```

Then when no game has been started, the menu shows:

```
No user / app started
Usage history
Admin
```

When a game has been started, the menu shows:

```
User: [username]
Playing: [game title]
Usage: 0 mn
Remaining: 1h 30 mn
Request extra time
Usage history
Admin
```

`Request extra time` is shown without the admin PIN. It only appears when the
parental control is enabled, the Home Assistant bridge is configured and the
remote settings are allowed (see
[Requesting extra play time](#requesting-extra-play-time)).

### Requesting extra play time

While a game is running, select `Request extra time` to ask a parent for more
play time. No PIN is required and there is no amount to choose: the parent
decides in Home Assistant how much to grant (`+15`, `+30` or `+60` minutes).

- The console sends the request to Home Assistant. The parent receives it as
  the `Extra time requested` sensor and can be notified by an automation (see
  the [Home Assistant integration](home-assistant.md)).
- The entry shows `Waiting for approval` while the request is pending. A
  request expires after 30 minutes, and only one request can wait for an answer
  at a time. After it is granted, refused or expired, a new request can be made
  immediately.
- The request is kept in memory only: rebooting the console cancels it.
- When the parent grants time, the minutes are added **for the current day**
  only. They do not change the bed time or the earliest play time: the game is
  still stopped outside the playtime window and when the bed time is reached.
- Granting or refusing the request needs Home Assistant to be reachable and the
  remote settings to be allowed. If the console is asleep, the answer is not
  queued and is lost.

### Usage history

The usage history is divided into different sections showing statistics on the usage. *Currently only the current day usage is shown*.

When entering the menu, a submenu appears showing the list of all the users.

After selecting a user, the statistics appear:

```
Today
  Usage         1h 30mn
  Remaining     0h 0mn
```

### Admin menu

The admin menu is protected with a PIN.. The default PIN is `A A A A`.

```
Enabled                 Enabled
Working mode            Blocking
Notify remaining time   Activate
Log level               INFO
Set PIN
Set limits
Blocked games

Versions
  Overlay               v1.2
  Sysmodule             v1.2
```

- `Enabled` is a switch for enabling and disabling the parental control. When it disabled it does not count play time anymore.
- `Working mode` lets you define whether the system will be blocked at the end of play time or the play time is only shown on screen as a badge (Currently the only value is `Blocking`).
- `Notify remaining time` is a switch for enabling notifications about the remaining time. When enabled, a notification is shown every 15 minutes, and every minute during the last 5 minutes. **This feature is only available when Ultrahand overlay is used**.
- `Log level` lets you define the log level to DEBUG or INFO in the sysmodule and the overlay. Use DEBUG only when needed because it can generates big files.
- `Set PIN` opens a new menu for setting the Admin PIN (see [Admin PIN setup](#admin-pin-setup)).
- `Set limits` lets you define the play time limits (See [Setup limits](#setup-limits)).
- `Blocked games` lets you block some games per user (See [Blocked games](#blocked-games)).
- `Remote settings` lets you allow or block the changes made from Home Assistant (only shown when the MQTT bridge is configured, see [Home Assistant integration](home-assistant.md)).

#### Admin PIN setup

This screen lets you define a PIN for the Administrator of the Parental Control. The PIN can be defined with any pad button or combination.

#### Blocked games

This screen lets you choose a user, then lists the games installed on the console with a switch for each game: `Blocked` or `Allowed`. The change is applied immediately.

When a user launches a game blocked for them, the notification "This game is not allowed" is shown within a few seconds, then the game is closed after the usual countdown, as when the play time is over.

ⓘ Switch user profiles have no password: a child can launch a blocked game with another user profile. Set restrictions on every profile the child can use.

#### Setup limits

This screen lets you define the play limits for a player. Limits are defined per user.

The screen is organized in two sections:

- **Play limits**
  - `Daily`: the maximum amount of time the user can play each day.
- **Playtime window**
  - `Allow games from`: the earliest time of day at which the user is allowed to play.
  - `Stop games after`: the time of day at which the user must stop playing (bed time).

Use ← and → to select a value, ↑ and ↓ to change it. Hold ↑ or ↓ to change the value continuously: the longer the key is held, the faster the value changes.

Set a time to `0h 0mn` to disable the bound. When both times are set, the user can only play inside the window (for example 08:00 to 21:00). A window crossing midnight is also possible (for example 20:00 to 08:00).

The game is stopped when the daily limit is used up **or** when the current time is outside the playtime window. The time used for these checks is protected against manipulations of the system clock.