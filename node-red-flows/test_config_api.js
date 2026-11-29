const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const test = require('node:test');
const vm = require('node:vm');

const flow = require('./bewaeConfigPageFlow.json');
const apiNode = flow.find(node => node.id === 'rw_api');
const browserScript = flow.find(node => node.id === 'rw_tpl').template.split('<script>')[1].split('</script>')[0];

function config() {
    return { garden: { plantConfig: { '0': { pn: 'Rose', ps: 1, pp: [0, 1], wm: 0.5 } } } };
}

function fixture(t, fileSystem = fs) {
    const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'bewae-config-test-'));
    const configPath = path.join(directory, 'bewae', 'full-config.json');
    t.after(() => fs.rmSync(directory, { recursive: true, force: true }));
    const code = apiNode.func.replace("'/data/bewae/full-config.json'", JSON.stringify(configPath));
    const run = new Function('msg', 'fs', 'crypto', 'node', code);
    function request(endpoint, payload, query = {}, headers = {}) {
        return run({ req: { route: { path: '/bewae/' + endpoint }, query, headers }, payload },
                   fileSystem, crypto, { warn() {} });
    }
    return { request, configPath };
}

test('ordinary saves preserve only server overrides and the latest weather multiplier', t => {
    const { request } = fixture(t);
    const initial = config();
    initial.garden.overrideConfig = { '0': { id: 'invented', active: 1, duration: 99 } };
    assert.equal(request('save-backendconfig-full', initial).payload.garden.overrideConfig, undefined);

    const first = request('queue-override', { deviceName: 'garden', groupKey: '0', duration: 10 }).payload;
    request('update-wm', { garden: { '0': 0 } });
    const updated = config();
    updated.garden.plantConfig['0'].pn = 'Tomato';
    const saved = request('save-backendconfig-full', updated).payload.garden;
    assert.equal(saved.plantConfig['0'].pn, 'Tomato');
    assert.equal(saved.plantConfig['0'].wm, 0);
    assert.deepEqual(saved.overrideConfig['0'], first);
});

test('stale cancellation and acknowledgement leave the replacement queued', t => {
    const { request } = fixture(t);
    const target = { deviceName: 'garden', groupKey: '0' };
    const ack = id => request('clear-override', { deviceName: 'garden', requests: { '0': id } }).payload;
    const pending = () => request('get-config', null, {
        deviceName: 'garden', fileType: 'overrideConfig'
    }).payload;
    request('save-backendconfig-full', config());
    assert.equal(request('queue-override', { ...target, duration: 0 }).statusCode, 400);
    const first = request('queue-override', { ...target, duration: 10 }).payload;
    const replacement = request('queue-override', { ...target, duration: 20 }).payload;
    assert.notEqual(first.id, replacement.id);
    assert.equal(request('cancel-override', { ...target, id: first.id }).statusCode, 409);
    assert.deepEqual(Object.keys(ack(first.id).cleared), []);
    assert.deepEqual(pending()['0'], replacement);
    assert.equal(ack(replacement.id).cleared['0'], replacement.id);
    assert.deepEqual(Object.keys(ack(replacement.id).cleared), []);
    assert.deepEqual(pending(), {});

    const third = request('queue-override', { ...target, duration: 30 }).payload;
    assert.equal(request('cancel-override', { ...target, id: third.id }).statusCode, 200);
    assert.deepEqual(pending(), {});
});

test('first-time save works and malformed existing config remains untouched', t => {
    const { request, configPath } = fixture(t);
    assert.deepEqual(request('get-backendconfig-full').payload, {});
    assert.equal(request('save-backendconfig-full', config()).statusCode, 200);
    fs.writeFileSync(configPath, '{invalid');
    for (const endpoint of ['get-backendconfig-full', 'get-config', 'get-ts',
        'save-backendconfig-full', 'update-wm', 'queue-override', 'cancel-override', 'clear-override']) {
        assert.equal(request(endpoint, config()).statusCode, 500, endpoint);
        assert.equal(fs.readFileSync(configPath, 'utf8'), '{invalid', endpoint);
    }
});

