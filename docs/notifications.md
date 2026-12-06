# Notifications and approval without Home Assistant

An extra time request is the only event of NS Parental Control that needs a
parent quickly: a child is blocked and waits for an answer. The Home Assistant
integration described in [home-assistant.md](home-assistant.md) is the reference
setup, but it is optional. This page compares the other ways to be notified and
to approve a request, and describes the recommended relay architecture
implemented by [`node-red/extra-time-request.json`](../node-red/extra-time-request.json).

The console is unchanged by this page: it only publishes MQTT on the LAN,
enforces the play rules itself, and never talks to ntfy, Telegram or an e-mail
server. The relay described below runs on an always-on host on the same LAN (a
Raspberry Pi, a NAS, or the Home Assistant machine); ntfy and Telegram are
external services reached over HTTPS.

## What the console publishes

The complete topic and payload reference is [mqtt-api.md](mqtt-api.md). The
extra time request uses four topics:

| Topic | Direction | Payload | Retained |
|---|---|---|---|
| `pctrl/state/extra_time_request` | console → broker | `ON` / `OFF` | yes |
| `pctrl/state/extra_time_request/attributes` | console → broker | `{"uid":"1234:5678","nickname":"Luis","pending_minutes":3,"remaining_minutes":0}` or `{}` | yes |
| `pctrl/cmd/<uid>/bonus` | relay → console | `{"token":"...","value":15}` | **no** |
| `pctrl/cmd/extra_time/dismiss` | relay → console | `{"token":"..."}` | **no** |

`<uid>` is the account UID in its colon form (`1234:5678`), not the underscore
form used in Home Assistant entity ids (`1234_5678`). The `uid` attribute uses
the colon form too, so it can be copied directly into a command topic.

`bonus` accepts an integer from 1 to 240 minutes. The Home Assistant buttons and
the examples in this page use 15, 30 and 60. The `dismiss` command has no user
segment and clears the request whoever asked. Neither command carries a
duration decision automatically: a notification never grants anything by itself.

### Request lifecycle

- A child selects **Request extra time** in the overlay while a game is running.
  The request is stored in the sysmodule memory and published immediately
  (`ON` plus the attributes in the same state update).
- Only **one request can be pending**, whatever the console user. A second
  request is refused and the overlay keeps showing `Waiting for approval`.
- The request **expires after 30 minutes**. There is no cooldown: a child can
  ask again as soon as the previous request was granted, dismissed or expired.
- A reboot or a sysmodule restart **drops** the request. The granted bonus
  minutes are persisted for the current day, but the request is not.
- `pending_minutes` is the age of the request (0 to 29) and
  `remaining_minutes` is the time left today (daily limit + bonus − used, never
  negative). Both are informational; the parent chooses the duration.
- When no request is pending, the state is `OFF` and the attributes topic is
  `{}`. Both topics are retained, so a relay that starts later sees the last
  known state.

### Conditions and command rules

The request only exists when the whole chain works: `enabled: true` in
`bridge.json`, a valid token, `remote_management: true` and a reachable broker.
Granting and dismissing need the same conditions, because they are normal bridge
commands:

- The token is required on every command and is verified by the sysmodule.
- Commands must **not** be published with the retain flag. A retained command
  is replayed when the console subscribes (typically when it wakes up) and the
  bridge deliberately ignores it.
- Commands are published at **QoS 0**. A command sent while the console is
  asleep or offline is not queued and is lost.
- The bridge token authorizes **every** command (daily limit, bed time, earliest
  play time, on/off, bonus, dismiss). It cannot be scoped to extra time. Keep it
  in the relay, not in the notification service.

## Options at a glance

| Option | Notification | Approval | Main constraint |
|---|---|---|---|
| Home Assistant mobile app | Companion app push, using [`ha/extra-time-request.yaml`](../ha/extra-time-request.yaml) | HA app or the Lovelace dashboard | Requires Home Assistant and a reachable HA URL |
| Static dashboard (`tools/mqtt-dashboard.html`) | None | Buttons in the page | Page must stay open; broker needs MQTT over WebSockets |
| Browser notifications | Web Notifications from the open page | Same page | Tab open, secure context, limited mobile support |
| ntfy | HTTP POST from the relay to a topic | Dashboard, or action buttons → relay | Topic URL and app; a public server sees the text |
| Telegram | Bot API message | Dashboard, or inline keyboard → relay | Bot, chat id, relay; Telegram sees the text |
| Node-RED | Not a channel; it is the relay that drives the others | Optional HTTP endpoint | Always-on host |
| E-mail | SMTP from the relay | Link to the dashboard | Delay, spam filters, mail credentials |

