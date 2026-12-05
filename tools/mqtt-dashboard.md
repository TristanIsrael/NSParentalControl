# Standalone MQTT dashboard

`tools/mqtt-dashboard.html` is a static, single-page dashboard for the optional
MQTT bridge of NS Parental Control. It is for households that use the bridge
**without Home Assistant**: a phone, tablet or computer opens the page and talks
directly to the MQTT broker over WebSocket.

There is no backend, no cloud service and no build step. The page contains its
own HTML, CSS and JavaScript; the only external file is the vendored MQTT.js
library.

```
tools/
├── mqtt-dashboard.html   the dashboard (open this file)
├── mqtt-dashboard.md     this guide
└── vendor/
    ├── mqtt.min.js       MQTT.js 5.16.1 (MIT)
    └── mqtt.LICENSE      license of MQTT.js
```

## What it does

- Shows the console availability, sysmodule version, parental-control switch
  state, current user and running game.
- Discovers the console users automatically from `<base_topic>/state/#`. No UID
  is hardcoded. One card per user shows the time used, the remaining time and
  today's bonus.
- Per user, it can change the daily limit (0–1440 minutes, step 5), the play
  window (`start` and `bedtime`) and grant `+15`, `+30` or `+60` bonus minutes.
- Shows the global extra time request with the child's nickname, UID, how long
  the request has been pending and the remaining time, with `+15`, `+30`, `+60`
  and **Dismiss** actions.
- Sends commands at **QoS 0 with `retain=false`** and confirms them only when the
  retained state changes. There is no optimistic update.
- Disables every command when the console is offline, the remote settings are
  blocked, or the broker connection is down, and logs connection events and
  command results in the footer.
- Reconnects automatically every 4 seconds.
- Includes an offline demo mode with fake data for screenshots and UI review.

## Requirements

- NS Parental Control **2.6.0 or later** (sysmodule and overlay), with the MQTT
  bridge available.
- `enabled: true` in `/config/parental_control/bridge.json` on the SD card.
- A valid `token` (16 to 128 characters from `A-Z a-z 0-9 . _ -`, not a public
  example) for commands. Without a valid token the dashboard still shows the
  read-only state.
- **Admin → Remote settings → Allowed** on the console for write commands
  (`remote_management: true` in `bridge.json`).
- An MQTT broker that accepts **MQTT over WebSocket** connections. MQTT 3.1.1
  (the browser connects with protocol version 4) is enough.
- A recent browser with WebSocket, `localStorage` and `dialog` support (current
  Chrome, Edge, Firefox or Safari).

The console itself only makes an outbound MQTT/TCP connection to the broker; it
never listens for incoming connections. The dashboard is an additional MQTT
client, exactly like Home Assistant would be.

## Quick start

### 1. Put a WebSocket listener in front of the broker

A normal MQTT listener on port 1883 speaks raw MQTT, not WebSocket. Browsers
cannot connect to it. Add a WebSocket listener to the broker.

The default port in the dashboard is **9001**, but the port is a form field: use
whatever your broker exposes.

Mosquitto 2.x example (`mosquitto.conf`):

```conf
per_listener_settings true

listener 1883 0.0.0.0
allow_anonymous false
password_file /etc/mosquitto/passwd

listener 9001 0.0.0.0
protocol websockets
allow_anonymous false
password_file /etc/mosquitto/passwd
```

Then create the accounts and restart Mosquitto. Keep the WebSocket port on the
LAN; do not publish it to the Internet.

> **Home Assistant users:** the Mosquitto broker app already ships a WebSocket
> listener, but its default unencrypted port is **1884** (not 9001), and the
> TLS/WebSocket port is **8884** when certificates are configured. Use 1884 for
> `ws://`, or 8884 with **Use TLS (wss)** for `wss://`. Check the app's network
> card: the port must be exposed. If the app is used with certificates, the
> browser must trust the certificate; self-signed certificates are rejected by
> browsers unless they are installed as trusted on the device.

Some brokers put the WebSocket endpoint under a path such as `/mqtt`. Mosquitto
accepts the usual `/mqtt` path and the dashboard defaults to it; use the
**Advanced connection settings** section to change it. If your broker requires a
specific path, enter it there.

