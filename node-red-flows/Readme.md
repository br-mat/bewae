# Node-RED

Import [bewaeConfigPageFlow.json](bewaeConfigPageFlow.json) and deploy it. The dashboard is at `/bewae-working`. The flow stores its configuration at `/data/bewae/full-config.json`. Mount that directory persistently when using Docker, or set `configPath` in the Config API function for a different location. A missing file starts with an empty config. A malformed file returns an error and is preserved.

The HTTP API has no authentication. Keep it on a trusted LAN or put it behind authenticated access.

## Optional LogFire

Bewae includes the LogFire Arduino client and logs to serial at 9600 baud by default. For remote debugging, import the [LogFire collector flow](https://github.com/br-mat/logfire/blob/main/nodered/flow.json) into the Node-RED instance configured by `SERVER` and `NODERED_PORT`. Add `#define BEWAE_LOGFIRE_HTTP 1` to the local `src/connection.h` and rebuild the firmware. You can also add `-D BEWAE_LOGFIRE_HTTP=1` to your PlatformIO build flags.

The firmware continues to log to serial and posts plain text to `/log` when connected. View the logs at `/logfire`. HTTP sends are synchronous, with separate connect and read timeouts of 250 ms each by default. A failed send on a reused connection can trigger one reconnect and retry. [LogFire setup](https://github.com/br-mat/logfire#quick-start)

## Config API

| Method and path | Purpose |
| --- | --- |
| GET `/bewae/get-backendconfig-full` | Full config and an `ETag` for editable fields. |
| POST `/bewae/save-backendconfig-full` | Atomically replace editable config, preserving existing `wm` values and pending requests for retained groups. |
| GET `/bewae/get-config` | Config filtered by `deviceName` and optionally `fileType`. |
| GET `/bewae/get-ts` | Returns `{ "_ts": "..." }` for `deviceName`. |
| POST `/bewae/update-wm` | Update multipliers with `{ deviceName: { groupKey: multiplier } }`. |
| POST `/bewae/queue-override` | Queue `{ deviceName, groupKey, duration }` (1–300 seconds). Returns the pending request and its ID. |
| POST `/bewae/cancel-override` | Cancel `{ deviceName, groupKey, id }`. Returns 409 once that ID is no longer pending. |
| POST `/bewae/clear-override` | Claim requests with `{ deviceName, requests: { groupKey: id } }`. Returns the claimed IDs in `cleared`. |

Send the last `ETag` as `If-Match` with a full-config save. A mismatch returns 412. Weather and request updates do not affect the editable revision. A missing device or config section returns 404. A deliberately empty plant or sensor list returns a checksum-only object so the ESP32 clears its cache.

The flow’s `BEWAE_TIMEZONE` sets the timezone for `_ts` (default `Europe/Vienna`, IANA names). Writes within the same second get a counter suffix.

When upgrading, deploy the flow and reload the page before updating devices. New firmware can claim legacy requests. The ESP32 claims a request before checkpointing it locally, so a dropped reply or failed checkpoint can leave a request undelivered.

## Dashboard source

Edit [bewae-config.html](bewae-config.html), then rebuild the embedded page from the repository root.

```sh
python node-red-flows/build_flow.py
node node-red-flows/test_config_api.js
```

Use `build_flow.py --timezone Europe/London` to change the default timezone in the generated flow. The [dashboard demo](../docs/testing.md#dashboard-demo) runs the flow on localhost with sample data.