### Home Assistant mobile app

This is the existing setup and the best option when Home Assistant is already
running. The automation in [`ha/extra-time-request.yaml`](../ha/extra-time-request.yaml)
sends an actionable notification to the companion app when
`binary_sensor.pctrl_extra_time_request` turns `on`: the parent grants
`+15`/`+30`/`+60` minutes or dismisses the request from the notification
buttons (through `script.pctrl_grant_bonus` of
[`ha/grant-bonus-script.yaml`](../ha/grant-bonus-script.yaml)), or with the
buttons of [`ha/dashboard.yaml`](../ha/dashboard.yaml) or the device page. The
console needs no change.

The weak point is availability: the phone must reach Home Assistant (Nabu Casa,
a VPN, or the LAN), and Home Assistant must be running. When Home Assistant is
down, the request is still visible on the console but nobody is notified.

### Static dashboard

[`tools/mqtt-dashboard.html`](../tools/mqtt-dashboard.html) is a single HTML page
that talks to the broker directly over MQTT/WebSockets. It can display the live
request and publish the same `bonus` and `dismiss` commands. It needs no server
and no account beyond a broker login, which makes it a good zero-install
approval screen on a tablet or a phone on the LAN.

It has no push channel: the page must be open (and the tablet must stay awake)
to notice a request. It also needs an MQTT/WebSockets listener on the broker
(`listener 9001` + `protocol websockets` in Mosquitto), and the bridge token has
to be entered in the page to publish commands. Keep the page on the LAN, use a
dedicated read/write broker account, and remember that the token stored by the
browser is another copy of the shared secret.

### Browser notifications

The Web Notifications API is a browser feature, not a service. The static
dashboard shipped in `tools/` does not use it today; a few lines added to a copy
of the page can show a desktop notification while the page is open. It is useful
on a kitchen tablet that already runs the dashboard, but it is not a push
service:

- the tab must stay open; closing it stops the notifications;
- the page must be served from a secure context (HTTPS, or `localhost`) for the
  permission prompt to work in current browsers;
- mobile support is limited and usually requires installing the page as a PWA,
  which the static file is not.

Use it as a convenience on top of the static dashboard, not as the only alert.

### ntfy

