const { spawn } = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const flow = require('./bewaeConfigPageFlow.json');
const api = flow.find(node => node.id === 'rw_api');
const productionPath = "'/data/bewae/full-config.json'";
if (!api?.func.includes(productionPath)) {
    throw new Error('The demo could not isolate the config path. Check the Config API in the flow.');
}

let runtime;
try {
    runtime = require.resolve('node-red/red.js');
} catch (error) {
    if (error.code !== 'MODULE_NOT_FOUND') throw error;
    console.error('Install Node-RED with npm install --prefix node-red-flows --no-save --no-package-lock node-red@4');
    process.exit(1);
}

const demoDirectory = fs.mkdtempSync(path.join(os.tmpdir(), 'bewae-demo-'));
const cleanup = () => fs.rmSync(demoDirectory, { recursive: true, force: true });
process.on('exit', cleanup);

const configPath = path.join(demoDirectory, 'full-config.json').split(path.sep).join('/');
api.func = api.func.replace(productionPath, () => JSON.stringify(configPath));

function group(name, duration, channel, hours, multiplier, active = 1) {
    return { pn: name, pw: duration, pp: [0, channel],
        wt: hours.reduce((mask, hour) => mask | (1 << hour), 0),
        wm: multiplier, pls: 50, pts: 3, ps: active };
}

const device = 'Demo balcony';
fs.writeFileSync(configPath, JSON.stringify({
    [device]: {
        deviceConfig: { dn: device, main: 0, irig: 1, mssr: 0 },
        plantConfig: {
            0: group('Tomatoes', 12, 1, [6, 19], 0.85),
            1: group('Basil and mint', 8, 2, [7], 1),
            2: group('Flower box', 6, 3, [18], 1, 0)
        },
        sensorConfig: {}
    }
}));
fs.writeFileSync(path.join(demoDirectory, 'flows.json'), JSON.stringify(flow));
fs.writeFileSync(path.join(demoDirectory, 'settings.js'), `module.exports = {
    uiHost: '127.0.0.1', uiPort: 18888, httpAdminRoot: false, credentialSecret: false,
    externalModules: { palette: { allowInstall: false } },
    logging: { console: { level: 'error' } }
};\n`);

const child = spawn(process.execPath, [runtime, '--userDir', demoDirectory, 'flows.json'],
                    { stdio: 'inherit' });
child.on('error', error => console.error(error.message));
let stopping = false;
function stop() {
    stopping = true;
    child.kill();
}
child.on('close', code => { process.exitCode = stopping ? 0 : (code ?? 1); });
process.on('SIGINT', stop);
process.on('SIGTERM', stop);
console.log('Bewae demo at http://127.0.0.1:18888/bewae-working (Ctrl+C to stop)');
