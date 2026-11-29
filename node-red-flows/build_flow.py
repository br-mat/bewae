#!/usr/bin/env python3
"""Build the production flow JSON with HTML embedded as a template node."""
import argparse
import json

parser = argparse.ArgumentParser(description='Build bewae Node-RED flow JSON.')
parser.add_argument('--output', default='node-red-flows/bewaeConfigPageFlow.json',
                    help='Output flow JSON path (default: production file)')
parser.add_argument('--timezone', default='Europe/Vienna',
                    help='IANA timezone for _ts values (default: Europe/Vienna)')
args = parser.parse_args()

with open('node-red-flows/bewae-config.html', 'r', encoding='utf-8') as f:
    html = f.read()

# Shared JS helpers reused across function nodes that stamp _ts.
ts_helpers_js = """function getBewaeTimezone() {
    var tz = 'Europe/Vienna';
    try {
        if (typeof env !== 'undefined' && env.get) {
            tz = env.get('BEWAE_TIMEZONE') || tz;
        }
    } catch (e) {}
    return tz;
}
function offsetString(offsetMinutes) {
    var sign = offsetMinutes >= 0 ? '+' : '-';
    var abs = Math.abs(offsetMinutes);
    var pad = function(n) { return n < 10 ? '0' + n : '' + n; };
    return sign + pad(Math.floor(abs / 60)) + ':' + pad(abs % 60);
}
function zonedTimestamp(date, timezone) {
    var pad = function(n) { return n < 10 ? '0' + n : '' + n; };
    var parts;
    try {
        parts = new Intl.DateTimeFormat('en-GB', {
            timeZone: timezone,
            year: 'numeric',
            month: '2-digit',
            day: '2-digit',
            hour: '2-digit',
            minute: '2-digit',
            second: '2-digit',
            hourCycle: 'h23'
        }).formatToParts(date);
    } catch (e) {
        timezone = 'Europe/Vienna';
        parts = new Intl.DateTimeFormat('en-GB', {
            timeZone: timezone,
            year: 'numeric',
            month: '2-digit',
            day: '2-digit',
            hour: '2-digit',
            minute: '2-digit',
            second: '2-digit',
            hourCycle: 'h23'
        }).formatToParts(date);
    }
    var p = {};
    parts.forEach(function(part) {
        if (part.type !== 'literal') p[part.type] = part.value;
    });
    var asUtc = Date.UTC(Number(p.year), Number(p.month) - 1, Number(p.day),
                         Number(p.hour), Number(p.minute), Number(p.second));
    var offsetMinutes = Math.round((asUtc - date.getTime()) / 60000);
    return p.year + '-' + p.month + '-' + p.day + 'T' + p.hour + ':' + p.minute + ':' + p.second
         + offsetString(offsetMinutes);
}
function makeTs(prevTs) {
    var base = zonedTimestamp(new Date(), getBewaeTimezone());
    if (typeof prevTs === 'string') {
        var m = prevTs.match(/^(.+?)(?:~(\\d+))?$/);
        if (m && m[1] === base) {
            return base + '~' + (m[2] ? parseInt(m[2], 10) + 1 : 1);
        }
    }
    return base;
}
function deviceContent(dev) {
    if (!dev) return '';
    var copy = Object.assign({}, dev);
    delete copy._ts;
    return JSON.stringify(copy);
}"""