### 2. Write `bridge.json`

Follow [`docs/home-assistant.md`](../docs/home-assistant.md) for the bridge
configuration. Only these values matter for the dashboard:

```json
{
  "enabled": true,
  "remote_management": true,
  "broker_host": "192.168.1.10",
  "broker_port": 1883,
  "username": "pctrl-switch",
  "password": "change-this-password",
  "base_topic": "pctrl",
  "token": "CHANGE_ME",
  "state_interval_seconds": 30
}
```

- `base_topic` must match the **Base topic** field of the dashboard.
- `remote_management` must stay `true` while the dashboard should send
  commands. It can be disabled from the console at any time.
- `CHANGE_ME` is a placeholder, not a usable secret: the bridge rejects it
  because it is too short. Generate a real random token, for example with
  `openssl rand -hex 32`. The public example values shipped in the project are
  rejected by the bridge.

### 3. Serve the page (recommended) or open the file

The page is static. The simplest option on a computer is to open
`tools/mqtt-dashboard.html` directly in the browser. However, browsers handle
`localStorage` and `file://` differently; saved settings may be unavailable or
shared between local files. For a phone or a reliable saved configuration, serve
the directory over HTTP on the LAN:

```sh
# From the repository root
python3 -m http.server 8080
```

Then open, from a phone on the same LAN:

```
http://<computer-ip>:8080/tools/mqtt-dashboard.html
```

The page server is **not** the MQTT broker. The dashboard connects to the broker
address entered in the form. If the page is served over HTTPS, browsers block
`ws://` as mixed content: use `wss://` with a trusted certificate.

Opening the file directly is fine for a quick test or for a screenshot of the
demo mode.

### 4. Connect

| Field | Meaning |
|---|---|
| Broker host or IP | Host name or IPv4/IPv6 address of the broker. Do not enter `ws://`, a path or credentials here. |
| WebSocket port | Port of the WebSocket listener. Default `9001`; Home Assistant Mosquitto app: `1884` (ws) or `8884` (wss). |
| Use TLS (`wss`) | Use `wss://` instead of `ws://`. The certificate must be trusted by the browser. |
| Broker username / password | Optional broker credentials. Use a dedicated account for the dashboard. |
| Base topic | Root of the bridge topics, `pctrl` by default; must match `base_topic` in `bridge.json`. |
| Bridge token | The `token` from `bridge.json`. Required for commands; leave empty to stay read-only. |
| WebSocket path (advanced) | Usually `/mqtt`. Change it only if the broker expects another path. |

Choose **Connect** and keep the page open. The footer event log reports the
connection, subscription, availability and every command result. The header has
two different states:

- **Broker link** — the browser's MQTT connection to the broker.
- **Console** — the bridge availability published by the console (`online` /
  `offline`). The console is offline while it sleeps or while the bridge is
  stopped.

Commands are enabled only when both are healthy, the token is valid and
**Remote settings** is allowed on the console. Otherwise the global banner
explains why the controls are disabled.

### 5. Saved settings and the token

Connecting saves the form, **including the broker password and the bridge
token**, in this browser's `localStorage` in clear text. This is convenient on a
personal phone and dangerous on a shared computer:

- Anyone who can use the browser profile can read the token and send commands.
- Browser extensions can read `localStorage`.
- The token is not put in the URL and is never written to the event log.
- **Clear saved settings** removes the saved connection, the token and the local
  display names, and closes the active connection.

`localStorage` is scoped to the page origin. Serving the page from a different
address or port creates a different storage origin; the form will be empty.

## Using the dashboard

### Users and names

The bridge has no nickname topic for the regular per-user state; only the extra
time request attributes carry a nickname. Therefore:

- A card is titled with the **UID** as soon as it is discovered.
- If a pending extra time request contains a nickname for that UID, the nickname
  becomes the title (and is remembered for the session).
- **Local name** lets you set a display name stored only in this browser
  (`localStorage`). It is never sent to the console or the broker. Use **Edit
  name** to change it, or **Remove local name** in the dialog.

