# Node-RED Flows

## Deployment files

### `bewaeConfigPageFlow.json`
The production flow. Import this into Node-RED on the Pi.

The HTML config page is embedded directly as a template node — no separate file deployment needed.

**Endpoints:**

| Endpoint | Method | Description |
|---|---|---|
| `/bewae-working` | GET | Serves the config web page (HTML embedded in flow) |
| `/bewae/get-backendconfig-full` | GET | Returns the full `full-config.json` |
| `/bewae/save-backendconfig-full` | POST | Replaces the editable config and returns the saved config. Preserves Pi-computed `wm` and server-owned overrides for retained groups. |
| `/bewae/get-config` | GET | Returns config filtered by `?deviceName=` and/or `?fileType=` (used by ESP32) |
| `/bewae/update-wm` | POST | Updates weather multiplier values per plant group (called by Pi scripts) |
| `/bewae/get-ts` | GET | Returns `{ "_ts": "..." }` for `?deviceName=` (used by ESP32 skip-download check) |
| `/bewae/queue-override` | POST | Accepts `{ "deviceName": "garden", "groupKey": "0", "duration": 15 }` for an active group. Returns the pending request with `active`, `duration` (1–300 seconds), and a new `id`. |
| `/bewae/cancel-override` | POST | Accepts `{ "deviceName": "garden", "groupKey": "0", "id": "..." }`. Returns 409 if that request has been replaced, cancelled, or claimed. |
| `/bewae/clear-override` | POST | Accepts `{ "deviceName": "garden", "requests": { "0": "..." } }`. Returns `{ "cleared": { "0": "..." } }` containing only the requests the device successfully claimed. |

All config mutations run in a single Node-RED process and replace the config file atomically. Use the API for writes so changes made by the UI, the ESP32, and Pi scripts keep their order. The file lives at `/data/bewae/full-config.json` inside the container. If your mount path differs, change `configPath` in the Config API function. A missing file starts the setup page with an empty config. An unreadable or malformed existing file produces an HTTP error and is preserved.

Import the new flow and reload the page before updating the ESP32 firmware. Queued legacy requests receive an ID and can be claimed by the new firmware. Water Now waits for the new firmware during a staged upgrade. A device claims the exact request before storing the duty. If the reply or local write fails, the request may go undelivered. A cancellation affects only a pending server request.

**Timestamp timezone:** `_ts` values are generated from the flow/tab environment variable `BEWAE_TIMEZONE`.
The default is `Europe/Vienna`. Values are IANA timezone names, not numeric offsets, so daylight saving time is handled automatically.

Examples:

| City/region | `BEWAE_TIMEZONE` | Example summer offset |
|---|---|---|
| Vienna / Berlin / Madrid | `Europe/Vienna` or `Europe/Berlin` or `Europe/Madrid` | `+02:00` |
| London | `Europe/London` | `+01:00` |
| New York | `America/New_York` | `-04:00` |
| UTC | `UTC` | `+00:00` |

Generated timestamps look like `2026-05-07T14:09:31+02:00`. If two writes happen in the same second, a suffix like `~1` is appended.

---

### `bewae-config.html`
Source for the config web page. Edit this file, then re-run `build_flow.py` to embed the updated HTML into `bewaeConfigPageFlow.json`.

---

## Build tooling

### `build_flow.py`
Reads `bewae-config.html` and generates `bewaeConfigPageFlow.json` with the HTML embedded as a template node. Run from the repo root:

```bash
python node-red-flows/build_flow.py
```

To build for a different timestamp timezone:

```bash
python node-red-flows/build_flow.py --timezone Europe/London
```

Run the local flow and browser regression tests with `node node-red-flows/test_config_api.js`.

---

## Security & network assumptions

This system is designed for use on a **trusted local network (LAN) only**.

- API endpoints have **no authentication** — any client on the network can read/write config
- Communication uses **HTTP** (no TLS/HTTPS)
- No CSRF protection on POST endpoints

These are intentional design choices for a home automation system. **Do not expose Node-RED or these endpoints to the public internet** without adding an authentication layer (e.g., Node-RED `httpNodeAuth`, reverse proxy with auth, or VPN-only access).