test('a failed atomic replacement leaves the previous file readable', t => {
    let failWrites = false;
    let failedTempFile;
    const fileSystem = {
        ...fs,
        renameSync(from, to) {
            if (failWrites) {
                failedTempFile = from;
                throw new Error('fixture write failure');
            }
            fs.renameSync(from, to);
        }
    };
    const { request, configPath } = fixture(t, fileSystem);
    assert.equal(request('save-backendconfig-full', config()).statusCode, 200);
    const old = fs.readFileSync(configPath, 'utf8');
    failWrites = true;
    assert.equal(request('update-wm', { garden: { '0': 0 } }).statusCode, 500);
    assert.equal(fs.readFileSync(configPath, 'utf8'), old);
    assert.ok(failedTempFile);
    assert.equal(fs.existsSync(failedTempFile), false);
});

test('conditional saves reject stale operator edits but retain new weather and request data', t => {
    const { request } = fixture(t);
    request('save-backendconfig-full', config());
    const read = () => request('get-backendconfig-full');
    const original = read();
    const headers = { 'if-match': original.headers.ETag };
    request('update-wm', { garden: { '0': 0.7 } });
    const queued = request('queue-override', { deviceName: 'garden', groupKey: '0', duration: 10 }).payload;
    assert.equal(read().headers.ETag, original.headers.ETag);
    original.payload.garden.plantConfig['0'].pn = 'Tomato';
    const saved = request('save-backendconfig-full', original.payload, {}, headers);
    assert.equal(saved.statusCode, 200);
    assert.equal(saved.payload.garden.plantConfig['0'].wm, 0.7);
    assert.deepEqual(saved.payload.garden.overrideConfig['0'], queued);
    assert.notEqual(saved.headers.ETag, original.headers.ETag);

    const stale = config();
    stale.garden.plantConfig['0'].pw = 20;
    assert.equal(request('save-backendconfig-full', stale, {}, headers).statusCode, 412);
    assert.equal(read().payload.garden.plantConfig['0'].pn, 'Tomato');
});

test('empty plant and sensor sections are distinct from a missing device or section', t => {
    const { request } = fixture(t);
    const get = (deviceName, fileType) => request('get-config', null, { deviceName, fileType });
    assert.equal(get('garden', 'plantConfig').statusCode, 404);
    const device = config();
    device.garden.sensorConfig = {};
    request('save-backendconfig-full', device);
    assert.deepEqual(get('garden', 'plantConfig').payload, device.garden.plantConfig);
    device.garden.plantConfig = {};
    request('save-backendconfig-full', device);
    const checksum = crypto.createHash('sha256').update('{}').digest('hex');
    assert.deepEqual(get('garden', 'plantConfig').payload, { checksum });
    assert.deepEqual(get('garden', 'sensorConfig').payload, { checksum });
    assert.deepEqual(get('garden', 'overrideConfig').payload, {});
    assert.deepEqual(request('get-backendconfig-full').payload.garden.plantConfig, {});
    assert.equal(get('missing', 'plantConfig').statusCode, 404);
    assert.equal(get('garden', 'deviceConfig').statusCode, 404);
});

test('edited channels require distinct integer outputs', t => {
    const { request } = fixture(t);
    const initial = config();
    request('save-backendconfig-full', initial);
    for (const invalid of [[], [1, ''], [32], [1, 1], [-1], [2.5], '0,1']) {
        const edited = config();
        edited.garden.plantConfig['0'].pp = invalid;
        assert.equal(request('save-backendconfig-full', edited).statusCode, 400);
    }
    assert.deepEqual(request('get-backendconfig-full').payload.garden.plantConfig['0'].pp, [0, 1]);
});