The UID shown in the dashboard is the account UID used in the MQTT state topics,
for example `1234:5678`. Home Assistant entity ids use the same UID with an
underscore (`1234_5678`) because entity ids cannot contain a colon. Both forms
refer to the same account.

### Daily limit

The slider is sent **when it is released** (the HTML `change` event), not while
it is being dragged. Range 0–1440 minutes, step 5. `0` blocks play. The output
changes to `(pending)` while the command is waiting for the console state.

### Play window

`Play from` and `Bed time` accept `HH:MM` or `HH:MM:SS`. The sysmodule stores
minutes only, so the dashboard sends `HH:MM:00`; seconds are discarded by
design. `00:00:00` means “not set”. The window supports crossing midnight
(start later than bed time), as described in
[`docs/playtime-window.md`](../docs/playtime-window.md).

### Bonus minutes

`+15`, `+30` and `+60` publish the same `bonus` command as the Home Assistant
buttons. The bonus is for the current day only. The buttons are disabled while a
command is pending to avoid sending a non-idempotent grant twice.

### Extra time request

When a child chooses **Request extra time** in the overlay, the console
publishes the request on `pctrl/state/extra_time_request` and its attributes.
The dashboard shows a banner with:

- the child's nickname and UID from the attributes;
- `pending_minutes` (how long ago the request was made; it expires after
  30 minutes in the sysmodule);