config_api_func = ts_helpers_js + """

const configPath = '/data/bewae/full-config.json';
const saveRoute = '/bewae/save-backendconfig-full';
const fullRoute = '/bewae/get-backendconfig-full';
const route = msg.req ? msg.req.route.path : saveRoute;
const body = msg.payload;

function isObject(value) {
    return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function own(object, key) {
    return isObject(object) && Object.prototype.hasOwnProperty.call(object, key)
        ? object[key] : undefined;
}

function fail(statusCode, message) {
    const error = new Error(message);
    error.statusCode = statusCode;
    throw error;
}

function readConfig() {
    let raw;
    try {
        raw = fs.readFileSync(configPath, 'utf8');
    } catch (error) {
        if (error.code === 'ENOENT' && [saveRoute, fullRoute, '/bewae/get-config', '/bewae/get-ts'].includes(route)) {
            return {};
        }
        throw error;
    }
    const config = JSON.parse(raw);
    if (!isObject(config)) throw new Error('Config must be a JSON object');
    return config;
}

function replaceConfig(config) {
    const temporary = configPath + '.' + crypto.randomBytes(16).toString('hex') + '.tmp';
    let fd;
    let created = false;
    try {
        fs.mkdirSync(configPath.slice(0, configPath.lastIndexOf('/')), { recursive: true });
        fd = fs.openSync(temporary, 'wx');
        created = true;
        fs.writeFileSync(fd, JSON.stringify(config, null, 2) + '\\n', 'utf8');
        fs.fsyncSync(fd);
        fs.closeSync(fd);
        fd = undefined;
        fs.renameSync(temporary, configPath);
        created = false;
    } finally {
        if (fd !== undefined) fs.closeSync(fd);
        if (created) fs.unlinkSync(temporary);
    }
}

// Migrate pre-ID pending requests on read. An ID-less request can only come
// from the old format, so this reserved ID will always refer to that request.
function addLegacyIds(config) {
    for (const device of Object.values(config)) {
        if (!isObject(device) || !isObject(device.overrideConfig)) continue;
        for (const entry of Object.values(device.overrideConfig)) {
            if (isObject(entry) && entry.active === 1 && !entry.id) entry.id = 'legacy';
        }
    }
}

// Weather updates and request claims have their own write paths. Neither should invalidate a UI edit.
function editableRevision(config) {
    const editable = Object.entries(config).map(([name, device]) => {
        if (!isObject(device)) return [name, device];
        const { _ts, overrideConfig, ...fields } = device;
        if (isObject(fields.plantConfig)) {
            fields.plantConfig = Object.entries(fields.plantConfig).map(([key, group]) => {
                if (!isObject(group)) return [key, group];
                const { wm, ...plant } = group;
                return [key, plant];
            });
        }
        return [name, fields];
    });
    return '"' + crypto.createHash('sha256').update(JSON.stringify(editable)).digest('hex') + '"';
}

function saveConfig(current) {
    if (!isObject(body)) fail(400, 'Config must be a JSON object');
    for (const [deviceName, device] of Object.entries(body)) {
        if (!isObject(device) || !isObject(device.plantConfig)) fail(400, 'Invalid device config');
        const previous = own(current, deviceName);
        const overrides = Object.create(null);
        for (const [groupKey, group] of Object.entries(device.plantConfig)) {
            if (groupKey === 'checksum') continue;
            if (!isObject(group)) fail(400, 'Invalid plant group');
            const previousGroup = previous && own(previous.plantConfig, groupKey);
            const pins = own(group, 'pp');
            // Leave legacy groups editable without rewriting their existing wiring.
            if (!previousGroup || JSON.stringify(pins) !== JSON.stringify(own(previousGroup, 'pp'))) {
                if (!Array.isArray(pins) || !pins.length || !pins.every(pin => Number.isInteger(pin) && pin >= 0 && pin < 32)
                    || new Set(pins).size !== pins.length) {
                    fail(400, 'Enter distinct whole-number output channels from 0 to 31');
                }
            }
            const wm = own(previousGroup, 'wm');
            if (wm !== undefined) group.wm = wm;
            const queued = previous && own(previous.overrideConfig, groupKey);
            if (isObject(queued)) overrides[groupKey] = queued;
        }
        delete device._ts;
        delete device.overrideConfig;
        if (Object.keys(overrides).length || (previous && isObject(previous.overrideConfig))) {
            device.overrideConfig = overrides;
        }
        const previousTs = previous && previous._ts;
        device._ts = previousTs && deviceContent(device) === deviceContent(previous)
            ? previousTs : makeTs(previousTs);
    }
    return body;
}

function updateMultipliers(config) {
    if (!isObject(body)) fail(400, 'Invalid multiplier update');
    let changed = false;
    for (const [deviceName, updates] of Object.entries(body)) {
        if (!isObject(updates)) fail(400, 'Invalid multiplier update');
        const device = own(config, deviceName);
        let deviceChanged = false;
        for (const [groupKey, wm] of Object.entries(updates)) {
            if (typeof wm !== 'number' || !Number.isFinite(wm) || wm < 0) fail(400, 'Invalid multiplier');
            const group = device && own(device.plantConfig, groupKey);
            if (isObject(group) && groupKey !== 'checksum' && group.wm !== wm) {
                group.wm = wm;
                deviceChanged = true;
            }
        }
        if (deviceChanged) {
            device._ts = makeTs(device._ts);
            changed = true;
        }
    }
    return changed;
}

function updateOverride(config) {
    if (!isObject(body) || typeof body.deviceName !== 'string' || typeof body.groupKey !== 'string') {
        fail(400, 'Expected deviceName and groupKey');
    }

    const device = own(config, body.deviceName);
    if (!isObject(device)) fail(404, 'Device not found');
    const key = body.groupKey;
    const overrides = Object.assign(Object.create(null), device.overrideConfig);
    let response = {};
    if (route === '/bewae/queue-override') {
        const group = own(device.plantConfig, key);
        if (key === 'checksum' || !isObject(group) || !group.pn) fail(404, 'Group not found');
        if (![1, '1', true].includes(group.ps)) fail(409, 'Group is disabled');
        if (!Number.isInteger(body.duration) || body.duration < 1 || body.duration > 300) {
            fail(400, 'Duration must be an integer from 1 to 300 seconds');
        }
        response = { active: 1, duration: body.duration, id: crypto.randomBytes(16).toString('hex') };
        overrides[key] = response;
    } else {
        if (typeof body.id !== 'string' || !body.id) fail(400, 'Expected override id');
        const queued = own(overrides, key);
        if (!queued || queued.id !== body.id) fail(409, 'Request is no longer pending');
        delete overrides[key];
    }
    device.overrideConfig = overrides;
    device._ts = makeTs(device._ts);
    return response;
}

function acknowledgeOverrides(config) {
    if (!isObject(body) || typeof body.deviceName !== 'string' || !isObject(body.requests)) {
        fail(400, 'Expected deviceName and requests');
    }
    const device = own(config, body.deviceName);
    const overrides = device && device.overrideConfig;
    const cleared = Object.create(null);
    for (const [key, id] of Object.entries(body.requests)) {
        if (typeof id !== 'string' || !id) fail(400, 'Invalid override id');
        const queued = own(overrides, key);
        if (queued && queued.active === 1 && queued.id === id) {
            cleared[key] = id;
            delete overrides[key];
        }
    }
    if (Object.keys(cleared).length) {
        device._ts = makeTs(device._ts);
        replaceConfig(config);
    }
    return { cleared };
}

// Synchronous read/modify/replace keeps all config mutations in order in
// this Node-RED process. Each failed operation goes straight to HTTP output.
try {
    let config = readConfig();
    addLegacyIds(config);
    switch (route) {
        case saveRoute: {
            const expected = msg.req?.headers?.['if-match'];
            if (expected !== undefined && expected !== editableRevision(config)) {
                fail(412, 'Configuration changed elsewhere. Review the latest values and retry.');
            }
            config = saveConfig(config);
            replaceConfig(config);
            msg.payload = config;
            msg.headers = { ETag: editableRevision(config), 'Cache-Control': 'no-store' };
            break;
        }
        case fullRoute:
            msg.payload = config;
            msg.headers = { ETag: editableRevision(config), 'Cache-Control': 'no-store' };
            break;
        case '/bewae/get-config': {
            const { deviceName, fileType } = msg.req.query;
            if (deviceName === undefined && fileType === undefined) {
                msg.payload = config;
                break;
            }
            const device = own(config, deviceName);
            if (!isObject(device)) fail(404, 'Device not found');
            if (!fileType) {
                msg.payload = device;
                break;
            }
            msg.headers = { 'Cache-Control': 'no-store' };
            const slice = own(device, fileType);
            if (fileType === 'overrideConfig' && slice === undefined) {
                msg.payload = {};
            } else if (!isObject(slice)) {
                fail(404, 'Configuration section not found');
            } else if (['plantConfig', 'sensorConfig'].includes(fileType) && !Object.keys(slice).length) {
                // The SPIFFS checksum is reserved metadata that older firmware also skips.
                // A checksum of {} gives it an explicit empty list without erasing config on an old server's bare {}.
                msg.payload = { checksum: crypto.createHash('sha256').update('{}').digest('hex') };
            } else {
                msg.payload = slice;
            }
            break;
        }
        case '/bewae/get-ts': {
            const device = own(config, msg.req.query.deviceName);
            msg.payload = { _ts: (device && device._ts) || '' };
            break;
        }
        case '/bewae/update-wm':
            if (updateMultipliers(config)) replaceConfig(config);
            msg.payload = config;
            break;
        case '/bewae/queue-override':
        case '/bewae/cancel-override':
            msg.payload = updateOverride(config);
            replaceConfig(config);
            break;
        case '/bewae/clear-override':
            msg.payload = acknowledgeOverrides(config);
            break;
        default:
            fail(404, 'Unknown config operation');
    }
    msg.statusCode = 200;
} catch (error) {
    msg.statusCode = error.statusCode || 500;
    if (msg.statusCode === 500) node.warn(error.message);
    msg.payload = { error: error.statusCode ? error.message : 'Config file operation failed' };
}
return msg.req ? msg : null;"""