[ntfy](https://ntfy.sh/) is a small push notification service with Android, iOS
and desktop applications. The relay publishes an HTTP POST to a topic URL and
the phone receives a notification. It is the simplest option without Home
Assistant: there is no bot to create and no account is required on the public
server.

- The public `ntfy.sh` server is convenient but sees the notification text
  (nickname, UID, remaining minutes). Use a long random topic (the topic is the
  password) or self-host the server on the LAN.
- The `Actions` header can add up to three buttons. The `http` action is
  executed by the phone, so it can call a relay on the same LAN or VPN. This is
  the optional direct-approval path described below.
- A self-hosted ntfy can be restricted to the LAN and reached over HTTPS through
  a reverse proxy; the console never talks to it.

### Telegram

A Telegram bot can send the message and receive an inline keyboard callback.
The relay uses the Bot API (`sendMessage`) and the callback query, then
publishes the MQTT command. Telegram works from anywhere, not only on the LAN,
and the callback needs no inbound port if the bot uses long polling (the
`node-red-contrib-telegrambot` package does).

The trade-offs are a bot to create and maintain, a chat id to configure, and the
fact that Telegram's servers see the message. Restrict the flow to the parent's
chat id, keep the bot token in the relay, and never put the bridge token in the
callback data.

### Node-RED

Node-RED is not a notification channel: it is the local relay that subscribes to
the broker, formats the message and calls ntfy, Telegram or an SMTP server. It
also hosts the optional approval endpoint. It runs well on a Raspberry Pi (about
200 MB of RAM), in Docker on a NAS, or as the Home Assistant community add-on.

The flow shipped with this repository is notification-only by default. It can be
extended with an approval endpoint, but the approval itself can also stay in the
dashboard or Home Assistant.

### E-mail

An SMTP node in Node-RED can send the request to a mailbox. It is useful as an
archive or as a fallback when push notifications are blocked, but e-mail is
delayed, may be classified as spam, and has no action buttons. Approval is a
link to the dashboard or to the relay endpoint. The SMTP password belongs in the
relay's secret store, never in the flow export.

## Recommended architecture

```
                 LAN only                                 Internet / push
┌──────────────┐   MQTT 1883   ┌──────────────┐   HTTPS    ┌──────────────┐
│ Switch       │◄─────────────►│ Mosquitto    │            │ ntfy.sh or   │
│ sysmodule    │  pctrl/#      │ (no port     │            │ self-hosted  │
└──────────────┘               │  forwarding) │            │ ntfy         │
                               └──────┬───────┘            └──────┬───────┘
                                      │ MQTT                      │ push
                               ┌──────▼───────┐                   │
                               │ Node-RED     │───────────────────┘
                               │ relay        │   HTTP POST
                               │ (token here) │
                               └──────┬───────┘
                                      │ optional HTTP-in
                                      │ (approval action)
                               ┌──────▼───────┐
                               │ parent phone │
                               │ or tablet    │
                               └──────────────┘
```

1. The console keeps its single outbound MQTT connection to the LAN broker. It
   has no TLS and no inbound port; this does not change.
2. The relay subscribes to `pctrl/state/extra_time_request` and
   `pctrl/state/extra_time_request/attributes` with a **read-only** broker
   account for the state topics.
3. When the state is `ON`, the relay formats a notification and sends it to
   ntfy or Telegram over HTTPS. The bridge token is not part of the message.
4. The parent approves in the dashboard (Home Assistant or the static page) or,
   optionally, with a button on the notification. The button calls the relay,
   and the relay publishes `pctrl/cmd/<uid>/bonus` or
   `pctrl/cmd/extra_time/dismiss` with the bridge token it holds.
5. The sysmodule applies the command through the same helpers as the overlay,
   clears the request and shows `Extra play time granted: ...` or
   `Extra time request dismissed` on the console.

The relay is deliberately the only component that needs the bridge token for
approval: the notification service never sees it. The console trusts every
command that carries the token, so the relay must be treated as a trusted
device. The static dashboard is the only other place where the token may be
stored, and it stays in the browser.

## Security

- **Keep the broker on the LAN.** The console cannot do TLS (the 512 KB heap of
  the sysmodule cannot host a TLS stack), so the broker credentials and the
  bridge token travel in clear text on the LAN. Never forward port 1883 (or the
  WebSockets port 9001) from the Internet. Use a VPN such as WireGuard or
  Tailscale when you need to reach the LAN remotely.
- **Use separate broker accounts.** Start from the ACL blocks in
  [`tools/mosquitto-websocket.conf`](../tools/mosquitto-websocket.conf): the
  console reads/writes `pctrl/#` and writes its discovery topic; the relay only
  reads `pctrl/state/#` and writes `pctrl/cmd/#`; the dashboard reads the state
  and, when it is allowed to approve, writes `pctrl/cmd/#` too. Do not share one
  account. The relay only needs the command write permission when direct
  approval is enabled.
- **The bridge token is a master secret for remote changes.** It is stored in
  clear text in `bridge.json` and embedded in the retained Home Assistant
  discovery payload (the command templates contain it), so any client that can
  read `homeassistant/#` or the SD card can read it. Restrict the broker topics,
  use a dedicated console account, and rotate the token in `bridge.json` if it
  leaks. The token cannot be restricted to extra time: it also changes limits,
  bed time, play start and the on/off switch.
- **Never send the bridge token to ntfy or Telegram.** The notification text,
  headers and action buttons must not contain it. The relay reads it from its
  environment (Node-RED `env.get("PCTRL_TOKEN")`, a systemd
  `EnvironmentFile`, or a Docker `--env-file`) and adds it only to the MQTT
  command.
- **The approval endpoint has its own token.** Use a second random value
  (`PCTRL_RELAY_TOKEN`) for the HTTP endpoint. It is not the bridge token, it
  has no effect on the console, and it can be rotated without touching the SD
  card. The endpoint must reject a missing or wrong token.
- **ntfy:** the public server stores the message for 12 hours and the topic is
  the only access control. Use a random topic of at least 32 characters, or
  self-host. If you use an access token, keep it in the relay, not in the flow
  export. The HTTPS connection protects the transport; it does not protect the
  message from the service operator.
- **Telegram:** the bot token gives full control of the bot. Keep it in the
  relay, restrict the flow to the parent's chat id, and remember that Telegram
  sees the message. Do not put the bridge token or the relay token in the
  callback data.
- **Browser dashboard:** the page needs the bridge token to publish commands.
  Keep it on a trusted device, prefer a read-only view, and clear the browser
  storage when the device is shared.
- **Never expose Node-RED (1880) or ntfy without authentication.** For remote
  approval, prefer a VPN over publishing an HTTP endpoint. The ntfy `http`
  action is executed by the phone, so the phone must be able to reach the relay;
  a public ntfy topic alone does not make the relay reachable.
- The admin PIN is never published over MQTT and cannot be changed remotely.
  No notification can change it.

## Limitations

- The request lives in the sysmodule memory: a reboot, a sysmodule restart or a
  crash drops it. It expires after 30 minutes. Only one request can be pending
  at a time.
- State and attributes are retained, but the publications are **QoS 0**. If the
  broker is unreachable when the request is made, the request stays on the
  console and is published when the bridge reconnects (if it is still pending).
- The command is QoS 0 and is not queued while the console is asleep. A grant or
  a dismiss sent after the console went to sleep is lost. The request is made
  while a game is running, so answer while the console is awake.
- A relay that is down misses the request. On restart it receives the retained
  `ON` and attributes and notifies then (if the request is still pending). This
  can produce one duplicate notification per relay restart or broker reconnect;
  the request is unique, so the duplicate is bounded. While the console sleeps,
  the retained values are the last published ones, so a relay started during
  that time can notify for a request that has already expired; the request age
  in the message makes that visible.
- The attributes change every minute while the request is pending
  (`pending_minutes` increments). The bridge checks the values every
  `state_interval_seconds` and republishes only the topics that changed. The
  example flow pairs the two topics and only notifies on the `ON` transition,
  not on every attribute update.
- ntfy and Telegram add their own delivery latency and availability. There is no
  delivery guarantee if the phone is offline; ntfy caches messages for 12 hours
  by default and Telegram stores them until they are read.
- The example flow is notification-only. Approval through ntfy/Telegram action
  buttons is an optional extension; without it, use the dashboard, Home
  Assistant, or the manual `mosquitto_pub` command below.
- The relay text is fixed English. The sysmodule i18n does not apply to strings
  generated by Node-RED; edit the function if the household needs another
  language.
- The notification shows the request age at the time it was sent. The request
  can expire while the notification is still visible.

## Relay installation

The example uses **ntfy** because it needs no bot and no account on the public
server. Telegram is described as an alternative at the end. The relay can run on
the same machine as the broker or on another always-on host.

### 1. Broker

If Home Assistant already provides the Mosquitto broker, skip the installation
and create a **new account for the relay** in the add-on configuration. The
add-on UI does not expose per-topic ACLs, so use a dedicated account and do not
reuse the console account.

On a Raspberry Pi or a NAS with Debian/Ubuntu, install the broker and its
clients if needed:

```bash
sudo apt install mosquitto mosquitto-clients
```

Then start from
[`tools/mosquitto-websocket.conf`](../tools/mosquitto-websocket.conf): it
contains a complete LAN listener, the WebSockets listener used by the static
dashboard, and the ACL blocks for the console and the dashboard. Copy the
settings to `/etc/mosquitto/conf.d/pctrl.conf` (or follow the header of that
file) and create the accounts:

```bash
# -c creates the file: drop it when /etc/mosquitto/passwd already exists.
sudo mosquitto_passwd -c /etc/mosquitto/passwd pctrl-console
sudo mosquitto_passwd /etc/mosquitto/passwd pctrl-relay
sudo mosquitto_passwd /etc/mosquitto/passwd pctrl-dashboard
```

Add the relay to `/etc/mosquitto/acl`:

```conf
user pctrl-relay
topic read pctrl/state/#
topic write pctrl/cmd/#
```

If you keep the flow notification-only and never enable the optional approval
branch, remove the `topic write` line: the relay then cannot change anything on
the console. Add it back when you enable direct approval.

The console and dashboard blocks are already in the example file; do not give
the relay more topics than these two lines. Restart the broker and check the
subscription with the relay account:

```bash
sudo systemctl restart mosquitto
mosquitto_sub -h 192.168.1.10 -u pctrl-relay -P 'relay-password' -t 'pctrl/state/#' -v
```

The WebSockets listener (`9001` in the example) is only needed by the browser
dashboard. Keep it on the LAN like port 1883.

### 2. Node-RED

With Docker on the relay host:

```bash
docker run -d --name node-red --restart unless-stopped \
  -p 1880:1880 \
  -e TZ=Europe/Paris \
  -e NTFY_URL="https://ntfy.sh/REPLACE_ME" \
  -v node-red-data:/data \
  nodered/node-red:latest
```

Replace `NTFY_URL` by your topic URL before starting the container. The flow
refuses the `REPLACE_ME` placeholder. `docker restart` does not change the
environment of an existing container: after editing a value, remove the
container (`docker rm -f node-red`) and run the command again.

Open `http://192.168.1.20:1880`. On Home Assistant OS, install the Node-RED
community add-on instead and open it from the sidebar. The add-on also works on
a Raspberry Pi.

Do **not** forward port 1880 from the Internet. The editor has no user
authentication by default; restrict it to the LAN or put it behind an
authenticated reverse proxy.

### 3. Import and configure the flow

1. In Node-RED: **Menu → Import**, choose
   [`node-red/extra-time-request.json`](../node-red/extra-time-request.json),
   select **Import to new flow**, then **Import**.
2. Open the **pctrl broker** configuration node and set the broker address
   (`192.168.1.10` in the example), the port and, in the **Security** tab, the
   `pctrl-relay` account. Do not use the console account.
3. Set the `NTFY_URL` environment variable to the topic URL, for example
   `https://ntfy.sh/8f3c1d2e-...` (a long random topic). This is the value passed
   to the container in step 2; if you started it with the placeholder, recreate
   the container. The HTTP request node deliberately has an empty URL: the
   function reads `NTFY_URL` and refuses to send while it is missing or still
   contains `REPLACE_ME`, so importing the flow cannot publish to a placeholder
   topic by accident.
4. Optional variables:
   - `NTFY_TOKEN`: access token for a protected ntfy topic; sent as
     `Authorization: Bearer ...`.
   - `DASHBOARD_URL`: URL opened when the notification is tapped (the `Click`
     header). Use the Home Assistant dashboard or the static dashboard.
5. **Deploy**. The **Notification text** debug node shows the message before it
   is sent; the **ntfy response** debug node shows the HTTP result.

The flow has two MQTT input nodes (`pctrl/state/extra_time_request` and
`pctrl/state/extra_time_request/attributes`), a join node that pairs them in a
two-second window, a function that only acts on `ON`, and an HTTP request to
ntfy. A notification is sent once per request, not once per minute: the
attributes-only updates are ignored.

If `base_topic` is not `pctrl`, edit the two MQTT input topics. The function
matches the topic suffix, so it does not need to be edited.

### 4. ntfy on the phone

Install the ntfy application, subscribe to the same topic, and send a test
message from the relay:

```bash
curl -H "Title: Test" -d "NS Parental Control relay is running" \
  https://ntfy.sh/8f3c1d2e-...
```

Public `ntfy.sh` is the quickest start. For privacy, run ntfy on the LAN:

```bash
docker run -d --name ntfy --restart unless-stopped \
  -p 8080:80 \
  -v ntfy-cache:/var/cache/ntfy \
  binwiederhier/ntfy serve
```

Then use `http://192.168.1.20:8080/<topic>` in `NTFY_URL`. If the phone must
receive notifications outside the LAN, put ntfy behind an HTTPS reverse proxy
and use `https://ntfy.example.com/<topic>`; keep the broker itself private.

### 5. End-to-end test

1. Start a game on the console and open the overlay.
2. Select **Request extra time**. The request must appear on
   `pctrl/state/extra_time_request` as `ON` and in the Node-RED debug pane.
3. The phone receives the notification with the nickname, UID, request age and
   remaining minutes.
4. Grant +15 minutes from the dashboard or Home Assistant. The console shows
   `Extra play time granted: 0h 15mn`, the state returns to `OFF`, and the
   attributes become `{}`.
5. Request again and dismiss it to check the other path.

### 6. Telegram instead of ntfy

1. Create a bot with **@BotFather** (`/newbot`) and keep its token.
2. Send a message to the bot, then read the chat id from
   `https://api.telegram.org/bot<TOKEN>/getUpdates`.
3. In Node-RED: **Palette → Manage palette → Install**,
   `node-red-contrib-telegrambot`.
4. Replace the HTTP request node with a **telegram sender** node configured with
   the bot, and send `msg.payload` (the same text built by the function).
5. For approval, add a **telegram receiver** node for callback queries. The
   inline keyboard callback data should contain only the action, the UID and the
   minutes (for example `bonus|1234:5678|15` or `dismiss`). The relay validates
   the parent's chat id, then publishes the MQTT command with the bridge token
   from its environment. A callback query is not a secret channel: never put the
   bridge token in it.

The bot token is stored by the Telegram nodes in the Node-RED credential store;
it is not part of the flow export. Restrict the receiver to the parent's chat id,
otherwise anyone who finds the bot can interact with it.

### 7. Approval directly from the notification

The flow file contains a **disabled** optional branch at the bottom: an HTTP
input, a function and an MQTT output. It is notification-only until you enable
it.

1. Set two environment variables on the relay:
   - `PCTRL_TOKEN`: the `token` value from `bridge.json`;
   - `PCTRL_RELAY_TOKEN`: a new random value, different from the bridge token.

   With Docker, put them in an env file read only by the relay service and add
   `--env-file` when the container is created (a `docker restart` does not apply
   a new file; recreate the container):

   ```bash
   # /srv/node-red/pctrl.env, chmod 600
   PCTRL_TOKEN=REPLACE_BRIDGE_TOKEN
   PCTRL_RELAY_TOKEN=REPLACE_RELAY_TOKEN
   ```

   Replace both values: the function refuses a value containing `REPLACE`, so
   the endpoint fails closed until the real secrets are set.

2. Enable the **OPTIONAL: approval endpoint**, **OPTIONAL: authorize + build
   command** and **OPTIONAL: publish pctrl/cmd** nodes (right-click → **Enable**)
   and deploy. The endpoint is `POST http://192.168.1.20:1880/pctrl/extra-time`
   and expects `Authorization: Bearer <PCTRL_RELAY_TOKEN>`.
3. The query parameters are `action=bonus&uid=<uid>&minutes=15` or
   `action=dismiss`. The UID is the colon form from the notification, URL
   encoded (`1234%3A5678`).
4. Test it from the LAN:
   ```bash
   curl -X POST -H "Authorization: Bearer $PCTRL_RELAY_TOKEN" \
     "http://192.168.1.20:1880/pctrl/extra-time?action=bonus&uid=1234%3A5678&minutes=15"
   ```
5. For ntfy, add up to three `Actions` to the notification. The header is built
   by the function that creates the message (`msg.headers.Actions = ...`), using
   the `uid` from the attributes. With a **self-hosted** ntfy on the LAN:
   ```
   Actions: http, +15 min, http://192.168.1.20:1880/pctrl/extra-time?action=bonus&uid=1234%3A5678&minutes=15, method=POST, headers.Authorization=Bearer REPLACE_RELAY_TOKEN, clear=true; http, +30 min, http://192.168.1.20:1880/pctrl/extra-time?action=bonus&uid=1234%3A5678&minutes=30, method=POST, headers.Authorization=Bearer REPLACE_RELAY_TOKEN, clear=true; http, Dismiss, http://192.168.1.20:1880/pctrl/extra-time?action=dismiss, method=POST, headers.Authorization=Bearer REPLACE_RELAY_TOKEN, clear=true
   ```
   Replace `REPLACE_RELAY_TOKEN` on every action. The `http` action is executed
   by the phone, so the phone must be on the LAN or on the VPN. The relay token
   is visible in the notification and stored by ntfy: use this only with a
   self-hosted ntfy and a dedicated relay token, never with the bridge token and
   never on the public `ntfy.sh`.
6. On the public `ntfy.sh`, keep the notification notification-only and use a
   `view` action that opens the dashboard:
   ```
   Actions: view, Open the dashboard, https://home.example.com/parental-control
   ```
   The dashboard performs the actual command, so no secret travels through the
   notification.

The endpoint validates the action, the UID (`high:low`) and the minutes
(15, 30 or 60). It rejects a missing or wrong relay token, and it refuses the
`REPLACE_...` placeholders, so an endpoint enabled too early cannot publish a
command protected by a documented value. It does not accept a limit, a bed time
or an on/off command: the only remote change it can make is the extra time
decision described on this page.

### 8. No relay at all

Without an always-on host, open
[`tools/mqtt-dashboard.html`](../tools/mqtt-dashboard.html) on a tablet or a
phone connected to the LAN, enter the broker URL, a read/write account and the
bridge token, and keep the page open. It is the only approval path in that
setup, so a closed tab means no notification and no approval. The console still
enforces the request timeout.

For a quick manual test, `mosquitto_pub` can publish the same command. Do not
use `-r` (retain): the bridge ignores retained commands.

```bash
mosquitto_pub -h 192.168.1.10 -u pctrl-relay -P 'relay-password' \
  -t 'pctrl/cmd/1234:5678/bonus' \
  -m '{"token":"REPLACE_BRIDGE_TOKEN","value":15}'
```

The token ends up in the shell history and in the process list, so use this only
for testing, not as a daily workflow.

## Flow reference

| Node / variable | Role |
|---|---|
| `pctrl/state/extra_time_request` (MQTT in) | `ON` / `OFF`, QoS 0, retained |
| `pctrl/state/extra_time_request/attributes` (MQTT in) | JSON attributes, QoS 0, retained |
| join | Pairs the two messages in a 2-second window |
| function | Ignores `OFF` and attributes-only updates, builds the text and headers |
| HTTP request | POST to `NTFY_URL` (empty URL in the node; the function sets `msg.url`) |
| `NTFY_URL` | Topic URL, required; the function refuses `REPLACE_ME` |
| `NTFY_TOKEN` | Optional ntfy access token |
| `DASHBOARD_URL` | Optional `Click` header for the notification |
| OPTIONAL HTTP input | `POST /pctrl/extra-time`, disabled by default |
| OPTIONAL function | Checks `PCTRL_RELAY_TOKEN`, builds the MQTT command |
| OPTIONAL MQTT output | Publishes `pctrl/cmd/...`, QoS 0, no retain, disabled by default |
| `PCTRL_TOKEN` | Bridge token, read from the environment by the optional function |
| `PCTRL_RELAY_TOKEN` | Token of the optional HTTP endpoint, read from the environment |

The flow contains no token, password or real topic. The broker credentials are
entered in the Node-RED MQTT configuration node and stored in the Node-RED
credential store; they are not written to the flow JSON.

## Troubleshooting

| Symptom | Check |
|---|---|
| No notification | `NTFY_URL` is set and is not `REPLACE_ME`; the Node-RED debug pane shows the message; the broker account can read `pctrl/state/#`; the two MQTT input topics match `base_topic` |
| Notification repeats every minute | The function is not checking that the state is `ON`, or the join is bypassed; the attributes-only update must be ignored |
| Duplicate notification after a deploy or a broker reconnect | Expected: the state topic is retained and the flow notifies on the retained `ON`. One request produces at most one pending state |
| Notification text shows `undefined` | The attributes MQTT input is not set to parse JSON, or the retained attributes payload is incomplete (check `pctrl/state/extra_time_request/attributes`) |
| Approval button does nothing | The phone is not on the LAN/VPN; the OPTIONAL branch is still disabled; `PCTRL_RELAY_TOKEN` differs; the console is asleep; `remote_management` is off in `bridge.json`; the UID uses the underscore form instead of `high:low` |
| `401` / `503` from the endpoint | `PCTRL_RELAY_TOKEN` or `PCTRL_TOKEN` is missing or wrong; the endpoint compares them with the environment, not with the flow |
| The request stays `ON` after a grant | The command did not reach the console or was published with retain; check the sysmodule log, the broker log and the token. It disappears on its own after 30 minutes |
| `Command rejected ... invalid token` in `sysmodule.log` | The relay uses a different token than `bridge.json`, or the token is missing/invalid |
| ntfy returns `403` / `404` | Wrong topic URL, or a self-hosted ntfy requires an access token; put it in `NTFY_TOKEN` |
| Telegram receives nothing | The bot token/chat id is wrong, or the receiver is not restricted to the parent's chat id |

## References

- [Home Assistant integration](home-assistant.md) — entities, topics, request
  lifecycle and the security model of the bridge.
- [MQTT API](mqtt-api.md) — complete command and state reference.
- [`ha/extra-time-request.yaml`](../ha/extra-time-request.yaml) — Home Assistant
  notification automation.
- [`ha/dashboard.yaml`](../ha/dashboard.yaml) — Home Assistant Lovelace view.
- [`tools/mqtt-dashboard.html`](../tools/mqtt-dashboard.html) — static LAN
  dashboard.
- [`node-red/extra-time-request.json`](../node-red/extra-time-request.json) —
  the importable Node-RED flow.
- [`node-red/README.md`](../node-red/README.md) — short import and configuration
  notes for the flow.