- `remaining_minutes` (today's remaining time).

`+15`, `+30` and `+60` publish `pctrl/cmd/<uid>/bonus` with the UID taken from the
attributes. **Dismiss** publishes `pctrl/cmd/extra_time/dismiss` with the token
and no `value`. Granting clears the request on the console and adds bonus time;
dismissing only clears the request. The console never grants anything
automatically.

### Confirmation and failures

The dashboard never assumes that a command worked:

1. It publishes the command with `qos: 0, retain: false`.
2. It shows **“Sent ..., waiting for the console state...”**.
3. It waits for a **changed retained state** for the same field.
4. When the state arrives, it shows **“Confirmed by the console: ...”**.
5. If no relevant state changes within **3 seconds**, it warns:
   “No state change after 3 s. Check the bridge token and Admin > Remote
   settings on the console.”

The control is restored to the last known state after a timeout, so the page
never displays an unconfirmed value as if it were the console state.

A state change does not prove *which* MQTT client caused it; it only proves that
the console now reports the requested value. There is no per-command ACK in the
bridge protocol.

## Commands used by the dashboard

With the default base topic. Every payload is a JSON object that includes the
bridge token. The dashboard never logs the payload.

| Topic | Payload | Meaning |
|---|---|---|
| `pctrl/cmd/<uid>/limit` | `{"token":"...","value":120}` | Daily limit, 0–1440 |
| `pctrl/cmd/<uid>/start` | `{"token":"...","value":"07:00:00"}` | Earliest play time |
| `pctrl/cmd/<uid>/bedtime` | `{"token":"...","value":"21:30:00"}` | Bed time |
| `pctrl/cmd/<uid>/bonus` | `{"token":"...","value":15}` | Grant 15, 30 or 60 minutes for today |
| `pctrl/cmd/extra_time/dismiss` | `{"token":"..."}` | Dismiss the pending extra time request |

The dashboard subscribes to:

- `<base_topic>/availability` (`online` / `offline`, retained, last will);
- `<base_topic>/state/#` (retained state, including the request attributes).

Commands are published at QoS 0 with the retain flag **off**. The bridge ignores
retained commands: a retained “add 15 minutes” would be replayed every time the
console reconnects. Discovery and state topics remain retained.

## Demo mode

Open:

```
tools/mqtt-dashboard.html?demo=1
```

or use the **Try demo** button. Demo mode:

- never opens a network connection and never calls `mqtt.connect`;
- loads one fake user (`Luis`, UID `1234:5678`), a pending extra time request,
  a running game and fake header values;
- simulates commands locally after a short delay, including the confirmation
  flow, so the banner, the cards and the timeout messages can be checked;
- clearly marks the page with a **Demo mode** badge, a notice and a `[Demo]`
  browser title;
- does not save the connection settings or a token.

Use **Exit demo** to return to the connection screen. The `?demo=1` parameter is
removed from the URL when the browser allows it. Demo mode is intentionally
usable without a broker, so the page can also be opened directly from disk for a
screenshot.

## Security

The dashboard is a privileged MQTT client: the bridge token lets it change the
parental-control settings and grant play time. Treat it like the Home Assistant
dashboard.

- **Keep the broker on the LAN.** Do not expose the WebSocket listener to the
  Internet. The bridge itself has no TLS and the sysmodule has a 512 KB heap;
  the security model is a trusted local network, not the public Internet.
- **Use a dedicated broker account for the dashboard** and ACLs. A minimal
  policy for a dashboard account is read on `pctrl/state/#` and
  `pctrl/availability`, and write on `pctrl/cmd/#`. The console account needs
  read on `pctrl/cmd/#`, write on `pctrl/#` and write on the discovery prefix
  used by `bridge.json`. Restrict every other client too. A complete commented
  example is in [`tools/mosquitto-websocket.conf`](mosquitto-websocket.conf).
- **The token is not protected by the broker ACLs beyond topic access.** The
  bridge embeds the token in the retained Home Assistant discovery payload and
  every command payload contains it. Any client allowed to read the discovery
  topics or `pctrl/cmd/#` can read it. If the token leaks, change it in
  `bridge.json`; the bridge reloads the file automatically.
- **Use TLS (`wss`) when the page or the network is not fully trusted.** The
  browser must trust the certificate; there is no “ignore certificate” option.
  A `wss` connection from an HTTPS page is required (mixed content is blocked).
  TLS protects the browser↔broker hop only. The console↔broker connection stays
  plain MQTT: the bridge does not implement TLS.
- **The token and broker password are stored in `localStorage` in clear text**
  after Connect. Use **Clear saved settings** on shared devices. Do not use a
  browser profile that syncs extensions or storage to an untrusted account.
- **The page has no login of its own.** Anyone who can open it, use the browser
  profile and press Connect can control the console. Lock the device or use a
  separate browser profile.
- **The admin PIN is never used or published by this page.** The dashboard cannot
  change the PIN, the blacklist or other overlay-only settings. The play rules
  remain enforced by the sysmodule's monitor, not by the dashboard.
- **Remote management is an explicit opt-in.** Commands fail unless
  `remote_management: true` and the token is valid, even if the dashboard can
  connect to the broker.
- **No token in URLs.** The demo URL only contains `?demo=1`; the token is never
  appended to a URL, an event log line or a page title.
- **All dynamic values are rendered with `textContent`.** Nicknames, UIDs, game
  titles and MQTT payloads cannot inject HTML. The page does not use `eval` or
  inline event handlers.

## Limitations

- **No background push.** The dashboard only updates while the tab is open and
  connected. Closing the tab, locking the phone or suspending the browser stops
  the MQTT connection. For notifications when nobody is looking at the page, use
  the relay described in [Notifications and approval without Home Assistant](../docs/notifications.md)
  (Node-RED + ntfy/Telegram), or Home Assistant with
  [`ha/extra-time-request.yaml`](../ha/extra-time-request.yaml). A standalone
  relay/notifier is a separate component; this page deliberately has no backend.
- **No command ACK.** QoS 0 has no acknowledgement, and the bridge protocol has
  no command result topic. “Confirmed” means the retained state changed within
  3 seconds. A command can still have been applied even when the timeout warning
  appears; refresh the state by keeping the page connected.
- **QoS 0 is not queued for a sleeping console.** The broker accepts the publish,
  but the console's QoS 0 subscription does not receive messages while it is
  offline or asleep. A grant or dismiss sent to a sleeping console is lost. The
  console is normally awake when an extra time request is made, but do not rely
  on off-line delivery.
- **The console is often offline while asleep.** The bridge publishes the last
  will `offline`; the page disables commands and keeps the last known state.
  This is normal. The state is fresh again when the console wakes and
  republishes retained values.
- **State updates are periodic.** The bridge publishes changed state
  immediately after a command (within its polling loop) and a full snapshot
  every `state_interval_seconds` (30 seconds by default). A slow or busy
  sysmodule can take longer than 3 seconds; if so, the timeout warning is normal
  and the next retained state will still update the card.
- **Nicknames are only available from request attributes.** There is no
  per-user nickname topic. Use Home Assistant if you want names everywhere, or
  set a local name in this browser.
- **One base topic per page.** If several consoles are in use, open one
  dashboard per console/base topic or extend the page. There is no console
  selector.
- **Only the current day is shown.** No history chart, sessions or weekly
  totals. Those are available through the overlay/history and Home Assistant.
- **The event log is in memory only.** It keeps the last 300 entries and is
  cleared by a reload; use the broker or sysmodule logs for durable history.
- **Same-origin storage.** `localStorage`, and therefore the saved token, is
  specific to the address used to open the page. Opening `file://` pages can be
  restricted by the browser; serve the page over HTTP for reliable persistence.
- **Browser TLS policy applies.** A self-signed certificate for `wss` is
  rejected unless the device trusts the certificate authority. The page cannot
  bypass it.
- **No backend security headers, proxy or rate limiting.** This is a static file.
  Put it behind a trusted local web server if those matter, but do not expose it
  publicly.

## Troubleshooting

| Symptom | Check |
|---|---|
| “Cannot reach the broker” / WebSocket connection failed | The host and port are reachable from the phone/computer; the broker has a WebSocket listener; the port is open in the firewall; the page is not HTTPS while using `ws://`. Home Assistant Mosquitto app: use 1884 (ws) or 8884 (wss). |
| “Console offline” while the broker is connected | The console is asleep or the bridge is stopped. Wake it and wait for `online`. The bridge cannot answer while asleep. |
| Broker connected but no users | The **Base topic** differs from `base_topic`; the console is awake and the bridge is enabled; subscribe to `pctrl/#` in a generic MQTT client to see retained topics. |
| “Invalid token format” | Use 16–128 characters from `A-Z a-z 0-9 . _ -`, not a public example. The token in the page must equal `token` in `bridge.json`. |
| Command says “sent” then times out | **Admin → Remote settings → Allowed** on the console; the token is correct; the console is awake; the bridge log (`sdmc:/config/parental_control/sysmodule.log`) shows the command. |
| Buttons are disabled although the console is online | No token, an invalid token, or a pending command for that control. Wait for the 3-second confirmation/timeout. |
| The extra time banner is missing | No pending request; the request expired after 30 minutes; the console is offline. GRANTed requests clear immediately. |
| Extra time request visible but no nickname | The attributes topic was empty or had no `nickname`; the UID is still usable. |
| TLS error in the browser | The certificate must be trusted by the device; do not use a self-signed certificate unless it is installed as trusted. A `wss` page requires `wss`/HTTPS-compatible setup. |
| Saved settings disappeared | The page was opened from a different origin/port/path; `localStorage` is per origin. |
| Demo works but real state does not | Demo never contacts a broker. Follow the connection checks above; use the event log for the actual error. |

## Validation and version

- Dashboard version: **1.0.0** (shown in the footer).
- MQTT.js: **5.16.1**, vendored from the official npm package
  (`https://registry.npmjs.org/mqtt/-/mqtt-5.16.1.tgz`,
  `dist/mqtt.min.js`).
- File size of `vendor/mqtt.min.js`: 340,797 bytes.
- SHA-256 of `vendor/mqtt.min.js`:
  `75873D04A6400BBBAC093B3602CAF06F44ED92EE032925E1F4F21C03EBA05A4E`.
- License: MIT, copied from the package (`vendor/mqtt.LICENSE`). The minified
  bundle also carries the license comments of its bundled dependencies at the
  end of the file.

The dashboard is static; there is no compilation step. If the HTML is edited,
reload the page and check the browser console. The bridge protocol itself is
documented in [`docs/home-assistant.md`](../docs/home-assistant.md).

### Demo and screenshots

`?demo=1` (or **Try demo**) is the supported way to review the layout without a
console. It renders one user, a pending extra time request and fake header
values, and simulates the command confirmation flow. It is marked as demo in the
page and never contacts a broker, so it is safe to use for documentation
screenshots.