test_data = json.dumps({
    "default": {
        "plantConfig": {
            "0": {"pn": "Big Tomato", "pw": 20, "pls": 3, "pts": 30, "wt": 25, "pp": [1], "ps": 1, "kc": 1.05, "ignore_rain": False, "moisture_sensor": "moisture"},
            "1": {"pn": "Red Rose", "pw": 15, "pls": 2, "pts": 20, "wt": 128, "pp": [2, 3], "ps": 1, "kc": 0.8, "ignore_rain": True, "moisture_sensor": ""}
        },
        "sensorConfig": {
            "0": {"sn": "bme280", "sm": "bmetemp", "sf": "temperature", "sp": 0, "hl": 50, "ll": 0, "ss": 1},
            "1": {"sn": "Soil", "sm": "vanalog", "sf": "moisture", "sp": 15, "hl": 600, "ll": 250, "ss": 1}
        },
        "deviceConfig": {"dn": "Test", "mssr": 1, "main": 1, "irig": 1}
    }
})

TAB = "rw_tab"


def http_in(node_id, name, url, method, y):
    return {"id": node_id, "type": "http in", "z": TAB, "name": name, "url": url,
            "method": method, "upload": False, "swaggerDoc": "", "x": 210, "y": y,
            "wires": [["rw_api"]]}


