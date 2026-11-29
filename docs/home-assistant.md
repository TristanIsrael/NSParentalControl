# Home Assistant integration

The sysmodule can publish the state of the parental control to a local
[Home Assistant](https://www.home-assistant.io/) installation over MQTT, and
accept commands from it (daily limits, playtime window, extra time, on/off).

The integration is **optional and disabled by default**. The console keeps
working exactly as before without a broker: no network code runs when
`enabled` is `false` in `bridge.json`.

## Architecture

```
Nintendo Switch (sysmodule)                 Home Assistant host
┌───────────────────────────┐               ┌──────────────────────────┐
│ monitor / history / IPC   │               │   Mosquitto broker       │
│        ▲                  │   MQTT/TCP    │        ▲                 │
│        │ helpers          │◄─────────────►│        │                 │
│   bridge thread ──────────┘  port 1883    │   MQTT integration       │
└───────────────────────────┘   (LAN)       │   (discovery)            │
                                            └──────────────────────────┘
```

- The console is always the MQTT **client**: it opens one outbound TCP
  connection to the broker. No port is opened on the console.
- The bridge runs in its own thread, so an unreachable broker never delays the
  monitoring loop or the overlay.
- Entities are created by **MQTT discovery**: the console publishes one retained
  discovery payload, Home Assistant creates the device and its entities. No YAML
  is needed on the Home Assistant side.
- Every state topic is **retained**, so Home Assistant restores the last known
  value after a restart. The availability topic uses MQTT **last will**: the
  entities become `unavailable` when the console stops answering.

## Requirements

- Home Assistant **2026.5** or later. The MQTT `time` platform used by the
  `bedtime` and `start` entities was introduced in Home Assistant 2026.5
  ([release notes](https://www.home-assistant.io/blog/2026/05/06/release-20265),
  [MQTT Time](https://www.home-assistant.io/integrations/time.mqtt/)). Older
  versions ignore those two entities; the sensors, the daily limit and the
  extra-time button keep working.
- Home Assistant OS (or Container) with the **Mosquitto broker** app/add-on.
- The console and the Home Assistant host on the same LAN.
- NS Parental Control **2.5.1** or later (sysmodule + overlay).

## Setup

### 1. Create a broker account for the console

In Home Assistant: **Settings → Add-ons → Mosquitto broker → Configuration**, add
a login for the console:

```yaml
logins:
  - username: pctrl
    password: change-this-password
```

Save, then restart the Mosquitto add-on.

### 2. Write `bridge.json` on the SD card

Create `/config/parental_control/bridge.json` on the SD card (the directory
already exists once the sysmodule has run at least once). Start from
[`ha/bridge.json.example`](../ha/bridge.json.example):

```json
{
  "enabled": true,
  "remote_management": false,
  "broker_host": "192.168.1.10",
  "broker_port": 1883,
  "username": "pctrl",
  "password": "change-this-password",
  "client_id": "switch-pctrl",
  "base_topic": "pctrl",
  "discovery_prefix": "homeassistant",
  "token": "CHANGE_ME",
  "state_interval_seconds": 30
}
```

| Field | Description |
|---|---|
| `enabled` | Starts the bridge. `false` (default) keeps the console fully offline. |
| `remote_management` | Accepts write commands. Also toggled from the console (see below). |
| `broker_host` | **Dotted IPv4 address** of the broker (host names are not supported). |
| `broker_port` | MQTT port, `1883` by default. TLS is not supported. |
| `username` / `password` | Broker credentials (empty for an anonymous broker). |
| `client_id` | MQTT client id, must be unique on the broker. |
| `base_topic` | Root of the topics (`pctrl` by default). |
| `discovery_prefix` | Home Assistant discovery prefix (`homeassistant` by default). |
| `token` | Shared secret required by **every** command. 16 to 128 characters from `A-Z a-z 0-9 . _ -`. The public example value (`CHANGE_ME`) is rejected. |
| `state_interval_seconds` | State publication period, 10 to 300 seconds. |

The token must be a long random value: generate one with a password manager or
`openssl rand -hex 32`. The public values used in the documentation and in
`ha/bridge.json.example` are **rejected**, precisely so that copying an example
cannot protect a real installation with a known secret.

If the token is missing or invalid, the bridge still publishes the read-only
sensors, but it **refuses every command** and does not create the writable
entities (daily limit, bed time, play start, extra-time button, on/off switch).
The discovery payload therefore never contains an empty or broken command
template. Fix the token in `bridge.json`; the file is reloaded automatically.

The token is stored **in clear text** in `bridge.json` on the SD card and is
embedded in the retained MQTT discovery payload, because the writable entities
send it in their command templates. Any client that can subscribe to the topics
of the broker, or read the SD card, can read it. Use a **dedicated broker
account** for the console, deny the other clients access to the `pctrl/#` topics,
and keep the broker on the LAN.

The file is read when the sysmodule starts and every 15 seconds while the bridge
is idle, so a new file is picked up without rebooting the console.

### 3. Allow remote changes on the console (opt-in)

Publishing the state needs no confirmation, but **changing** the settings does.
In the overlay: **Admin → Remote settings → Allowed**. The switch only appears
when `enabled` is `true` in `bridge.json`. With a missing or invalid token it
stays `Blocked` and cannot be enabled until the token is fixed.

The setting is stored in `bridge.json` (`remote_management`), so it survives a
reboot. Set it back to `Blocked` to make the console read-only again.

When the `switch.pctrl_enabled` entity turns the parental control back on, the
monitor resumes within a second, exactly as if the switch had been toggled in the
overlay: disabling the control from the overlay does not require a reboot to
re-enable it remotely.

### 4. Check in Home Assistant

**Settings → Devices & services → MQTT** should show a device named
**Parental Control**. If it does not appear, listen to `pctrl/#` in the MQTT
integration to see what the console publishes.

## Entities

One set of entities is created per console user (the identifier is the account
UID, e.g. `1234_5678` for the UID `1234:5678`). The writable entities are only
created when the token is valid; with an invalid token the bridge exposes the
read-only sensors.

| Entity | Type | Meaning |
|---|---|---|
| `sensor.pctrl_<uid>_used` | sensor (min) | Minutes played today |
| `sensor.pctrl_<uid>_remaining` | sensor (min) | Minutes left today (limit + bonus − used) |
| `sensor.pctrl_<uid>_bonus` | sensor (min) | Extra minutes granted today |
| `number.pctrl_<uid>_limit` | number (slider) | Daily limit, 0–1440 min, step 5 |
| `time.pctrl_<uid>_bedtime` | time | Bed time (`00:00:00` = not set) |
| `time.pctrl_<uid>_start` | time | Earliest play time (`00:00:00` = not set) |
| `button.pctrl_<uid>_bonus_add` | button | Grants 15 extra minutes for today |
| `switch.pctrl_enabled` | switch | Parental control enabled |
| `sensor.pctrl_current_user` | sensor | User currently playing (`none` if idle) |
| `sensor.pctrl_running_game` | sensor | Running application (`none` if idle) |
| `binary_sensor.pctrl_remote_management` | binary sensor | Remote changes allowed |
| `sensor.pctrl_version` | sensor | Sysmodule version |

When a user is removed from the console **while the bridge is running**, the
next discovery refresh removes the matching entities. Home Assistant does not
remove a component that merely disappears from the device payload, so the bridge
first republishes the device discovery payload with those components declared by
their platform only (the removal form required by Home Assistant), then
publishes the regular payload without them. The removed user's retained state
topics are cleared at the same time.

## Topics and commands

Topics, with the default `base_topic`:

| Topic | Direction | Payload |
|---|---|---|
| `pctrl/availability` | console → broker | `online` / `offline` (retained, last will) |
| `pctrl/state/...` | console → broker | State values (retained) |
| `pctrl/cmd/<uid>/limit` | Home Assistant → console | `{"token":"...","value":120}` |
| `pctrl/cmd/<uid>/bedtime` | Home Assistant → console | `{"token":"...","value":"21:30:00"}` |
| `pctrl/cmd/<uid>/start` | Home Assistant → console | `{"token":"...","value":"07:00:00"}` |
| `pctrl/cmd/<uid>/bonus` | Home Assistant → console | `{"token":"...","value":15}` |
| `pctrl/cmd/enabled` | Home Assistant → console | `{"token":"...","value":1}` |

The commands are subscribed at QoS 0: a QoS 1 subscription could deliver the same command twice after a reconnection, and "add 15 minutes" is not idempotent. They are applied through the same helpers
as the overlay, so the usage history, the storage format and the tamper
protection are untouched.

When the bridge is disabled, or when `base_topic` changes, the bridge publishes
a retained `offline` on the **old** availability topic before closing the
connection. Otherwise a clean shutdown would suppress the MQTT last will and the
old topic would stay `online` forever. A changed `discovery_prefix` also clears
the previous retained discovery topic.

Command messages must **not** be published with the `retain` flag. The broker
replays a retained message every time the console subscribes (for example when it
wakes up), which would apply a command such as "add 15 minutes" again; the bridge
ignores any command received with the retain flag. The discovery and state
topics stay retained on purpose.

A command payload is limited to 512 bytes plus the token and must be a JSON
object. Larger documents, and documents whose root is not an object, are
rejected before the JSON is parsed, so a malicious message cannot exhaust the
512 KB heap of the sysmodule.

Values are parsed **strictly**; an invalid value is rejected and logged, never
converted to zero:

- A numeric string must be a plain decimal integer with no sign, space, unit or
  trailing character (`"90"` is accepted, `"90abc"`, `" 90"`, `"+90"` and
  `"9.0"` are rejected).
- A JSON number must be finite and integral (`75.0` is accepted, `75.5` is
  rejected) and inside the documented range.
- `enabled` accepts only `1`, `0`, `true`, `false`, `"1"`, `"0"`, `"true"`,
  `"false"`, `"ON"` and `"OFF"`. Anything else (`"abc"`, `2`, `"TRUE"`, ...) is
  rejected, so a malformed message cannot silently disable the parental control.
- A time must be exactly `HH:MM` or `HH:MM:SS` in 24-hour format (`21:30:00`).
  Seconds are validated but not stored: the console keeps the playtime window in
  minutes.

`{"value":15}` on the bonus topic adds 15 minutes for the **current day**; the
bonus is stored with its date and is ignored the next day.

## Security model

- The bridge does nothing unless `enabled` is `true` in `bridge.json`.
- A token is only usable when it is 16 to 128 characters from
  `A-Z a-z 0-9 . _ -` and is not a public example. A missing or invalid token
  keeps the bridge read-only: no writable entity is created and every command is
  rejected.
- Writes require **both** `remote_management: true` and a valid token. The token
  is compared in constant time; a wrong token only produces a log line.
- The admin PIN is **never** published and cannot be changed remotely.
- Every remote change shows a notification on the console and is logged:
  `[Bridge] Daily limit of Luis changed remotely: 60 -> 90`.
- The token is stored in clear text in `bridge.json` and embedded in the retained
  discovery payload (it is sent as the command template), so any client that can
  read the broker topics or the SD card can read it. Use a dedicated broker
  account for the console, restrict the other clients, and keep the broker on
  the LAN.
- The discovery payload is written in English on purpose (like the Home Assistant
  UI of the household, which is not tied to the console language). The console
  notifications it triggers are translated.
- No TLS: the credentials and the token travel in clear text on the LAN. The
  512 KB heap of the sysmodule cannot accommodate a TLS stack.

## Limitations
- The console does not maintain the network connection while it is asleep, so the
  entities are `unavailable` (last will) or stale until it wakes up. This is
  expected: the interesting data is produced while a game is running.
- Only IPv4 literals are accepted for `broker_host`.
- One broker connection per console, QoS 0 for the publications and for the
  subscription. A command is not queued while the console is offline or asleep.
- A profile removed while the sysmodule was stopped leaves its entities in Home
  Assistant: after a reboot the bridge cannot know the retained discovery
  payload of the previous run. While the bridge is running, the removal is
  detected and the entities are cleaned up as described above. To clear a stale
  device after a reboot, publish an empty retained payload to
  `homeassistant/device/pctrl_switch/config` and restart the sysmodule.
- A broker that stays offline is retried every 5 seconds, but the failure is
  only logged when the connection state changes and then at most every
  5 minutes, to avoid wearing the SD card.

## Dashboard

[`ha/dashboard.yaml`](../ha/dashboard.yaml) is a ready-to-use Lovelace view: one
card per user with the usage gauge, the limit slider, the playtime window and the
extra-time button. Replace `<uid>` by the account UID shown in the entity ids
(`1234_5678` in the example).

## Troubleshooting

| Symptom | Check |
|---|---|
| No device in Home Assistant | `enabled` is `true`; the broker address is a dotted IPv4; the broker log shows a connection from the console |
| Entities stay `unavailable` | The console is on the same LAN, the broker port is reachable, the credentials are correct |
| `Command rejected ... invalid token` in `sdmc:/config/parental_control/sysmodule.log` | `token` in `bridge.json` differs from the token used by Home Assistant, or is missing/invalid |
| `Invalid token ... only the read-only state is published` in the log | Use 16 to 128 characters from `A-Z a-z 0-9 . _ -`, not the documented example |
| `Remote management is disabled` in the log | Enable **Admin → Remote settings** on the console |
| The whole console seems offline to Home Assistant | Expected while the console sleeps |
| The `time` entities are missing | Home Assistant is older than 2026.5 (MQTT `time` platform) |