test('browser announces successful operations only after confirmed responses', async () => {
    const serverState = config();
    const notifications = [];
    const controls = { dn: { value: 'Garden' }, main: { checked: true },
        irig: { checked: true }, mssr: { checked: false } };
    const success = payload => ({ ok: true, json: async () => payload, headers: { get: () => '"revision"' } });
    const failure = { ok: false, status: 500 };
    let nextResponse = failure;
    const browser = vm.createContext({
        document: { addEventListener() {}, getElementById: key => controls[key] },
        console: { error() {} },
        fetch: async (_url, options) => {
            if (options?.method !== 'POST') return success(structuredClone(serverState));
            if (_url.endsWith('save-backendconfig-full')) assert.equal(options.headers['If-Match'], '"revision"');
            return nextResponse;
        }
    });
    vm.runInContext(browserScript, browser);
    Object.assign(browser, {
        curDev: () => 'garden', configData: structuredClone(serverState), configRevision: '"revision"',
        toast: (text, error) => notifications.push([text, Boolean(error)]),
        refresh() {}, populateDevices() {}, renderOverrides() {}
    });

    await browser.queueOverride('0', '15');
    assert.deepEqual(notifications.splice(0), [['Queue failed', true]]);
    assert.equal(browser.configData.garden.overrideConfig, undefined);

    const request = { id: 'command-123', active: 1, duration: 15 };
    nextResponse = success(request);
    await browser.queueOverride('0', '15');
    assert.deepEqual(notifications.splice(0), [['Watering queued for Rose', false]]);
    assert.deepEqual(browser.configData.garden.overrideConfig['0'], request);

    serverState.garden.overrideConfig = { '0': request };
    nextResponse = failure;
    await browser.cancelOverride('0', request.id);
    assert.deepEqual(notifications.splice(0), [['Cancel failed', true]]);
    assert.deepEqual(browser.configData.garden.overrideConfig['0'], request);

    await browser.saveDeviceConfig();
    assert.deepEqual(notifications.splice(0), [['Save failed', true]]);
    assert.equal(browser.configData.garden.deviceConfig, undefined);

    nextResponse = { ok: false, status: 412 };
    await browser.saveDeviceConfig();
    assert.deepEqual(notifications.splice(0), [['Configuration changed elsewhere. Review the latest values and retry.', true]]);

    nextResponse = success({});
    await browser.cancelOverride('0', request.id);
    assert.deepEqual(notifications.splice(0), [['Watering request cancelled', false]]);
    assert.equal(browser.configData.garden.overrideConfig['0'], undefined);
    assert.equal(browser.parseChannels('2,'), null);
    assert.equal(browser.parseChannels(' ,0'), null);
    assert.equal(browser.parseChannels('2, 2'), null);
    assert.deepEqual(Array.from(browser.parseChannels('0, 2')), [0, 2]);
});

test('polling clears a claimed request without replacing the editable configuration', async () => {
    const state = config();
    state.garden.overrideConfig = { '0': { id: 'claimed', active: 1, duration: 10 } };
    let renders = 0;
    const status = { hidden: true };
    const browser = vm.createContext({
        AbortSignal,
        document: { addEventListener() {}, querySelector: () => true, getElementById: () => status },
        fetch: async () => ({ ok: true, json: async () => ({}) }),
        console
    });
    vm.runInContext(browserScript, browser);
    Object.assign(browser, {
        curDev: () => 'garden', configData: state, configRevision: '"editable"',
        renderOverrides: () => { renders++; }
    });
    await browser.refreshOverrides();
    assert.equal(renders, 1);
    assert.deepEqual(state.garden.overrideConfig, {});
    assert.equal(browser.configRevision, '"editable"');
    assert.equal(browser.configData.garden.plantConfig['0'].pn, 'Rose');
    await browser.refreshOverrides();
    assert.equal(renders, 1);
});

test('a failed initial config load keeps Retry visible until the dashboard loads', async () => {
    const retry = { hidden: true };
    const message = {};
    const loading = { hidden: false };
    const elements = { 'config-retry': retry, 'config-load-message': message, 'config-load': loading };
    let pending = true;
    let available = false;
    const browser = vm.createContext({
        document: {
            addEventListener() {},
            getElementById: id => elements[id],
            querySelector: () => ({ removeAttribute: () => { pending = false; } })
        },
        fetch: async () => available
            ? { ok: true, json: async () => config(), headers: { get: () => '"revision"' } }
            : { ok: false, status: 503 },
        console: { error() {} }
    });
    vm.runInContext(browserScript, browser);
    Object.assign(browser, { curDev: () => 'garden', populateDevices() {}, refresh() {} });

    await browser.init();
    assert.equal(retry.hidden, false);
    assert.equal(message.textContent, 'Could not load the configuration.');
    assert.equal(pending, true);

    available = true;
    await browser.init();
    assert.equal(retry.hidden, true);
    assert.equal(loading.hidden, true);
    assert.equal(pending, false);
});