flow = [
    {"id": TAB, "type": "tab", "label": "bewae-config", "disabled": False, "info": "", "env": [
        {"name": "BEWAE_TIMEZONE", "type": "str", "value": args.timezone}
    ]},

    {"id": "rw_http_page", "type": "http in", "z": TAB, "name": "config page", "url": "/bewae-working", "method": "get", "upload": False, "swaggerDoc": "", "x": 200, "y": 100, "wires": [["rw_tpl"]]},
    {"id": "rw_tpl", "type": "template", "z": TAB, "name": "bewae-config.html", "field": "payload", "fieldType": "msg", "format": "html", "syntax": "plain", "template": html, "output": "str", "x": 460, "y": 100, "wires": [["rw_resp_page"]]},
    {"id": "rw_resp_page", "type": "http response", "z": TAB, "name": "serve page", "statusCode": "200", "headers": {"content-type": "text/html"}, "x": 730, "y": 100, "wires": []},

    http_in("rw_get", "[get] full config", "/bewae/get-backendconfig-full", "get", 180),
    http_in("rw_post", "[post] save config", "/bewae/save-backendconfig-full", "post", 220),
    http_in("rw_get_esp", "[get] device config", "/bewae/get-config", "get", 260),
    http_in("rw_get_ts", "[get] device ts", "/bewae/get-ts", "get", 300),
    http_in("rw_post_wm", "[post] update wm", "/bewae/update-wm", "post", 340),
    http_in("rw_post_queue", "[post] queue override", "/bewae/queue-override", "post", 380),
    http_in("rw_post_cancel", "[post] cancel override", "/bewae/cancel-override", "post", 420),
    http_in("rw_post_clr", "[post] clear override", "/bewae/clear-override", "post", 460),
    {"id": "rw_api", "type": "function", "z": TAB, "name": "Config API", "func": config_api_func, "outputs": 1, "timeout": "", "noerr": 0, "initialize": "", "finalize": "", "libs": [{"var": "fs", "module": "fs"}, {"var": "crypto", "module": "crypto"}], "x": 470, "y": 320, "wires": [["rw_resp_api"]]},
    {"id": "rw_resp_api", "type": "http response", "z": TAB, "name": "Config API response", "statusCode": "", "headers": {}, "x": 720, "y": 320, "wires": []},

    {"id": "rw_inject", "type": "inject", "z": TAB, "name": "test data", "props": [{"p": "payload"}], "repeat": "", "crontab": "", "once": False, "onceDelay": 0.1, "topic": "", "payload": test_data, "payloadType": "json", "x": 210, "y": 500, "wires": [["rw_api"]]},
]

with open(args.output, 'w', encoding='utf-8') as f:
    json.dump(flow, f, indent=4, ensure_ascii=False)

print(f"Done. {args.output}: {len(json.dumps(flow)):,} bytes, {len(flow)} nodes")
