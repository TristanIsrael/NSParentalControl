# MQTT API

The sysmodule publishes the parental control state to an MQTT broker and accepts
commands from it. The console is a **plain MQTT 3.1.1 client**: it opens one
outbound TCP connection to the broker, publishes retained state messages and
subscribes to a command topic filter.

Home Assistant is therefore **only one possible client**. Any MQTT client can
read the state and apply the same commands: `mosquitto_pub` / `mosquitto_sub`, a
Node-RED flow, a shell script, or the standalone
[MQTT dashboard](../tools/mqtt-dashboard.html) shipped with the project.

> **Home Assistant users:** use the [Home Assistant integration](home-assistant.md).
> It creates the device and its entities automatically through MQTT discovery
> and needs no topic handling. This page describes the same topics for
> installations that do **not** run Home Assistant.

The integration is **optional and disabled by default**. With `enabled: false`
(or no `bridge.json` at all) no network code runs and the console behaves
exactly like a console without a bridge.

## Version

Everything described here is available since NS Parental Control **2.6.0**
(sysmodule + overlay).

The bridge publishes its own version on a retained topic:

```bash
mosquitto_sub -h 192.168.1.10 -t 'pctrl/state/version' -v -C 1
# pctrl/state/version v2.6.0
```

The payload carries the `v` prefix used in the release name. An older sysmodule
does not publish `pctrl/state/extra_time_request`, which is the easiest way to
spot a pre-2.6 build.

## Requirements

| Requirement | Detail |
|---|---|
| Bridge enabled | `"enabled": true` in `/config/parental_control/bridge.json` |
| Broker address | A **dotted IPv4 address** in `broker_host` (host names are not supported), plus `broker_port` (1883 by default) |
| Broker account | `username` / `password` when the broker refuses anonymous clients |
| Command token | `token` with 16 to 128 characters from `A-Z a-z 0-9 . _ -`; the public example values are rejected |
| Remote changes | `remote_management: true`, set in `bridge.json` or from the overlay (**Admin → Remote settings → Allowed**) |
| Console state | Awake, connected to the same LAN as the broker |
| Broker | Mosquitto or any MQTT 3.1.1 compatible broker |
| Transport | Plain TCP only: the console has no TLS support |
| Remote access | A VPN into the LAN for clients outside the house; the broker itself must not be exposed to the Internet |

The bridge configuration file is not part of `settings.bin` and never touches the
tamper protection. It is re-read every 15 seconds while the bridge is idle and
every 30 seconds while it is connected, so an edit is applied (with a
reconnection) without rebooting the console. Removing the file disables the
bridge.

