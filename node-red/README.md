# Node-RED relay for extra time requests

[`extra-time-request.json`](extra-time-request.json) is a Node-RED flow that
subscribes to the MQTT bridge, detects a pending extra time request and sends a
notification through [ntfy](https://ntfy.sh/). It is a standard Node-RED export
(a JSON array of nodes: the tab, its nodes and the MQTT configuration node), not
a wrapper object. It is **notification-only by default**: the parent grants or
dismisses the request from the dashboard (Home Assistant or
[`tools/mqtt-dashboard.html`](../tools/mqtt-dashboard.html)) or from the
optional approval endpoint described below.

The complete design, security model and installation steps are in
[`docs/notifications.md`](../docs/notifications.md). This file is the short
version.

## Requirements

- Node-RED 3.1 or later, on the same LAN as the MQTT broker (Raspberry Pi, NAS,
  Docker, or the Home Assistant community add-on).
- A broker account that can read `pctrl/state/#`. The relay only needs to write
  `pctrl/cmd/#` when direct approval is enabled.
- The ntfy application on the parent phone, subscribed to a topic.
- NS Parental Control 2.6.0 or later with the bridge enabled, a valid token,
  `remote_management: true` and a reachable broker.

## Import

1. Node-RED: **Menu → Import**.
2. Select the file or paste its content, choose **Import to new flow**, then
   **Import**.
3. Open the **pctrl broker** configuration node and set the LAN address, the
   port and the relay account (Security tab). Do not use the console account.
4. Set the `NTFY_URL` environment variable to your topic URL, for example
   `https://ntfy.sh/your-long-random-topic`.
5. **Deploy**.

The HTTP request node has an empty URL on purpose: the function builds it from
`NTFY_URL` and refuses to send while the variable is missing or contains
`REPLACE_ME`. Importing the flow therefore cannot publish family data to a
placeholder topic.

## Environment variables

| Variable | Required | Meaning |
|---|---|---|
| `NTFY_URL` | yes | Topic URL, e.g. `https://ntfy.sh/your-topic` |
| `NTFY_TOKEN` | no | ntfy access token, sent as `Authorization: Bearer ...` |
| `DASHBOARD_URL` | no | URL opened when the notification is tapped (`Click`) |
| `PCTRL_TOKEN` | optional branch | Bridge `token` from `bridge.json` |
| `PCTRL_RELAY_TOKEN` | optional branch | Separate token checked by the approval endpoint |

Set them in the container environment (`docker run -e` or `--env-file`), in the
service unit, or in `settings.js`. Do not put secrets in the flow JSON: the
export contains none.

## Topics

| Topic | Direction | Use |
|---|---|---|
| `pctrl/state/extra_time_request` | subscribe | `ON` / `OFF` |
| `pctrl/state/extra_time_request/attributes` | subscribe | `uid`, `nickname`, `pending_minutes`, `remaining_minutes` |
| `pctrl/cmd/<uid>/bonus` | publish (optional branch) | `{"token":"...","value":15}` |
| `pctrl/cmd/extra_time/dismiss` | publish (optional branch) | `{"token":"..."}` |

`<uid>` keeps the colon form (`1234:5678`). Commands are published at QoS 0 with
no retain flag. If `base_topic` is not `pctrl`, edit the two MQTT input nodes;
the function matches the topic suffix.

## How the notification is built

The join node pairs the two retained topics in a two-second window. The function
only acts when the state is `ON` and the attributes carry a `uid`, so the
attributes update that increments `pending_minutes` every minute does not notify
again. The text contains the nickname, the UID, the request age and the
remaining minutes. The request itself expires after 30 minutes and only one
request can be pending at a time, so a relay restart at worst re-sends one
notification for the retained `ON`.

## Optional approval from the notification

The bottom of the flow contains a **disabled** branch:

- `POST /pctrl/extra-time`
- `?action=bonus&uid=1234%3A5678&minutes=15` or `?action=dismiss`
- `Authorization: Bearer <PCTRL_RELAY_TOKEN>`

The function publishes the corresponding MQTT command with `PCTRL_TOKEN` and
rejects a missing token, a placeholder, an invalid UID and anything other than
15, 30 or 60 minutes. It can only publish the two extra time commands.

Enable the HTTP input, the function and the MQTT output only after setting both
environment variables. For ntfy, the `http` action is executed by the phone, so
the phone must reach the relay (same LAN or VPN). The relay token appears in the
notification: use a self-hosted ntfy and a dedicated relay token, never the
bridge token and never the public `ntfy.sh`. The public service is better used
with a `view` action that opens the dashboard.

## Test

1. Select **Request extra time** on the console while a game is running.
2. The **Notification text** debug node shows the message and the phone receives
   it.
3. Grant +15 minutes from the dashboard. The console shows
   `Extra play time granted: 0h 15mn` and the state returns to `OFF`.
4. Request again and dismiss it to check the other path.

If nothing arrives, check the Node-RED debug pane, the `NTFY_URL` value, the
broker ACL and the two MQTT input topics. The full troubleshooting table is in
[`docs/notifications.md`](../docs/notifications.md#troubleshooting).
