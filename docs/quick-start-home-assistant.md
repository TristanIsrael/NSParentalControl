# Quick start: grant play time from Home Assistant

This checklist takes a console from nothing to "the parent grants play time
from the phone, without touching the Switch". Each step ends with a check; do
not go to the next step until it passes. The reference documentation is
[`home-assistant.md`](home-assistant.md) (bridge, entities, topics) and
[`test-plan.md`](test-plan.md) (test IDs quoted below).

## Prerequisites

- A Nintendo Switch running Atmosphère, with
  [Ultrahand Overlay](https://github.com/ppkantorski/Ultrahand-Overlay)
  (notifications enabled).
- Home Assistant **2026.5 or later** with the
  [Companion app](https://companion.home-assistant.io/) on the parent phone.
- The console and Home Assistant on the **same LAN**.

## 1. Get the release files

- Download the `nsparentalcontrol` artifact of the latest green GitHub Actions
  build of the branch (Actions → Build → the run → Artifacts), or build locally
  (see `Readme.md` → *Build and install*).
- The archive contains the `dist/` tree to copy to the SD card root:

```
atmosphere/contents/4200000000003103/exefs.nsp
atmosphere/contents/4200000000003103/toolbox.json
atmosphere/contents/4200000000003103/flags/boot2.flag
switch/.overlays/parental_control.ovl
config/parental_control/bridge.json.example
```

## 2. Install on the console

1. Copy the files above to the SD card (USB/MTP or card reader) and reboot.
2. Open the overlay (Ultrahand) → Parental Control.
3. **Change the admin PIN** (default `A A A A`) in the admin menu.
4. Set a short daily limit for a test user and play until it is used up.

Check: the game is closed at the limit, and
`/config/parental_control/sysmodule.log` exists and has no error loop
(test plan sections A, B, D, G, I, J).

## 3. Prepare Home Assistant

1. Give the Home Assistant host a **fixed IPv4 address** (DHCP reservation in
   the router). The console does not resolve host names.
2. Install the **Mosquitto broker** add-on and add a dedicated login
   (`pctrl` + a long password) in its configuration; restart the add-on.
3. Settings → Devices & services → add the **MQTT** integration (discovery on,
   prefix `homeassistant`).

## 4. Connect the console (read-only first)

1. Generate a token: 32 random characters from `A-Z a-z 0-9 . _ -`
   (password manager, or `openssl rand -hex 16`).
2. Copy `bridge.json.example` to `/config/parental_control/bridge.json` and
   set `"enabled": true`, `broker_host` (the fixed IPv4), `username`,
   `password` and `token`. Keep `"remote_management": false` for now.
3. Put the SD card back and wake the console; the file is re-read every
   15 seconds.

Check: a `Parental Control` device appears under the MQTT integration with one
set of entities per console user (K1, K2, K3). Changing the daily limit in
Home Assistant snaps back (K4).

## 5. Allow remote management

On the console: Admin → `Remote settings` → `Allowed`.

Remote commands need **all three**: `"enabled": true`, a valid token, and this
console opt-in.

Check: changing the daily limit in Home Assistant is applied on the console
(K5); `+15` adds 15 minutes for today (K6).

## 6. Dashboard, grant script and phone notification

1. Dashboard: paste [`ha/dashboard.yaml`](../ha/dashboard.yaml) in a dashboard
   (raw configuration editor) and replace `1234_5678` with each child's UID
   (visible in the entity ids).
2. Script: add [`ha/grant-bonus-script.yaml`](../ha/grant-bonus-script.yaml)
   (`script.pctrl_grant_bonus`). It presses the bonus button, waiting up to
   2 hours for the console to come back online when it sleeps.
3. Automation: add [`ha/extra-time-request.yaml`](../ha/extra-time-request.yaml)
   and replace `mobile_app_REPLACE_ME` with the notify service of the parent
   phone.

Check, with a game running:

- The child opens the overlay → `Request extra time`; the phone shows a
  notification with `+15 min`, `+30 min`, `+60 min` and `Dismiss` (L1).
- Pressing `+30 min` adds 30 minutes and the console shows
  `Extra play time granted` (L2, L3).
- Pressing `Dismiss` clears the request (L4); without an answer, the request
  expires after 30 minutes (L5).

## What to know in daily use

- **Sleeping console**: it is offline. A grant from the notification or
  through `script.pctrl_grant_bonus` waits for the console to wake up; a
  dashboard button pressed while it sleeps is lost (MQTT QoS 0).
- **Bed time**: a bonus only extends the daily limit. After the bed time,
  change the child's bed time entity instead (L12).
- **Security**: keep the broker on the LAN only (never exposed to the
  Internet), use the dedicated `pctrl` login, and keep the admin PIN secret.
  See *Security* in [`home-assistant.md`](home-assistant.md).