A complete example file lives in
[`ha/bridge.json.example`](../ha/bridge.json.example); the field-by-field table is
in the [Home Assistant integration](home-assistant.md#2-write-bridgejson-on-the-sd-card).

## Concepts

| Concept | Meaning |
|---|---|
| `base_topic` | Root of every topic, `pctrl` by default. The examples below use that default: replace `pctrl` by your value if you changed it. |
| UID | Account UID of a console user, written `high:low` (e.g. `1234:5678`). It is the identifier used in the per-user topics. Home Assistant entity ids replace the colon with an underscore (`1234_5678`). |
| Token | One shared secret, checked on every command. It is a command password, not a broker password, and it is not tied to a console user. |
| Extra time request | A child asks from the console; **one request is pending at a time** for the whole console, whatever the user. It lives in memory for 30 minutes, then expires. |
| Bonus | Extra minutes granted for **the current day only**. It is stored with its date and ignored the next day; the total bonus of a user is capped at 1440 minutes. |
| Remote management | Console opt-in that must be `true`, together with a valid token, for any write command to be accepted. |

MQTT details worth knowing:

- Protocol level 4 (MQTT 3.1.1), **clean session**: the broker keeps no session
  for the console.
- Every publication is **QoS 0**; the command subscription is QoS 0 too.
- Keep alive 60 seconds; the connection is considered dead after about
  90 seconds without a packet from the broker.
- The console publishes `offline` as the **last will** on
  `pctrl/availability` (retained).
- State, discovery and availability messages are **retained**; command messages
  must **not** be retained.
- A broker that is unreachable is retried every 5 seconds.

## State topics

Every topic below is published by the console (**console → broker**),
**retained**, at QoS 0.

| Topic | Payload | Meaning |
|---|---|---|
| `pctrl/availability` | `online` / `offline` | Bridge connection state. `offline` is also the MQTT last will, so the topic turns `offline` when the console disappears |
| `pctrl/state/enabled` | `ON` / `OFF` | Parental control enabled on the console (not the bridge: `enabled` in `bridge.json` only starts the network code) |
| `pctrl/state/remote_management` | `ON` / `OFF` | Remote changes allowed. `ON` only when the opt-in is set **and** the token is valid |
| `pctrl/state/current_user` | nickname or `none` | User currently playing |
| `pctrl/state/running_game` | application name or `none` | Running application |
| `pctrl/state/version` | e.g. `v2.6.0` | Sysmodule version |
| `pctrl/state/extra_time_request` | `ON` / `OFF` | A child is waiting for more play time |
| `pctrl/state/extra_time_request/attributes` | JSON object or `{}` | Details of the pending request |
| `pctrl/state/<uid>/used` | integer | Minutes played today |
| `pctrl/state/<uid>/remaining` | integer | Minutes left today (`limit + bonus − used`, never negative) |
| `pctrl/state/<uid>/bonus` | integer | Extra minutes granted today |
| `pctrl/state/<uid>/limit` | integer (0–1440) | Configured daily limit, without the bonus |
| `pctrl/state/<uid>/bedtime` | `HH:MM:00` | Bed time; `00:00:00` means "not set" |
| `pctrl/state/<uid>/start` | `HH:MM:00` | Earliest play time; `00:00:00` means "not set" |

Publication rules:

- When the connection is established, **all** topics are published once.
- Afterwards only the values that changed are published, checked every
  `state_interval_seconds` (10 to 300, default 30). A client that subscribes
  later still receives the last value of each topic, because they are retained.
- All values are minutes; the two time values are `HH:MM:00` strings, emitted
  with `:00` seconds even though the console stores minutes.
- When a console user disappears, the bridge publishes an **empty retained
  payload** on that user's topics. Treat an empty payload as "user removed" and
  drop the retained value.

The per-user `limit` is the configured value (without the bonus).
`pctrl/state/<uid>/remaining` is computed as `limit + bonus − used` from the
published values and is never negative. A limit of `0` means "no time left", as
on the console.

### Extra time request attributes

One subscription gives the whole request:

```bash
mosquitto_sub -h 192.168.1.10 -t 'pctrl/state/extra_time_request' \
  -t 'pctrl/state/extra_time_request/attributes' -v
```

```
pctrl/state/extra_time_request ON
pctrl/state/extra_time_request/attributes {"uid":"1234:5678","nickname":"Luis","pending_minutes":4,"remaining_minutes":0}
```

| Attribute | Meaning |
|---|---|
| `uid` | Account UID of the child, in the internal `high:low` form |
| `nickname` | Profile nickname of that child (the UID when the profile disappeared) |
| `pending_minutes` | Minutes since the request (0 to 29, then it expires) |
| `remaining_minutes` | Minutes left today for that child (never negative) |

When no request is pending, the state topic is `OFF` and the attributes topic
contains `{}`. Both are retained, so a late subscriber never sees the details of
a request that was already granted, dismissed or expired.

The bridge forces an `OFF` publication before a new request, so a client that
reacts to an off-to-on transition (an automation, a script watching the topic)
sees it even when the previous request expired unnoticed.

## Command topics

Every command is a JSON object published by a client (**client → console**) on a
topic under `pctrl/cmd/`. The bridge subscribes to `pctrl/cmd/#` once it is
connected. Commands are **not retained**.

| Topic | Payload | Effect |
|---|---|---|
| `pctrl/cmd/enabled` | `{"token":"<token>","value":1}` (or `0`) | Enables / disables the parental control. Disabling drops any pending extra time request |
| `pctrl/cmd/<uid>/limit` | `{"token":"<token>","value":120}` | Sets the daily limit, 0 to 1440 minutes (`0` = no time left) |
| `pctrl/cmd/<uid>/bedtime` | `{"token":"<token>","value":"21:30:00"}` | Sets the bed time (`00:00:00` clears it) |
| `pctrl/cmd/<uid>/start` | `{"token":"<token>","value":"07:00:00"}` | Sets the earliest play time (`00:00:00` clears it) |
| `pctrl/cmd/<uid>/bonus` | `{"token":"<token>","value":15}` | Adds bonus minutes for today, 1 to 240. The Home Assistant buttons send 15, 30 and 60. Without `value` the command adds **15** minutes |
| `pctrl/cmd/extra_time/dismiss` | `{"token":"<token>"}` | Dismisses the pending extra time request, whoever asked. It must **not** carry a `value` |

Value formats:

- `limit` and `bonus` accept a JSON number or a string containing a plain
  decimal integer: `90` and `"90"` are accepted, `"90abc"`, `" 90"`, `"+90"`,
  `"-1"` and `"9.0"` are rejected. A JSON number must be integral: `75.0` is
  accepted, `75.5` is rejected.
- `bedtime` and `start` accept exactly `HH:MM` or `HH:MM:SS` in 24-hour format.
  Seconds are validated but not stored.
- `enabled` accepts `1`, `0`, `true`, `false`, `"1"`, `"0"`, `"true"`,
  `"false"`, `"ON"` and `"OFF"` only.
- Granting a bonus adds the minutes to the current day (capped at 1440 in
  total) and clears the pending request **of that user** only.
- A command for a UID that does not exist on the console is ignored, so the
  network cannot create a phantom entry in the settings.

Rules that explain most "nothing happened" reports:

1. **The token is mandatory** and must match `bridge.json` exactly. It is
   compared in constant time.
2. **Never publish with the retain flag.** The broker replays a retained message
   every time the console subscribes (for example when it wakes up), which would
   apply "add 15 minutes" again. A command received with the retain flag is
   ignored, with a log line.
3. **The console opt-in comes first**: with `remote_management` disabled the
   command is ignored before the token is even looked at, so an invalid token
   produces no "invalid token" line in that case.
4. **Values are parsed strictly**; an invalid value is rejected and logged,
   never silently converted to zero.
5. **There is no acknowledgement.** Nothing is published on success or failure.
   Confirm a command by reading the matching retained state topic (for example
   `pctrl/state/<uid>/limit`), which changes within about a second.
6. The payload must be a **JSON object** of at most 512 bytes plus the token;
   larger documents, or a document whose root is not an object, are rejected
   before parsing.
7. Unknown topics under `pctrl/cmd/` are ignored silently (only known fields
   are decoded).

The accepted changes go through the same helpers as the overlay: the usage
history, the storage format and the tamper protection are untouched, and the
monitor remains the only component that enforces the play rules. Every accepted
command is written to the log and shown as a notification on the console.

## Finding the users

There is **no dedicated user-list topic**. The UIDs are the `<uid>` segments of
the per-user state topics, so subscribe to `pctrl/state/#` and extract them:

```bash
mosquitto_sub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/state/#' -v -W 5 \
  | sed -n 's#^pctrl/state/\([0-9][0-9]*:[0-9][0-9]*\)/used .*#\1#p' | sort -u
```

The same UID appears in the `extra_time_request` attributes while a request is
pending and in the Home Assistant entity ids, where the colon becomes an
underscore (`1234_5678`).

While a request is pending, its attributes name the child and the remaining
time, which is usually enough to pick the right UID without listing them at all.

The retained topic `homeassistant/device/pctrl_switch/config` is the Home
Assistant **device discovery** payload (one JSON document describing every
entity and its command template). Clients that do not run Home Assistant can
ignore it entirely; it is only published so Home Assistant creates the device
by itself.

## Security

- The token is stored **in clear text** in `bridge.json` on the SD card.
- The token is also embedded in the retained discovery payload
  (`homeassistant/device/pctrl_switch/config`) when it is valid, because the
  Home Assistant command templates embed it. Any client allowed to read that
  topic can read the token; keep it out of the dashboard account ACL.
- The **broker password and the token are different secrets**: the broker
  authenticates the connection, the token authorizes the parental control
  commands. Do not reuse one for the other.
- There is **no TLS** on the console: the broker credentials and the token
  travel in clear text on the LAN. The 512 KB heap of the sysmodule cannot host
  a TLS stack.
- Keep the broker on the LAN. Do not forward its port on the router: use a VPN
  (WireGuard, Tailscale, the VPN of your router) to reach it from outside.
  TLS/WSS on the broker protects the browser leg only, never the console leg.
- Use **one broker account per client** and an ACL, so the dashboard account
  cannot publish `pctrl/cmd/...` on behalf of the console nor read the
  discovery payload. A commented example is in
  [`tools/mosquitto-websocket.conf`](../tools/mosquitto-websocket.conf).
- A browser dashboard keeps the broker address and credentials in the browser
  storage (`localStorage`): anyone with access to that browser profile can read
  them. Use a dedicated, narrowly scoped account rather than the console one.
- The admin **PIN is never published and cannot be changed remotely**.
- Set `remote_management` back to `Blocked` on the console to make it read-only
  again; the token then becomes useless for writes until the opt-in returns.

## Limitations

- **The console does not maintain the connection while it sleeps.** The
  publications are QoS 0 and the MQTT session is clean, so a command published
  while the console is asleep or offline is **not queued**: it is lost. Grant
  time while a game is running, which is when a request can be made anyway.
- The retained state can be **stale**: it keeps the last value published before
  the console slept, and `pctrl/availability` only turns `offline` when the
  broker notices the dead connection (about 90 seconds with the 60-second keep
  alive) or when the bridge shuts down cleanly.
- An **extra time request lives in the sysmodule memory**: a reboot or a
  sysmodule restart drops it. It expires after 30 minutes, only one request can
  be pending at a time, and there is no cooldown after it is granted, dismissed
  or expired.
- The **bonus does not bypass the playtime window**. It adds minutes for the
  current day only; a game stopped because the bed time is reached or because
  the play window is closed stays stopped.
- **No per-user authentication**: one token authorizes every command for every
  user. Any client holding it can change any child's limit.
- Only an **IPv4 literal** is accepted for `broker_host`; DNS names are not
  resolved.
- One broker connection per console, and the `client_id` must be unique on the
  broker: a second client using `switch-pctrl` disconnects the console.
- Changing `base_topic` publishes a retained `offline` on the **old**
  availability topic, but the old `state/...` topics keep their last retained
  value. Clear them yourself, for example with
  `mosquitto_pub -t 'old/state/<uid>/used' -r -n`.
- There is no command acknowledgement and no QoS 1 delivery for commands.

## Examples

The examples use the Mosquitto command-line clients and the two accounts of the
example ACL: `pctrl-dashboard` (reads `pctrl/state/#`, writes `pctrl/cmd/#`) for
the everyday operations, and `pctrl-console` for the maintenance examples that
touch the state or the discovery topic. Replace the address, the credentials,
the UID and `<token>` by your values.

On Windows `cmd.exe`, wrap the JSON payload in double quotes and escape the
inner quotes: `-m "{\"token\":\"<token>\",\"value\":120}"`.

### Read the state

```bash
# Everything, for 5 seconds
mosquitto_sub -h 192.168.1.10 -p 1883 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/state/#' -t 'pctrl/availability' -v -W 5
```

```bash
# One retained value, then exit
mosquitto_sub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/state/1234:5678/remaining' -v -C 1
```

```bash
# Watch a child's state live
mosquitto_sub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/state/1234:5678/+' -v
```

### Set a daily limit

```bash
mosquitto_pub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/cmd/1234:5678/limit' \
  -m '{"token":"<token>","value":120}'
# check: pctrl/state/1234:5678/limit becomes 120
```

### Set the playtime window

```bash
mosquitto_pub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/cmd/1234:5678/start' \
  -m '{"token":"<token>","value":"07:00:00"}'

mosquitto_pub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/cmd/1234:5678/bedtime' \
  -m '{"token":"<token>","value":"21:30:00"}'
```

### Grant 15 minutes for today

```bash
mosquitto_pub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/cmd/1234:5678/bonus' \
  -m '{"token":"<token>","value":15}'
# 30 and 60 work the same way; the total bonus of the day is capped at 1440
```

### Answer an extra time request

```bash
# Grant +15 to the child named in the request attributes (one publish)
mosquitto_pub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/cmd/1234:5678/bonus' \
  -m '{"token":"<token>","value":15}'

# Or refuse it, whoever asked
mosquitto_pub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/cmd/extra_time/dismiss' \
  -m '{"token":"<token>"}'
```

Granting clears the request only when it was made by that child; dismissing
clears it whoever asked. Both set `pctrl/state/extra_time_request` to `OFF`,
and granting also increases `pctrl/state/<uid>/bonus`.

### Disable the parental control

```bash
mosquitto_pub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/cmd/enabled' \
  -m '{"token":"<token>","value":0}'
# re-enable with "value":1
```

### List everything the console publishes

```bash
# State and availability
mosquitto_sub -h 192.168.1.10 -u pctrl-dashboard -P 'broker-password' \
  -t 'pctrl/#' -v -W 5
```

```bash
# Home Assistant discovery document: it embeds the command token, so use an
# account allowed to read it (the dashboard account is not, by design)
mosquitto_sub -h 192.168.1.10 -u pctrl-console -P 'broker-password' \
  -t 'homeassistant/device/pctrl_switch/config' -v -C 1
```

### Clear a stale retained value

```bash
# Empty retained payload: removes the topic from the broker. The dashboard
# account may only write pctrl/cmd/#, so use an account allowed to write the
# state topics (the console account) for this maintenance operation.
mosquitto_pub -h 192.168.1.10 -u pctrl-console -P 'broker-password' \
  -t 'pctrl/state/1234:5678/used' -r -n
```

## Troubleshooting

The bridge logs to `sdmc:/config/parental_control/sysmodule.log`. Raise the log
level to **DEBUG** in the overlay (**Admin → Log level**) while investigating.

| Symptom | Check |
|---|---|
| No state topic at all | `enabled` is `true` in `bridge.json`; `broker_host` is a dotted IPv4 and `base_topic` is not empty (the log says `broker_host and base_topic are required` otherwise); the broker log shows a connection from the console |
| The log says `No valid configuration, bridge disabled` | The file is missing, unreadable or not valid JSON (`Invalid configuration file: ...`) |
| The log repeats `The broker is unreachable, retrying every 5 seconds` | Wrong address/port, broker stopped, firewall, or the console is on another VLAN |
| The log says `The broker refused the connection (code N)` | Broker credentials or client id rejected; `code 5` is "not authorized" (bad user/password) |
| The log says `Invalid broker address ...` | `broker_host` is not a dotted IPv4 address; host names are not resolved |
| `pctrl/availability` stays `offline` or nothing arrives | The console is asleep or off the network; wake it and subscribe again |
| `pctrl/state/remote_management` is `OFF` while the opt-in is set | The token is missing or invalid: fix it in `bridge.json` and wait 30 seconds |
| `Command rejected ... invalid token` | The token in the payload differs from `bridge.json`, or contains a character outside `A-Z a-z 0-9 . _ -` |
| `Invalid token ... only the read-only state is published` | Use 16 to 128 characters and not the documented example values |
| `Remote management is disabled, command ignored` | Enable **Admin → Remote settings → Allowed** on the console |
| `Retained command on <topic> ignored` | The message was published with the retain flag: publish commands without `-r` |
| `Unknown user '<uid>', command ignored` | The UID is not a console user (typo, or the profile was removed); list the UIDs from `pctrl/state/#` |
| A command does nothing and the log is silent | The topic is not exactly `pctrl/cmd/<uid>/<field>` (unknown topics are ignored), or the client has no write access to `pctrl/cmd/#` (check the broker ACL) |
| The request does not appear | The bridge is enabled, `remote_management` is allowed, a game is running, and the request did not expire (30 minutes). Read `pctrl/state/extra_time_request` |
| The request stays `ON` after granting or dismissing | The command did not reach the console (token, opt-in, broker ACL, console asleep); it disappears on its own after 30 minutes |
| The state changed but the game is still blocked | The console enforces its own rules: check `pctrl/state/<uid>/remaining` and the playtime window; the bonus never bypasses the window |
| The dashboard cannot connect | It needs the WebSocket listener (`listener 9001`, `protocol websockets`) and, if the page is served over HTTPS, a `wss://` endpoint |

## References

- [Home Assistant integration](home-assistant.md) — the recommended path when
  Home Assistant is already installed: discovery, entities and automations.
- [Home Assistant dashboard](../ha/dashboard.yaml) — Lovelace view with the
  usage gauge, the limit slider, the playtime window and the extra-time buttons.
- [Extra time request automation](../ha/extra-time-request.yaml) — notify the
  parent phone when a request is published.
- [Standalone MQTT dashboard](../tools/mqtt-dashboard.html) — static HTML page
  for installations without Home Assistant (state display and commands).
  Its [user guide](../tools/mqtt-dashboard.md) covers the WebSocket setup and
  security.
- [Notifications and approval without Home Assistant](notifications.md) — ntfy,
  Telegram and the Node-RED relay example.
- [Broker configuration example](../tools/mosquitto-websocket.conf) — commented
  Mosquitto listeners, authentication and ACL.
- [`bridge.json` example](../ha/bridge.json.example) — disabled template with
  every field.
- [User manual](manual.md) — overlay screens, including the extra time request.
- Console notifications require the Ultrahand notifications to be enabled (see
  the installation notes in the [Readme](../Readme.md#installation)).
