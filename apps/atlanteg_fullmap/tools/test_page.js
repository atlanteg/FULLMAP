// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Robert Nisipeanu
'use strict';
/**
 * Runs the app against a fake SDK backed by the shipped RHMI resources.
 * Run with `node tools/test_page.js` from the app folder.
 *
 * Checks the five pages, the colour and fullscreen choices, widget placement,
 * turn box, HUD controls, driver profiles, patch/restart status and Wi-Fi info.
 * Exercises closing and reopening the app and the Logs page, including QR
 * replacement, save actions and the language displayed by the HMI. The
 * dedicated --about and --language scenarios verify About, manual language
 * selection and USB logging.
 */
const assert = require('assert');
const EventEmitter = require('events');
const fs = require('fs');
const net = require('net');
const os = require('os');
const path = require('path');
const { FakeRender, FakePatch, FakeLogs, FakeUpdater } = require('./fakes.js');
const { RENDER_PATH, PATCH_PATH, UPDATER_PATH, PENDING_PATH, SIZE, SAFE, HUD_SIZE_STEPS } = require('../src/waze_cluster_control.js');
const { LOGS_PATH } = require('../src/logs_control.js');

const MANIFEST = JSON.parse(fs.readFileSync(path.join(__dirname, '..', 'mgu-app.json'), 'utf8'));
const PKG = path.join(__dirname, '..', MANIFEST.tree);
const UI_DIR = path.join(PKG, 'rhmiData', 'uiDescriptions', 'ID7');
const UI = JSON.parse(fs.readFileSync(path.join(UI_DIR, 'uiDescription.json'), 'utf8'));
const XML = fs.readFileSync(path.join(UI_DIR, 'application.xml'), 'utf8');
const APP_JSON = JSON.parse(fs.readFileSync(path.join(PKG, 'rhmiData', 'application.json'), 'utf8'));

/* short: macOS limits a socket path to 104 bytes */
const RSOCK = `/tmp/woc-pr-${process.pid}.sock`;
const PSOCK = `/tmp/woc-pp-${process.pid}.sock`;
const USOCK = `/tmp/woc-up-${process.pid}.sock`;
const PENDING = `/tmp/woc-ppend-${process.pid}.json`;
const LSOCK = `/tmp/woc-pl-${process.pid}.sock`;
const QR_TMP = fs.mkdtempSync(path.join(os.tmpdir(), 'fullmap-hmi-'));
process.on('exit', () => {
    fs.readdirSync(QR_TMP).forEach((name) => {
        const dir = path.join(QR_TMP, name);
        fs.readdirSync(dir).forEach((file) => fs.unlinkSync(path.join(dir, file)));
        fs.rmdirSync(dir);
    });
    fs.rmdirSync(QR_TMP);
});
const SOCKETS = { [RENDER_PATH]: RSOCK, [PATCH_PATH]: PSOCK, [UPDATER_PATH]: USOCK, [LOGS_PATH]: LSOCK };
const realConnect = net.connect;
const exit = process.exit.bind(process);
net.connect = (p, ...rest) => realConnect.call(net, SOCKETS[p] || p, ...rest);
const realRead = fs.readFileSync;
fs.readFileSync = (p, ...rest) => realRead.call(fs, p === PENDING_PATH ? PENDING : p, ...rest);

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
function until(what, check) {
    const deadline = Date.now() + 2000;
    return new Promise((resolve, reject) => {
        const poll = () => {
            if (check()) resolve();
            else if (Date.now() > deadline) reject(new Error(`timed out waiting for ${what}`));
            else setTimeout(poll, 10);
        };
        poll();
    });
}

/* ---- fake HMI, from the shipped uiDescription ----------------------------- */

class FakeComponent extends EventEmitter {
    constructor(id, desc) {
        super();
        this.id = Number(id);
        this.desc = desc;
        this.text = null;
        this.cells = {};
        this.enabled = null;
        this.visible = (desc && desc.properties && desc.properties.Visible) ? desc.properties.Visible.value === 1 : null;
        this.enabledSeen = new Set();
        this.ticks = [];
        const type = desc && desc.type;
        if (type === 'label') {
            this.setEnabled = undefined;   /* the HMI greys no label */
        }
        /* the oap-sdk's DropDown and Slider: no setEnabled or setVisible, only
         * setProperty; the HMI moves their value itself, the SDK writing it */
        if (type === 'dropDownMenu' || type === 'slider') {
            this.setEnabled = this.setVisible = undefined;
        }
        if (type === 'dropDownMenu') {
            this.on('action', ({ row }) => { this.cells.SelectedItem = row; });
        }
        if (type === 'slider') {
            this._step = 0;
            this.on('action', ({ subType }) => this.setStepValue(this.cells['0:Value'] + (subType === 4 ? 1 : -1)));
        }
    }
    getId() { return this.id; }
    setValue(...args) {
        const [row, cell, value] = args.length === 3 ? [null, ...args] : args;
        this.cells[row == null ? cell : `${row}:${cell}`] = value;
        if (cell === 'eParam_RowSelected') {
            this.selected = value;
            this.ticks.push(value);
        } else if (this.desc.type !== 'dropDownMenu' && (this.desc.type !== 'slider' || cell === 'TextDescription')) {
            this.text = value;
        }
        return Promise.resolve();
    }
    /* the SDK's Slider: held between its ends, 'changed' when it moves */
    setStepValue(v) {
        const row = this.desc.rows[0];
        const value = Math.max(row.MinValue.value, Math.min(row.MaxValue.value, v));
        if (value !== this._step) {
            this._step = value;
            this.emit('changed', value);
        }
        return this.setValue(0, 'Value', value, 'SInt');
    }
    setProperty(name, value) {
        if (name === 'Visible') return FakeComponent.prototype.setVisible.call(this, value === 1);
        assert.strictEqual(name, 'Enabled');
        this.enabled = value === 1;
        this.enabledSeen.add(this.enabled);
        return Promise.resolve();
    }
    /* A drop-down as it shows: its header and its chosen item. */
    shown() {
        return `${this.cells.HeaderText}: ${this.cells[`${this.cells.SelectedItem}:ItemText`]}`;
    }
    /* A press, as the HMI makes it: a checkbox ticks or unticks itself first. */
    press() {
        if (this.desc.type === 'checkBox') {
            this.selected = !this.selected;
            this.ticks.push(this.selected);
        }
        this.emit('action');
    }
    /* An item of the drop-down picked; the slider turned a step (Increase 4, Decrease 5). */
    pick(row) { this.emit('action', { row }); }
    turn(dir) { this.emit('action', { row: 0, subType: dir > 0 ? 4 : 5 }); }
    setEnabled(enabled) { this.enabled = enabled; this.enabledSeen.add(enabled); return Promise.resolve(); }
    setVisible(visible) { this.visible = visible; shownOrHidden.add(this.desc.name); return Promise.resolve(); }
    updateResources() { return Promise.resolve(); }
}

const shownOrHidden = new Set();
const byName = {};
Object.entries(UI.containers).forEach(([cid, cont]) => {
    byName[cont.name] = new FakeComponent(cid, cont);
    Object.entries(cont.components).forEach(([id, desc]) => {
        byName[desc.name] = new FakeComponent(id, desc);
    });
});
const rhmi = new EventEmitter();
rhmi.getByName = (name) => byName[name] || null;
rhmi.mapEntryState = () => Promise.resolve();
rhmi.openEntryState = () => Promise.resolve();
rhmi.opened = [];
rhmi.openState = (name) => { rhmi.opened.push(name); return Promise.resolve(); };
rhmi.flush = () => Promise.resolve();
rhmi.handles = new Set();
rhmi.getResourceBundle = () => ({
    createResourceHandles: (files) => { files.forEach((f) => rhmi.handles.add(f)); return Promise.resolve(); },
    destroyResourceHandles: (files) => { files.forEach((f) => rhmi.handles.delete(f)); return Promise.resolve(); }
});

/* ---- fake SDK ----------------------------------------------------------------- */

const logs = [];
let inactiveReports = 0;
const tileCalls = [];                   // the app's calls on its tile
const logger = {};
['error', 'warn', 'info', 'verbose', 'debug'].forEach((level) => {
    logger[level] = (msg) => logs.push(`${level}: ${msg}`);
});

class OnlineApp extends EventEmitter {
    constructor() {
        super();
        this._packageJson = JSON.parse(fs.readFileSync(path.join(PKG, 'package.json'), 'utf8'));
        this.appDescription = APP_JSON;
        this.rhmiApplication = rhmi;
        this.startReason = 'ENTRY_POINT';
        OnlineApp.instance = this;
        this._initialized = false;
        this._appStatusService = null;
        const description = APP_JSON.application.entryPoints[0];
        const call = (name) => (v) => { tileCalls.push(v === undefined ? name : `${name} ${v}`); return Promise.resolve(); };
        this._entryPoints = [{
            entryPoint: { setText: call('text'), setIcon: call('icon') },
            getDescription: () => description,
            init: call('init'),
            setAvailability: call('availability')
        }];
    }
    start() { setImmediate(() => this.emit('initialized')); return Promise.resolve(); }
    getAppId() { return 'atlanteg_fullmap'; }
    getEntryPoints() { return this._entryPoints; }
    getLastExecutedEntryPointUuid() { return null; }
    initialized() { this._initialized = true; this._appStatusService = {}; return Promise.resolve(); }
    registerActive() { return Promise.resolve(); }
    registerInactive() { inactiveReports++; return Promise.resolve(); }
    registerHmiVisible() { return Promise.resolve(); }
    unregisterHmiVisible() { return Promise.resolve(); }
    destroyBundles() { return Promise.resolve(); }
}

/* HMIContext: its display language, English at first; displayLanguage(v) is a change.
 * SessionManager: the driver profile in effect, sessionUser ('' while none). */
const hmiContexts = [];
let displayLanguage = null;
let sessionUser = '';
const someipBuilders = {
    buildTypedProxy: (iface, instance) => Promise.resolve(iface === 'de.bmw.infotainment.personalization.SessionManager' ? {
        init: () => Promise.resolve(),
        waitUntilAvailable: () => Promise.resolve(),
        currentUserAccountReference: { getValue: () => Promise.resolve(sessionUser) }
    } : {
        init: () => Promise.resolve(),
        waitUntilAvailable: () => Promise.resolve(),
        currentDisplayLanguage: {
            subscribe: (cb) => { displayLanguage = cb; hmiContexts.push(`${iface} ${instance}`); return Promise.resolve(); },
            getValue: () => Promise.resolve('ENGLISCH__UK')
        }
    })
};

/* The speed watcher is its own module with its own test (test_speed.js): the
 * page's assertions count every command sent to the render socket, so a
 * background 2 s tick would otherwise look like a stray press. */
let finishSupportReport;
const supportUpload = require('../src/support_upload.js');
const { SupportQueue } = require('../src/support_queue.js');
supportUpload.capture = (source, done) => {
    assert.strictEqual(source, 'http://127.0.0.1:1234/0123456789abcdef0123456789abcdef/woc-logs-20261229T000000Z.tar.gz');
    done(Buffer.from([0x1f, 0x8b, 0x08]));
    return () => {};
};
SupportQueue.prototype.stage = function (route, vin, data) {
    assert.strictEqual(route.primary, 'https://support.example.invalid/v1/fullmap/reports');
    assert.strictEqual(route.backup, null);
    assert.strictEqual(vin, 'ZZZ00000000000001');
    assert.strictEqual(data.length, 3);
    this.pending = { primary: route.primary, backup: null };
    finishSupportReport = () => {
        this.pending = null;
        this.receipt = { primary: route.primary, id: '1234567890abcdef' };
        this.change();
    };
    return true;
};
SupportQueue.prototype.start = function () {};
const FAKE_MODULES = {
    'oap-sdk/src/core/OnlineApp.js': OnlineApp,
    'oap-sdk/src/someip/someipBuilders': someipBuilders,
    'oap-sdk/src/logging/logging': { getSDKLogger: () => logger },
    'oap-sdk/src/utils/getVin': () => Promise.resolve('ZZZ00000000000001'),
    './speed_source.js': { watch: () => ({ stop() {}, speed: () => null }) },
    fs: Object.assign({}, fs, { existsSync: (p) => p !== '/dev/shm' && fs.existsSync(p) }),
    os: Object.assign({}, os, { tmpdir: () => QR_TMP })
};

/* Loads the app's entry module (mgu-app.json's first) with the SDK's names
 * answered by the fakes, as the unit's link of the source package would. */
function runSource() {
    const Module = require('module');
    const load = Module._load;
    Module._load = function (request, parent, isMain) {
        return FAKE_MODULES[request] || load.call(this, request, parent, isMain);
    };
    require(path.join(__dirname, '..', MANIFEST.modules[0]));
}

/* ---- scenario ----------------------------------------------------------------- */

async function aboutScenario() {
    runSource();
    const entry = byName.wocNavAbout;
    const title = byName.wocAboutTitle;
    const state = byName.ST_OnlineApps_FullmapAbout;
    await until('About button and version', () => entry.text === 'About' && !!byName.wocAboutVersion.text);
    assert.strictEqual(title.text, 'About');
    assert.strictEqual(byName.wocAboutVersion.text, `FULLMAP v${APP_JSON.application.version}`);
    assert.strictEqual(byName.wocAboutCredit.desc.rows[0].Text.value, 'Enhanced by Atlant');
    assert.strictEqual(state.desc.properties.ParentState.value, 1);
    entry.press();
    await until('About state opened', () => rhmi.opened.includes(state.desc.name));
    state.emit('visible', { visible: true });
    await until('language subscription', () => typeof displayLanguage === 'function');
    displayLanguage('RUSSISCH');
    await until('Russian About labels', () => entry.text === 'О программе' && title.text === 'О программе');
    console.log('About opens from settings and shows the installed version and credit');
}

async function languageScenario() {
    runSource();
    const picker = byName.wocFullmapLanguage;
    const about = byName.wocNavAbout;
    const labels = require('../src/i18n.js').LANGUAGE_CHOICES;
    const row = (code) => labels.findIndex((choice) => choice[0] === code);
    await until('language subscription and menu', () => displayLanguage && about.text === 'About');
    const control = OnlineApp.instance._control;
    const sent = [];
    control.render.link = 'up';
    control.render.send = (command) => { sent.push(command); return true; };
    // This scenario stubs the sockets and exercises the legacy render command.
    control.setDriverProfile(true, false, null, false);
    function acknowledge(code) {
        control.renderStatus = { fullmap_language: code };
        control.emit('change');
    }
    acknowledge('auto');
    displayLanguage('RUSSISCH');
    await until('Russian menu from iDrive', () => about.text === 'О программе');
    assert.strictEqual(picker.cells['0:ItemText'], 'Как в iDrive');
    assert.strictEqual(picker.cells[`${row('hi')}:ItemText`], 'हिन्दी');
    picker.emit('action', { row: row('he') });
    assert.deepStrictEqual(sent.pop(), { cmd: 'fullmap-language', mode: 'he' });
    acknowledge('he');
    await until('Hebrew menu', () => about.text === 'אודות FULLMAP');
    displayLanguage('DEUTSCH');
    assert.deepStrictEqual(sent.pop(), { cmd: 'fullmap-language', hmi: 'de' });
    assert.strictEqual(about.text, 'אודות FULLMAP');
    acknowledge('auto');
    await until('back to the iDrive language', () => about.text === 'Über FULLMAP');
    assert.strictEqual(picker.cells.SelectedItem, 0);
    console.log('HMI manual selection and return to iDrive language: PASS');

    const usb = byName.wocLogsUsb;
    const logs = OnlineApp.instance._logs;
    assert.strictEqual(usb.desc.type, 'checkBox');
    assert(XML.includes(`<component id="${usb.id}" type="checkBox"`));
    assert.strictEqual(usb.enabled, false);
    logs.socket.send = (command) => { sent.push(command); return true; };
    function setUsb(enabled) {
        logs.state = { usb: enabled, archives: [] };
        logs.emit('change');
    }
    setUsb(false);
    await until('USB checkbox available', () => usb.enabled && usb.selected === false);
    usb.press();
    assert.deepStrictEqual(sent.pop(), { cmd: 'usb-logs', on: true });
    setUsb(true);
    await until('USB checkbox enabled', () => usb.selected === true);
    await sleep(420);
    usb.press();
    assert.deepStrictEqual(sent.pop(), { cmd: 'usb-logs', on: false });
    console.log('HMI USB checkbox follows the log service and sends the selected action: PASS');
}

/* The XML owns row order and navigation. The JSON owns the SDK's data
 * models. Compare both resources for every state before driving the SDK fake. */
function checkShippedLayout() {
    const menu = {
        1: ['wocTitle', 'wocHeadGeneral', 'wocShowOn', 'wocFullmapLanguage', 'wocOverspeedAlert',
            'wocGuide', 'wocMapColours', 'wocHeadFullview', 'wocClusterStatus', 'wocModeImmersive', 'wocModeSoftEdge',
            'wocModeMapExtension', 'wocModeStandard', 'wocModeClassic', 'wocPanelRenderer', 'wocAuraShiftedEdge',
            'wocPanelRendererHint',
            'wocFullscreenRetry', 'wocFullscreenRetryHint',
            'wocMapScale', 'wocSpeedLimitShade', 'wocNavCards', 'wocNavHud',
            'wocLogs', 'wocNavAbout'],
        2: ['wocLogsTitle', 'wocHeadCarPlay', 'wocFullviewCar', 'wocStatus', 'wocWifi', 'wocWifiHint',
            'wocProfile', 'wocRestart', 'wocRestartStatus', 'wocCapture', 'wocCaptureStatus', 'wocLogsSave',
            'wocLogsUsb', 'wocLogsSendInfo', 'wocLogsSend', 'wocLogsSendStatus', 'wocLogsStatus', 'wocLogsQr', 'wocLogsUrl', 'wocLogsRow1', 'wocLogsRow2',
            'wocLogsRow3', 'wocLogsRow4', 'wocLogsRow5'],
        3: ['wocCardsTitle', 'wocHeadCards', 'wocCardPreset', 'wocCardSpeed', 'wocCardTurn',
            'wocTurnCardSize', 'wocTurnCardPreviewLabel', 'wocTurnCardPreview', 'wocCardTrip',
            'wocCardBc', 'wocCardWhich', 'wocCardAt', 'wocCardLeft', 'wocCardRight', 'wocCardUp',
            'wocCardDown', 'wocCardReset'],
        4: ['wocHudTitle', 'wocHeadHud', 'wocHud', 'wocHudKeep', 'wocHudSize', 'wocHudZoom', 'wocHudPos', 'wocHudLeft',
            'wocHudRight', 'wocHudUp', 'wocHudDown', 'wocHudCentre'],
        5: ['wocAboutTitle', 'wocAboutVersion', 'wocAboutCredit']
    };
    const widgets = {};
    Object.keys(menu).forEach((cid) => {
        const start = `<container id="${cid}" type="state" widget="LT_State_Wide">`;
        assert(XML.includes(start), `RHMI state ${cid}`);
        const xmlState = XML.split(start)[1].split('</container>')[0];
        const state = UI.containers[cid];
        if (cid !== '1') {
            assert.deepStrictEqual(state.properties.ParentState, { value: 1, type: 'UInt' }, state.name);
            assert(/<property id="9" value="1"\/>/.test(xmlState), `${state.name} has a Back target`);
        }
        const components = /<component id="(\d+)" type="(\w+)"(?: widget="(\w+)")?>([\s\S]*?)<\/component>/g;
        const seen = [];
        let match;
        while ((match = components.exec(xmlState))) {
            const desc = state.components[match[1]];
            assert(desc, `${state.name}: component ${match[1]} is in the SDK resource`);
            assert.strictEqual(desc.type, match[2], desc.name);
            const visible = /<property id="2" value="(\d)"\/>/.exec(match[4]);
            const focus = /<property id="3" value="(\d)"\/>/.exec(match[4]);
            if (visible) assert.strictEqual(desc.properties.Visible.value, Number(visible[1]), desc.name);
            if (focus) assert.strictEqual(desc.properties.Focusable.value, Number(focus[1]), desc.name);
            widgets[desc.name] = match[3];
            seen.push(desc.name);
        }
        assert.deepStrictEqual(seen, menu[cid], `${state.name}: row order`);
        assert.strictEqual(seen.length, Object.keys(state.components).length, `${state.name}: no extra SDK rows`);
    });
    ['wocHeadGeneral', 'wocHeadFullview', 'wocHeadHud', 'wocHeadCards', 'wocHeadCarPlay'].forEach((name) => {
        assert.strictEqual(widgets[name], 'LT_Label_Header_1Row', name);
        assert.strictEqual(byName[name].desc.properties.Focusable.value, 0, name);
    });
    assert.strictEqual(menu[1].find((name) => byName[name].desc.properties.Focusable &&
        byName[name].desc.properties.Focusable.value === 3), 'wocShowOn');
    assert.strictEqual(byName.wocClusterStatus.desc.properties.Focusable.value, 0);
    const dropdown = 'LT_DropDownMenu_1Row_2Col3070';
    const choices = {
        wocShowOn: ['Cluster', 'HUD (experimental)', 'Cluster + HUD', 'Off'],
        wocMapColours: ['Auto', 'Light', 'Dark'],
        wocPanelRenderer: ['Normal', 'Option 2: previous shaders', 'Option 3: no bitmap mask'],
        wocMapScale: ['100 %', '120 %', '140 %', '160 %'],
        wocCardPreset: ['No badge', 'M badge', 'Attention camera', 'Both'],
        wocTurnCardSize: Array.from({ length: 16 }, (_, i) => `${75 + 5 * i} %`),
        wocHudZoom: Array.from({ length: 7 }, (_, i) => `${100 + 10 * i} %`),
        wocCardWhich: ['Speed card', 'Turn card', 'Trip bar']
    };
    Object.keys(choices).forEach((name) => {
        const desc = byName[name].desc;
        assert.strictEqual(widgets[name], dropdown, name);
        assert(desc.cells.HeaderText.value, `${name} has a heading`);
        assert.strictEqual(desc.cells.SelectedItem.value, name === 'wocTurnCardSize' ? 5 : 0, name);
        assert.deepStrictEqual(desc.rows.map((row) => row.ItemText.value), choices[name], name);
    });
    ['wocGuide', 'wocOverspeedAlert', 'wocProfile', 'wocHudKeep', 'wocLogsUsb', 'wocCardSpeed', 'wocCardTurn',
        'wocCardTrip', 'wocCardBc', 'wocAuraShiftedEdge'].forEach((name) => assert.strictEqual(widgets[name], 'LT_CheckBox_1Row', name));
    assert.strictEqual(widgets.wocHudSize, 'LT_Slider_LeftJustified_Fill_Steps');
    assert.deepStrictEqual(['MinValue', 'MaxValue', 'NumberOfSteps'].map((key) => byName.wocHudSize.desc.rows[0][key].value),
        [0, HUD_SIZE_STEPS, HUD_SIZE_STEPS], 'the slider: one step for each 5 %');
    assert.strictEqual(widgets.wocLogsQr, 'LT_Label_1Graphic_Scalable');
    assert.strictEqual(widgets.wocTurnCardPreview, 'LT_Label_1Graphic_Scalable');
    assert.strictEqual(byName.wocTurnCardPreview.desc.properties.Focusable.value, 0);
    assert.strictEqual(APP_JSON.application.entryPoints.length, 1);
    console.log('ok   SDK and XML agree on the five pages, their rows, controls and Back targets');
}

async function main() {
    checkShippedLayout();

    const render = new FakeRender(RSOCK);
    const updater = new FakeUpdater(USOCK);
    let patch = new FakePatch(PSOCK);
    await render.listen();
    await patch.listen();
    await updater.listen();
    patch.res = SIZE;
    patch.safe = SAFE;
    patch.announce('patched', 'high', null);
    render.stream(true);
    await until('fake showing', () => render.state === 'showing');

    try {
        process.exit = (code) => { throw new Error(`process.exit(${code})`); };
        runSource();
        OnlineApp.instance._profiles._pollMs = 20;
        const status = byName.wocStatus;
        await until('page shows the map', () => status.text === 'Status: Patched');
        const mapStatus = byName.wocClusterStatus;
        await until('map showing on entry', () => mapStatus.text === 'Cluster map: Showing');
        const clusterStatus = (phase, fields) => render._broadcast(Object.assign(render._status(), {
            state: 'idle', cluster_phase: phase, fullview_mode: 'panel-safe', reason: ''
        }, fields));
        clusterStatus('', { phone_stream_active: 0 });
        await until('map waits for the phone', () => mapStatus.text === 'Cluster map: Waiting for the phone');
        clusterStatus('cluster-starting');
        await until('map waits for the cluster', () => mapStatus.text === 'Cluster map: Waiting for the instrument cluster');
        clusterStatus('awaiting-frame', { phone_stream_active: 1, reason: 'waiting for a keyframe' });
        await until('map waits for a frame', () => mapStatus.text === 'Cluster map: Waiting for a map frame');
        clusterStatus('awaiting-display', { state: 'starting', phone_stream_active: 1 });
        await until('a frame was sent and the map waits for the display',
            () => mapStatus.text === 'Cluster map: Waiting for the instrument cluster');
        clusterStatus('turn-view');
        await until('Turn View pause', () => mapStatus.text === 'Cluster map: Paused while Turn View is on the cluster');
        clusterStatus('fullscreen-locked', { fullscreen_retry: 'locked', fullscreen_retry_allowed: 1 });
        await until('protection and fallback', () => mapStatus.text === 'Cluster map: Fullscreen paused by protection' &&
            byName.wocFullscreenRetryHint.text === 'Select Standard view');
        clusterStatus('renderer-quarantined', { state: 'quarantined', fullscreen_retry: 'locked',
            fullscreen_retry_allowed: 1, renderer_quarantine: 'the display service went away' });
        await until('shared guard is separate from the local fullscreen lock',
            () => mapStatus.text === 'Cluster map: Paused by the cluster renderer' &&
                byName.wocFullscreenRetryHint.text !== 'Select Standard view');
        clusterStatus('renderer-recovering', { state: 'starting', fullscreen_retry: 'waiting' });
        await until('shared renderer is readmitting clients',
            () => mapStatus.text === 'Cluster map: Waiting for the instrument cluster');
        clusterStatus('', { state: 'showing', fullview_mode: 'stock', fullview_pending: 1 });
        await until('active map and pending mode', () => mapStatus.text === 'Cluster map: Showing' &&
            byName.wocModeStandard.text === 'Standard view (after restart)');
        render._broadcast(render._status());
        assert(!logs.some((l) => /^error/.test(l)), logs.filter((l) => /^error/.test(l)).join('\n'));
        const bound = logs.filter((l) => l.startsWith('info: BIND OK: ')).map((l) => l.split(' ')[3]).sort();
        assert.deepStrictEqual(bound, ['wocAuraShiftedEdge', 'wocCapture', 'wocCardBc', 'wocCardDown', 'wocCardLeft', 'wocCardReset',
            'wocCardRight', 'wocCardSpeed', 'wocCardTrip', 'wocCardTurn', 'wocCardUp', 'wocFullscreenRetry', 'wocGuide', 'wocHudCentre',
            'wocHudDown', 'wocHudKeep', 'wocHudLeft', 'wocHudRight', 'wocHudUp', 'wocLogs', 'wocLogsSave',
            'wocLogsSend', 'wocLogsUsb', 'wocModeClassic', 'wocModeImmersive', 'wocModeMapExtension', 'wocModeSoftEdge', 'wocModeStandard',
            'wocNavAbout', 'wocNavCards', 'wocNavHud', 'wocOverspeedAlert', 'wocProfile', 'wocRestart', 'wocSpeedLimitShade'],
            'each button and checkbox is bound');
        assert.strictEqual(byName.wocRestart.visible, false, 'restart button hidden while the map shows');
        const restartStatus = byName.wocRestartStatus;
        await until('updater status requested', () => updater.received.length === 1);
        const other = { id: 'cluster-render', kind: 'tool', installed: '0.11.0', pendingReboot: true };
        const engine = { id: 'fullmap-map', kind: 'tool', installed: MANIFEST.version, pendingReboot: true };
        updater.announce([other, Object.assign({}, engine, { installed: null })]);
        await sleep(50);
        assert.strictEqual(restartStatus.visible, false, 'only an installed FULLMAP tool can trigger the warning');
        updater.announce([other, engine]);
        await until('FULLMAP restart warning', () => restartStatus.visible &&
            restartStatus.text === 'Restart the head unit to finish the update');
        assert.strictEqual(status.text, 'Status: Patched');
        assert.strictEqual(byName.wocRestart.visible, false, 'the warning alone does not enable restarting from FULLMAP');
        displayLanguage('RUSSISCH');
        await until('Russian restart warning', () => restartStatus.text === 'Для завершения обновления перезапустите МГУ');
        displayLanguage('ENGLISCH__US');
        updater.dropClients();
        await until('warning cleared when updater disconnects', () => restartStatus.visible === false);
        await until('warning restored from current state on reconnect', () => restartStatus.visible &&
            restartStatus.text === 'Restart the head unit to finish the update');
        updater.announce([other, Object.assign({}, engine, { pendingReboot: false })]);
        await until('warning cleared after activation', () => restartStatus.visible === false);
        assert(updater.received.every((msg) => JSON.stringify(msg) === '{"op":"status"}'));
        console.log('ok   installed FULLMAP waits for restart: warning, Russian text, reconnect and clearing');
        const retry = byName.wocFullscreenRetry, retryHint = byName.wocFullscreenRetryHint;
        assert.strictEqual(retry.visible, false, 'older or unlocked renderer does not expose retry');
        const retryStatus = (phase, allowed) => render._broadcast(Object.assign(render._status(), {
            fullview_mode: allowed ? 'panel-safe' : 'stock', fullscreen_retry: phase, fullscreen_retry_allowed: allowed ? 1 : 0
        }));
        retryStatus('locked', false);
        await until('retry requires a selected fullscreen view', () => retry.visible && !retry.enabled &&
            retryHint.text === 'Select a fullscreen view on the cluster first');
        const requests = () => render.received.filter((msg) => msg.cmd === 'fullscreen-retry').length;
        const beforeRetry = requests();
        OnlineApp.instance._control.retryFullscreen();
        await sleep(30);
        assert.strictEqual(requests(), beforeRetry);
        displayLanguage('RUSSISCH');
        retryStatus('locked', true);
        await until('retry button in Russian', () => retry.enabled && retry.text === 'Повторить запуск полного экрана');
        retry.emit('action');
        await until('retry sent to the map engine', () => requests() === beforeRetry + 1);
        render._broadcast({ ev: 'fullscreen-retry-reply', ok: false });
        await until('retry refusal shown', () => retryHint.text === 'Не удалось назначить попытку');
        retryStatus('armed', false);
        await until('single retry needs manual reboot', () => !retry.enabled &&
            retryHint.text === 'Перезапустите МГУ для одной попытки');
        assert.strictEqual(byName.wocRestart.visible, false);
        retry.emit('action');
        await sleep(30);
        assert.strictEqual(requests(), beforeRetry + 1, 'armed request cannot be queued again');
        retryStatus('off', false);
        displayLanguage('ENGLISCH__US');
        await until('retry hidden when protection clears', () => !retry.visible && !retryHint.visible);
        console.log('ok   fullscreen retry is gated, localised, and waits for a manual restart');
        const panelRenderer = byName.wocPanelRenderer, panelRendererHint = byName.wocPanelRendererHint;
        assert(!panelRenderer.visible && !panelRendererHint.visible, 'older engines do not offer the renderer choice');
        const panelStatus = (active, requested, phase, fields) => clusterStatus(phase, Object.assign({
            id7_panel_renderer: active, id7_panel_renderer_requested: requested,
            fullscreen_retry: 'locked', fullscreen_retry_allowed: 1,
            fullview_map_extension: active === 'auramap' ? 0 : 1, fullview_soft_edge: 1, speed_limit_shade: 1
        }, fields));
        const panelPicks = () => patch.received.filter((m) => m.cmd === 'driver-display' && m.id7_panel_renderer);
        const fullscreenActions = () => render.received.filter((m) => m.cmd === 'fullscreen-retry' || m.cmd === 'fullview').length;
        const reboots = () => patch.received.filter((m) => m.cmd === 'reboot').length;
        const actionsBefore = fullscreenActions(), rebootsBefore = reboots();
        displayLanguage('RUSSISCH');
        panelStatus('default', 'default', 'awaiting-display', {
            target: 'panel', state: 'starting', fullscreen_retry: 'waiting', fullscreen_retry_allowed: 0
        });
        await until('ID7 default in Russian, while a test is waiting', () => panelRenderer.visible && !panelRenderer.enabled &&
            panelRenderer.shown() === 'Движок полного экрана: Обычный');
        assert.deepStrictEqual([1, 2].map((n) => panelRenderer.cells[`${n}:ItemText`]),
            ['Вариант2: прежние шейдеры', 'Вариант3: без растровой маски']);
        assert(!panelRendererHint.visible, 'a panel still waiting to show is not considered a failure');
        panelStatus('default', 'default', '', {
            target: 'map', state: 'showing', fullview_mode: 'stock', fullscreen_retry_allowed: 0
        });
        await until('Standard is shown and the lock remains visible', () => !retry.enabled && panelRendererHint.visible &&
            panelRendererHint.text === 'Полный экран отключён защитой' &&
            mapStatus.text === 'Карта на приборах: Стандартный вид' &&
            retryHint.text === 'Сначала выберите полный экран для приборки');
        // Same as a saved fullscreen request after a fallback to the working Standard map.
        panelStatus('default', 'default', '', {
            target: 'map', state: 'showing', target_rendering: 'verified', fullview_pending: 1,
            fullview_active_mode: 'stock'
        });
        await until('option 1 can be checked while Standard still shows', () =>
            !panelRendererHint.visible && retry.enabled && retry.text === 'Проверить полный экран · вариант 1' &&
            retryHint.text === 'Нажмите «Проверить», затем перезапустите МГУ' &&
            mapStatus.text === 'Карта на приборах: Стандартный вид');
        panelStatus('default', 'default', '', {
            target: 'map', state: 'showing', fullview_pending: 1, fullview_active_mode: 'classic',
            id7_panel_renderer_results: {default: 'link-lost'}
        });
        const lockedHint = 'Полный экран заблокирован. Попробуйте вариант 2 или 3.';
        await until('advice follows a recorded link loss, and Classic is distinct from Standard', () =>
            panelRendererHint.visible && panelRendererHint.text === lockedHint && retry.enabled &&
            mapStatus.text === 'Карта на приборах: Показывается');
        panelRenderer.pick(1);
        await until('option 2 saved through patchd', () => panelPicks().length === 1);
        assert.strictEqual(panelPicks()[0].id7_panel_renderer, 'compatibility');
        panelStatus('default', 'compatibility', 'fullscreen-locked');
        await until('option 2 saved and waiting for next start', () => panelRenderer.cells.SelectedItem === 1 &&
            panelRendererHint.visible && panelRendererHint.text === 'Применится при следующем запуске FULLMAP');
        assert(retry.visible && retry.enabled && !byName.wocRestart.visible, 'engine choice leaves the protection UI alone');
        await sleep(450);
        panelRenderer.pick(2);
        await until('option 3 saved through patchd', () => panelPicks().length === 2);
        assert.strictEqual(panelPicks()[1].id7_panel_renderer, 'auramap');
        panelStatus('default', 'auramap', 'fullscreen-locked');
        await until('option 3 saved and waiting for next start', () => panelRenderer.cells.SelectedItem === 2 &&
            panelRendererHint.visible && retry.text === 'Проверить полный экран · вариант 3');
        assert(byName.wocModeMapExtension.visible && byName.wocSpeedLimitShade.visible,
            'the active renderer still determines the available controls');
        panelStatus('auramap', 'auramap', 'fullscreen-locked');
        await until('option 3 active', () => !panelRendererHint.visible && !byName.wocModeMapExtension.visible &&
            !byName.wocSpeedLimitShade.visible && byName.wocModeSoftEdge.visible);
        const shifted = byName.wocAuraShiftedEdge;
        assert(!shifted.visible, 'old renderers do not offer the experiment');
        panelStatus('auramap', 'auramap', 'fullscreen-locked', { aura_shifted_edge: 0 });
        await until('the separate experiment is initially off', () => shifted.visible && shifted.enabled &&
            shifted.selected === false && shifted.text === 'Мягкий край при смещении (тест)');
        shifted.press();
        await until('only the experiment is saved for the next start', () => patch.layout.aura_shifted_edge === 1 &&
            shifted.selected === true && panelRendererHint.text === 'Применится при следующем запуске FULLMAP');
        assert.strictEqual(panelPicks().length, 2);
        assert.strictEqual(fullscreenActions(), actionsBefore);
        assert.strictEqual(reboots(), rebootsBefore);
        panelStatus('auramap', 'auramap', 'fullscreen-locked', { aura_shifted_edge: 1 });
        await until('the next start acknowledges the experiment', () => shifted.selected && !panelRendererHint.visible);
        await sleep(450);
        shifted.press();
        await until('the experiment can be disabled again', () => patch.layout.aura_shifted_edge === 0 &&
            !shifted.selected && panelRendererHint.visible);
        panelStatus('auramap', 'auramap', 'fullscreen-locked', { aura_shifted_edge: 0 });
        await until('the regular variant 3 is active again', () => !shifted.selected && !panelRendererHint.visible);
        await sleep(450);
        panelRenderer.pick(0);
        await until('normal renderer can be restored', () => panelPicks().length === 3);
        assert.strictEqual(panelPicks()[2].id7_panel_renderer, 'default');
        panelStatus('auramap', 'default', 'fullscreen-locked');
        await until('normal renderer queued and parametric controls still hidden',
            () => panelRenderer.cells.SelectedItem === 0 && panelRendererHint.visible && !byName.wocModeMapExtension.visible);
        panelStatus('default', 'default', 'fullscreen-locked', {
            id7_panel_renderer_results: {default: 'link-lost'}
        });
        await until('normal active again and still locked', () =>
            panelRendererHint.visible && panelRendererHint.text === lockedHint && byName.wocModeMapExtension.visible);
        panelStatus('default', 'default', '', {
            target: 'panel', state: 'showing', target_rendering: 'verified', fullscreen_retry: 'off', fullscreen_retry_allowed: 0
        });
        await until('verified fullscreen clears the advice', () => !retry.visible && !panelRendererHint.visible);
        panelStatus('default', 'default', 'fullscreen-locked', {
            id7_panel_renderer_results: {default: 'link-lost', compatibility: 'worked', auramap: 'untested'}
        });
        await until('overall loss and per-variant observations', () =>
            panelRenderer.shown() === 'Движок полного экрана: Обычный · Потеря связи');
        assert.deepStrictEqual([1, 2].map((n) => panelRenderer.cells[`${n}:ItemText`]),
            ['Вариант2: прежние шейдеры · Работал', 'Вариант3: без растровой маски · Не проверен']);
        assert.strictEqual(panelRenderer.cells.SelectedItem, 0, 'history does not switch to a previously working renderer');
        assert.strictEqual(panelPicks().length, 3, 'history never saves a choice');
        assert.strictEqual(fullscreenActions(), actionsBefore, 'selection never activates or retries fullscreen');
        assert.strictEqual(reboots(), rebootsBefore, 'selection never restarts the head unit');
        const checksBefore = requests();
        await sleep(450);
        retry.press();
        await until('checking option 1 sends exactly one guarded request', () => requests() === checksBefore + 1);
        panelStatus('auramap', 'auramap', 'fullscreen-locked', { fullscreen_retry_outcome: 'failed' });
        await until('failed option 3 check gives the fallback', () =>
            panelRendererHint.text === 'Проверка полного экрана не удалась' &&
            retryHint.text === 'Выберите «Стандартный вид»' && retry.text === 'Проверить полный экран · вариант 3');
        await sleep(450);
        retry.press();
        await until('checking option 3 sends exactly one guarded request', () => requests() === checksBefore + 2);
        panelStatus('auramap', 'auramap', 'fullscreen-locked', {
            fullscreen_retry: 'armed', fullscreen_retry_allowed: 0
        });
        await until('a scheduled check locks its selection until the restart', () =>
            !panelRenderer.enabled && !retry.enabled && retryHint.text === 'Перезапустите МГУ для одной попытки');
        panelStatus('auramap', 'auramap', '', {
            target: 'panel', state: 'showing', fullscreen_retry: 'trying', fullscreen_retry_allowed: 0
        });
        await until('a test in progress shows that the result is still pending', () =>
            !panelRenderer.enabled && retryHint.text === 'Проверка полного экрана');
        panelStatus('auramap', 'auramap', '', {
            target: 'panel', state: 'showing', fullscreen_retry: 'off', fullscreen_retry_allowed: 0,
            fullscreen_retry_outcome: 'confirmed'
        });
        await until('confirmed check shows the result after protection clears', () =>
            !retry.visible && retryHint.text === 'Проверка полного экрана пройдена');
        assert.strictEqual(reboots(), rebootsBefore, 'a fullscreen check never restarts the head unit');
        assert.strictEqual(requests(), checksBefore + 2, 'results do not queue another test');
        displayLanguage('ENGLISCH__US');
        retryStatus('off', false);
        await until('older engine status hides the renderer choice again', () => !panelRenderer.visible && !panelRendererHint.visible);
        console.log('ok   ID7 renderer choices persist, wait for the engine start and preserve fullscreen protection');
        const colours = byName.wocMapColours;
        patch._broadcast(Object.assign(patch._status(), { carplay_view: { supported: true, colours: 'auto' } }));
        await until('map colours enabled', () => colours.enabled && colours.shown() === 'Cluster map colours: Auto');
        colours.pick(2);
        await until('dark map chosen', () => patch.received.some((m) => m.cmd === 'carplay-view' && m.colours === 'night'));

        const mode = { fullview_mode: 'panel-safe', fullview_map_extension: 0, fullview_scale_pct: 100,
            fullview_panel_scale_pct: 100 };
        const renderStatus = render._status.bind(render);
        render._status = () => Object.assign(renderStatus(), mode);
        render.on('command', (m) => {
            if (m.cmd !== 'fullview') return;
            if (m.mode) mode.fullview_mode = m.mode;
            if (m.scale_pct != null) mode.fullview_scale_pct = Number(m.scale_pct);
            if (m.panel_scale_pct != null) mode.fullview_panel_scale_pct = Number(m.panel_scale_pct);
            render.announce(render.state, render.reason);
        });
        const extension = byName.wocModeMapExtension;
        assert.strictEqual(extension.enabled, false, 'the renderer must advertise map extension');
        const shade = byName.wocSpeedLimitShade;
        assert.strictEqual(shade.visible, false, 'the older renderer has no sign shade setting');
        mode.fullview_map_extension = 1;
        mode.speed_limit_shade = 1;
        patch.on('command', (m) => {
            if (m.cmd !== 'driver-display' || m.speed_limit_shade === undefined) return;
            mode.speed_limit_shade = m.speed_limit_shade;
            render.announce(render.state, render.reason);
        });
        render.announce(render.state, render.reason);
        await until('map extension available', () => extension.enabled && extension.text === 'Fullscreen with map extension');
        extension.press();
        await until('map extension selected and saved', () => mode.fullview_mode === 'panel-extended' &&
            !extension.enabled && patch.received.some((m) => m.cmd === 'fullview' && m.mode === 'panel-extended'));
        await until('sign shade switch visible, enabled and on', () => shade.visible && shade.enabled && shade.selected);
        shade.press();
        await until('sign shade saved off without switching the map view', () => !shade.selected && mode.speed_limit_shade === 0 &&
            mode.fullview_mode === 'panel-extended' && patch.received.some((m) => m.cmd === 'driver-display' && m.speed_limit_shade === 0));
        await sleep(450);
        shade.press();
        await until('sign shade saved on again', () => shade.selected && mode.speed_limit_shade === 1);
        byName.wocModeClassic.press();
        await until('Classic selected and saved', () => mode.fullview_mode === 'classic' &&
            !byName.wocNavCards.enabled && patch.received.some((m) => m.cmd === 'fullview' && m.mode === 'classic'));
        await until('Classic zoom available', () => byName.wocMapScale.visible && byName.wocMapScale.enabled);
        byName.wocMapScale.pick(3);
        await until('Classic zoom saved', () => mode.fullview_scale_pct === 160 &&
            patch.received.some((m) => m.cmd === 'fullview' && m.scale_pct === 160));
        byName.wocModeImmersive.press();
        await until('back to fullscreen with widgets', () => mode.fullview_mode === 'panel-safe' &&
            byName.wocNavCards.enabled && byName.wocMapScale.visible && byName.wocMapScale.cells.HeaderText === 'Size: 100 %');
        await sleep(450);
        byName.wocMapScale.pick(2);
        await until('fullscreen zoom saved separately', () => mode.fullview_panel_scale_pct === 140 &&
            mode.fullview_scale_pct === 160 &&
            patch.received.some((m) => m.cmd === 'fullview' && m.panel_scale_pct === 140));
        console.log('ok   the map colour picker and fullscreen extension and Classic modes send the correct choices');

        /* a card's Move button acts on the card the drop-down chose, and the
         * press reaches patchd (which is what saves it for the next start) */
        await until('widget controls ready', () => byName.wocNavCards.enabled && byName.wocCardRight.enabled);
        byName.wocNavCards.press();
        await until('Widgets opened', () => rhmi.opened.includes('ST_OnlineApps_FullmapCards'));
        const cardsState = byName.ST_OnlineApps_FullmapCards;
        const turnSize = byName.wocTurnCardSize, turnPreview = byName.wocTurnCardPreview;
        assert(!turnSize.visible, 'older engines do not offer turn card sizing');
        mode.turn_card_size_pct = 100;
        mode.phone_stream_active = 0;
        render.announce('idle', '');
        await until('turn size visible without the phone', () => turnSize.visible && turnSize.enabled &&
            turnSize.shown() === 'Turn card size: 100 %');
        assert(!turnPreview.visible && !turnPreview.cells['0:Graphic'], 'preview has not opened outside the Widgets page');
        cardsState.emit('visible', { visible: true });
        await until('sample generated on the Widgets page', () => turnPreview.visible && turnPreview.cells['0:Graphic'] &&
            byName.wocTurnCardPreviewLabel.text === 'Turn card preview (sample)');
        const normalImage = turnPreview.cells['0:Graphic'];
        const normalPng = fs.readFileSync(normalImage);
        const beforeSize = render.received.length, rebootsBeforeSize = patch.count('reboot');
        turnSize.pick(15);
        await until('150 percent saved and preview replaced', () => patch.layout.turn_card_size_pct === 150 &&
            turnSize.shown() === 'Turn card size: 150 %' && turnPreview.cells['0:Graphic'] !== normalImage);
        const largerPng = fs.readFileSync(turnPreview.cells['0:Graphic']);
        assert.strictEqual(largerPng.readUInt32BE(16), normalPng.readUInt32BE(16), 'the preview canvas stays the same size');
        assert(!normalPng.equals(largerPng), 'the sample changes with the selected size');
        const largerImage = turnPreview.cells['0:Graphic'];
        const resourceBundle = rhmi.getResourceBundle;
        let failedImage;
        rhmi.getResourceBundle = () => {
            const bundle = resourceBundle();
            const register = bundle.createResourceHandles;
            bundle.createResourceHandles = (files) => {
                if (!failedImage && /\/turn_/.test(files[0])) {
                    failedImage = files[0];
                    return Promise.reject(new Error('resource unavailable'));
                }
                return register(files);
            };
            return bundle;
        };
        await sleep(450);
        turnSize.pick(0);
        await until('failed sample registration removes its file', () => failedImage && !fs.existsSync(failedImage));
        rhmi.getResourceBundle = resourceBundle;
        render.announce('idle', '');
        await until('75 percent saved and sample restored', () => patch.layout.turn_card_size_pct === 75 &&
            turnSize.shown() === 'Turn card size: 75 %' && turnPreview.cells['0:Graphic'] !== largerImage);
        assert(!rhmi.handles.has(failedImage), 'the failed image has no surviving handle');
        assert.deepStrictEqual(render.received.slice(beforeSize), [], 'sizing and preview send no commands to the rendering engine');
        assert.strictEqual(patch.count('reboot'), rebootsBeforeSize);
        cardsState.emit('visible', { visible: false });
        byName.ST_OnlineApps_Fullmap.emit('visible', { visible: true });
        await until('sample hidden when the Widgets page closes', () => !turnPreview.visible);
        console.log('ok   change the saved turn card size and preview a local sample without the phone or the cluster');
        render.announce('showing', '');
        byName.wocCardWhich.pick(1);
        await until('the page has its card', () => byName.wocCardWhich.shown() === 'Adjust card: Turn card');
        byName.wocCardRight.press();
        await until('turn widget moved', () => patch.received.some((m) => m.cmd === 'layout' && m.turn_pod_dx === 10));
        assert(!patch.received.some((m) => m.cmd === 'layout' && m.speed_pod_dx !== undefined),
            'and only the turn card: the speed card is untouched');
        /* the trip bar's box: unticked, it goes off the glass */
        byName.wocCardTrip.press();
        await until('off', () => patch.received.some((m) => m.cmd === 'layout' && m.card_trip === 0));
        render.received.length = 0;   /* the cards' own commands, not the page's */
        console.log('ok   a page opened while the map is up shows it');
        assert.deepStrictEqual(tileCalls, ['init', 'availability ENABLED'],
            'the tile: enabled, its name and icon left to the app manager');
        console.log('ok   the tile keeps the name and icon the app manager gave it');

        assert.strictEqual(byName.wocCapture.visible, false);
        assert.strictEqual(byName.wocCaptureStatus.visible, false);

        patch.aa = { state: 'patched', dpi: 160, density: 160, densities: [150, 400, 10] };
        patch.announce('patched', 'high', null);
        console.log('ok   Android Auto state quiet again: the map stays on');
        const guide = byName.wocGuide;
        await until('the switch enabled, ticked', () => guide.enabled === true && guide.selected === true);
        guide.press();
        await until('unticked by the render', () => render.hide === 0 && guide.selected === false);
        assert.deepStrictEqual(render.received, [{ cmd: 'guide', hide: 0 }], 'one guide command');
        await sleep(450);
        guide.press();
        await until('ticked again', () => render.hide === 1 && guide.selected === true);
        assert.deepStrictEqual(render.received[1], { cmd: 'guide', hide: 1 });
        render.received.length = 0;
        console.log('ok   Hide BMW\'s turn box: ticked as the render says, each press flips it through the render');

        render.guideDisabled = 1;
        render.announce(render.state, render.reason);
        await until('unavailable', () => guide.enabled === false && guide.selected === false &&
            guide.text === "Hide BMW's turn box");
        await sleep(450);
        guide.press();
        await sleep(100);
        assert.deepStrictEqual(render.received, [], 'no command while unavailable');
        render.guideDisabled = 0;
        render.announce(render.state, render.reason);
        await until('available again', () => guide.enabled === true && guide.selected === true &&
            guide.text === "Hide BMW's turn box");
        console.log('ok   held off by the cluster renderer: greyed and unticked, its label kept, presses send nothing');

        /* ---- where the map shows, and the HUD ---- */
        const showOn = byName.wocShowOn;
        const size = byName.wocHudSize;
        mode.hud_standard_width_pct = 85;
        render.announce(render.state, render.reason);
        await until('compact HUD: Standard is at the largest slider position', () =>
            size.text === 'Size: Standard' && size.cells['0:Value'] === 11);
        delete mode.hud_standard_width_pct;
        render.announce(render.state, render.reason);
        const hudRows = () => ['wocHudKeep', 'wocHudSize', 'wocHudLeft', 'wocHudRight', 'wocHudUp', 'wocHudDown'].map((n) => byName[n].enabled);
        await until('the cluster, the HUD off', () => showOn.shown() === 'Show on: Map mode' && showOn.enabled === true &&
            byName.wocHud.text === 'HUD map: Off' && size.text === 'Size: Standard' && size.cells['0:Value'] === 5 &&
            byName.wocHudPos.text === 'Position: Centre');
        assert(hudRows().every((e) => e === false) && byName.wocHudCentre.enabled === false, 'the size and position greyed while off');
        render.received.length = 0;
        size.turn(1);
        await until('a greyed slider turned: back where it was', () => size.cells['0:Value'] === 5);
        assert.deepStrictEqual(render.received, [], 'nothing sent');
        showOn.pick(1);
        await until('the HUD alone', () => render.hud === 1 && render.cluster === 0 && showOn.shown() === 'Show on: HUD mode' &&
            byName.wocHud.text === 'HUD map: Showing' && byName.wocGuide.enabled === false);
        render._broadcast(Object.assign(render._status(), { hud_state: 'starting', hud_waiting_for_display: 1 }));
        await until('the HUD frame was sent and waits for the display',
            () => byName.wocHud.text === 'HUD map: Waiting for the instrument cluster');
        render.announce(render.state, render.reason);
        await until('the HUD display confirmed', () => byName.wocHud.text === 'HUD map: Showing');
        await until('the size and position enabled', () => hudRows().every((e) => e === true));
        assert.deepStrictEqual(render.received, [{ cmd: 'hud', on: '1' }, { cmd: 'cluster', on: '0' }], 'the HUD on, then the cluster off');
        await until('saved', () => patch.count('hud') === 1 && patch.count('cluster') === 1);
        size.turn(1);
        await until('larger', () => size.text === 'Size: 60 %' && render.hudWidth === 60 && size.cells['0:Value'] === 6);
        await until('saved', () => patch.received.some((m) => m.cmd === 'hud-size' && m.hud_width_pct === 60));
        size.turn(-1);
        size.turn(-1);
        await until('smaller', () => size.text === 'Size: 50 %' && render.hudWidth === 50);
        const zoom = byName.wocHudZoom;
        assert.strictEqual(zoom.visible, false, 'ordinary HUD has no zoom');
        mode.hud_zoom_pct = 100;
        render.announce(render.state, render.reason);
        await until('compact HUD offers its separate zoom setting', () => zoom.visible && zoom.enabled &&
            zoom.shown() === 'Map zoom: 100 %');
        zoom.pick(6);
        await until('160% is saved and leaves the HUD size at 50%', () => zoom.shown() === 'Map zoom: 160 %' &&
            render.hudWidth === 50 && patch.received.some((m) => m.cmd === 'layout' && m.hud_zoom_pct === 160));
        delete mode.hud_zoom_pct;
        render.announce(render.state, render.reason);
        await until('the zoom picker hides when the compact HUD is unavailable', () => !zoom.visible);
        byName.wocHudLeft.emit('action');
        await until('moved', () => byName.wocHudPos.text === 'Position: 10 px left' && byName.wocHudCentre.enabled === true);
        /* the HUD map over BMW's pop-ups: gives way by default; a press keeps it shown, the render's answer ticks it, patchd saves it */
        const keep = byName.wocHudKeep;
        await until('the move at the render', () => render.hudX === -10);
        assert(keep.enabled === true && keep.selected === false && keep.text === "Keep HUD map over BMW's pop-ups", 'gives way by default');
        render.received.length = 0;
        keep.press();
        await until('kept shown', () => render.hudKeep === 1 && keep.selected === true);
        assert.deepStrictEqual(render.received, [{ cmd: 'hud', hud_keep_shown: '1' }], 'one command to the render');
        await until('saved', () => patch.received.some((m) => m.cmd === 'hud-keep-shown' && m.on === 1) && patch.map.hud_keep_shown === 1);
        await sleep(450);
        keep.press();
        await until('gives way again', () => render.hudKeep === 0 && keep.selected === false && patch.map.hud_keep_shown === 0);
        render.hudKeep = null;   /* a render without the setting */
        render.announce(render.state, render.reason);
        await until('a render without it: greyed, unticked', () => keep.enabled === false && keep.selected === false);
        render.received.length = 0;
        await sleep(450);
        keep.press();
        await until('a greyed checkbox pressed: unticked again', () => keep.selected === false);
        await sleep(100);
        assert.deepStrictEqual(render.received, [], 'nothing sent');
        render.hudKeep = 0;
        render.announce(render.state, render.reason);
        await until('enabled again', () => keep.enabled === true);
        await sleep(450);
        /* A HUD mapping error preserves the stored both-displays choice. */
        render.cluster = 1;
        render.hudState = 'disabled';
        render.announce(render.state, render.reason);
        await until('disabled after errors', () => byName.wocHud.text === 'HUD map: Disabled after errors' &&
            showOn.shown() === 'Show on: Map mode + HUD' && byName.wocGuide.enabled === true &&
            hudRows().every((e) => e === false) && byName.wocHudCentre.enabled === false);
        render.hudState = null;
        render.received.length = 0;
        showOn.pick(0);
        await until('the cluster again', () => render.hud === 0 && showOn.shown() === 'Show on: Map mode' && byName.wocHud.text === 'HUD map: Off');
        assert.deepStrictEqual(render.received, [{ cmd: 'hud', on: '0' }], 'Map mode turns only the HUD off');
        render.received.length = 0;
        /* Off: the map on neither, both rows Off, the HUD's rows and the turn box greyed, saved; both again, Off from
         * both, Cluster again */
        const offShown = () => showOn.shown() === 'Show on: Off' &&
            byName.wocHud.text === 'HUD map: Off' && byName.wocGuide.enabled === false && hudRows().every((e) => e === false) &&
            byName.wocHudCentre.enabled === false && showOn.enabled === true;
        const saves = () => patch.received.filter((m) => /^(cluster|hud)$/.test(m.cmd)).length;
        let saved = saves();
        await sleep(450);
        showOn.pick(3);
        await until('off from the cluster', () => render.cluster === 0 && render.hud === 0 && offShown());
        assert.deepStrictEqual(render.received, [{ cmd: 'cluster', on: '0' }], 'only the cluster off');
        await until('off saved', () => saves() === saved + 1);
        assert.deepStrictEqual(patch.received.slice(-1), [{ cmd: 'cluster', on: 0 }]);
        render.received.length = 0;
        size.turn(1);
        byName.wocHudLeft.emit('action');
        await sleep(100);
        assert.deepStrictEqual(render.received, [], 'greyed while off: nothing sent');
        saved = saves();
        await sleep(450);
        showOn.pick(2);
        await until('both outputs shown', () => render.cluster === 1 && render.hud === 1 &&
            showOn.shown() === 'Show on: Map mode + HUD' && hudRows().every((e) => e === true) && byName.wocGuide.enabled === true);
        assert.deepStrictEqual(render.received, [{ cmd: 'cluster', on: '1' }, { cmd: 'hud', on: '1' }]);
        await until('both outputs saved', () => saves() === saved + 2);
        render.received.length = 0;
        saved = saves();
        await sleep(450);
        showOn.pick(3);
        await until('off from both', () => render.cluster === 0 && render.hud === 0 && offShown());
        assert.deepStrictEqual(render.received, [{ cmd: 'cluster', on: '0' }, { cmd: 'hud', on: '0' }], 'both off');
        await until('off from both saved', () => saves() === saved + 2);
        await sleep(450);
        showOn.pick(0);
        await until('the cluster from off', () => render.cluster === 1 && render.hud === 0 && showOn.shown() === 'Show on: Map mode' &&
            byName.wocGuide.enabled === true);
        render.received.length = 0;
        /* the render on neither (its own configuration): Off shown, a choice to make */
        render.cluster = 0;
        render.announce(render.state, render.reason);
        await until('neither', () => showOn.shown() === 'Show on: Off' && showOn.enabled === true &&
            showOn.cells['1:ItemText'] === 'HUD mode');
        await sleep(450);
        showOn.pick(0);
        await until('the cluster', () => render.cluster === 1 && showOn.shown() === 'Show on: Map mode');
        render.received.length = 0;
        console.log('ok   where the map shows: a drop-down, Cluster by default, each choice through the render and patchd, the HUD on first, ' +
            'Off for neither, the HUD\'s rows and the turn box greyed then; the HUD: off by default with its size and position greyed; ' +
            'the size slider, Position and Keep HUD map over BMW\'s pop-ups change it, the checkbox greyed for a render without it; ' +
            'Disabled after errors greys them');

        /* ---- own settings per driver profile ---- */
        const own = byName.wocProfile;
        /* After empty reads at startup, settings are shared and the checkbox is greyed. */
        await sleep(100);
        assert(own.enabled === false && own.selected === false && own.text === 'Own settings for this driver', 'greyed, unticked');
        assert(patch.received.filter((m) => m.cmd === 'profile').every((m) => m.id === null && m.personal === true),
            'empty reads at startup select the shared settings');
        own.press();
        await until('a greyed checkbox pressed: unticked again', () => own.selected === false);
        await sleep(100);
        assert.strictEqual(patch.count('profile-own'), 0, 'a greyed checkbox pressed asks nothing');
        sessionUser = 'a1b2c3d4-0000-4000-8000-000000000001';
        await until('driver A: enabled, unticked', () => own.enabled === true && own.selected === false);
        await sleep(450);
        own.ticks.length = 0;
        own.press();
        await until('ticked', () => patch.received.some((m) => m.cmd === 'profile-own' && m.id === sessionUser && m.on === 1) &&
            own.selected === true && own.enabled === true);
        await sleep(100);
        assert(own.ticks.every((v) => v === true), `ticked from the press on, never unticked meanwhile: ${JSON.stringify(own.ticks)}`);
        await sleep(450);
        showOn.pick(1);
        await until('A: the HUD alone, saved', () => render.hud === 1 && render.cluster === 0 && showOn.shown() === 'Show on: HUD mode' &&
            patch.map.hud === 1 && patch.map.cluster === 0);
        sessionUser = 'a1b2c3d4-0000-4000-8000-000000000002';
        await until('B, without its own: the shared settings, the cluster', () => render.cluster === 1 && render.hud === 0 &&
            showOn.shown() === 'Show on: Map mode' && own.selected === false && own.enabled === true);
        sessionUser = 'a1b2c3d4-0000-4000-8000-000000000001';
        await until('A again: its HUD, ticked', () => render.hud === 1 && render.cluster === 0 && showOn.shown() === 'Show on: HUD mode' &&
            own.selected === true);
        await sleep(450);
        own.press();
        await until('unticked: the shared settings back', () => own.selected === false && own.enabled === true && render.cluster === 1 &&
            render.hud === 0 && showOn.shown() === 'Show on: Map mode');
        const told = patch.count('profile');
        sessionUser = '';
        await sleep(150);
        assert(own.enabled === true && patch.count('profile') === told && showOn.shown() === 'Show on: Map mode', 'an empty read changes nothing');
        sessionUser = 'a1b2c3d4-0000-4000-8000-000000000001';
        render.received.length = 0;
        console.log('ok   Own settings for this driver: greyed until a profile is read; ticked, the profile keeps its own map settings; ' +
            'a switch moves the render to the other profile\'s or the shared settings; unticked, the shared ones back; an empty read changes nothing');

        byName.ST_OnlineApps_Fullmap.emit('visible', { visible: false });
        await until('sockets closed', () => render._clients.size === 0 && patch._clients.size === 0 && updater._clients.size === 0);
        console.log('ok   hiding the page closes the status sockets');

        render.stream(false);
        patch.announce('patched', 'high', null);
        byName.ST_OnlineApps_Fullmap.emit('visible', { visible: true });
        await until('page reads the current state', () => status.text === 'Status: Patched');
        console.log('ok   a page opened again reads the render\'s current state');

        /* The patch the install wrote, from the daemon: its line, Patch
         * greyed, Remove patch and the restart offered. */
        patch.pending = 'apply';
        patch.announce('unknown', 'high', 'patch written; takes effect at the next head-unit start', 'deferred');
        await until('pending on screen', () => status.text === 'Status: Patched after restart' &&
            byName.wocRestart.visible === true && byName.wocRestart.enabled === true);
        console.log('ok   a pending patch from the daemon: its line and the restart offered');

        /* Before the head-unit start that starts the daemon: from the marker. */
        byName.ST_OnlineApps_Fullmap.emit('visible', { visible: false });
        await until('closed', () => patch._clients.size === 0);
        await patch.close();
        fs.writeFileSync(PENDING, JSON.stringify({ action: 'apply' }) + '\n');
        byName.ST_OnlineApps_Fullmap.emit('visible', { visible: true });
        await until('pending from the marker', () => status.text === 'Status: Patched after restart' &&
            byName.wocRestart.visible === false);
        console.log('ok   installed, the daemon not yet running: the marker\'s pending patch, the restart back in its place');

        /* The daemon up with the pending patch: the restart press reboots once. */
        patch = new FakePatch(PSOCK);
        await patch.listen();
        patch.pending = 'apply';
        patch.announce('unknown', 'high', 'patch written; takes effect at the next head-unit start', 'deferred');
        await until('restart offered', () => byName.wocRestart.visible === true && byName.wocRestart.enabled === true &&
            byName.wocRestartStatus.visible === false);
        /* NSM does not take it: the reason on the restart's line, CarPlay's line as it was */
        patch.rebootFails = 'refused';
        byName.wocRestart.emit('action');
        await until('failed on screen', () => byName.wocRestartStatus.text === 'Restart: Failed, not accepted' &&
            byName.wocRestartStatus.visible === true && status.text === 'Status: Patched after restart' && byName.wocRestart.enabled === true);
        console.log('ok   a failed restart: its reason on the restart\'s own line, CarPlay\'s line unchanged, the button back');
        patch.rebootFails = null;
        await sleep(450);
        byName.wocRestart.emit('action');
        await until('rebooted once more', () => patch.reboots === 2);
        await until('restarting on screen', () => byName.wocRestartStatus.text === 'Restart: In progress' && byName.wocRestart.enabled === false &&
            status.text === 'Status: Patched after restart');
        await sleep(450);
        byName.wocRestart.emit('action');
        await sleep(100);
        assert.strictEqual(patch.count('reboot'), 2, 'a greyed button pressed sends nothing');
        console.log('ok   pressing the restart button restarts the unit once; pressed again while greyed, nothing');

        /* CarPlay's Wi-Fi band: its row while patchd knows it, the line under
         * it on 2.4 GHz only, neither without patchd. */
        const wifi = byName.wocWifi, hint = byName.wocWifiHint;
        assert.deepStrictEqual([wifi.visible, hint.visible], [false, false], 'no band: neither row');
        patch.setWifi({ band: '5', iface: 'p2p-wlan0-0', freq: 5785 });
        await until('5 GHz', () => wifi.visible === true && wifi.text === 'CarPlay Wi-Fi: 5 GHz' && hint.visible === false);
        assert(/^[A-Z][A-Za-z -]+: [0-9]/.test(wifi.text), 'CarPlay Wi-Fi as Name: Value');
        patch.setWifi({ band: '2.4', iface: 'p2p-wlan0-1', freq: 2462 });
        await until('2.4 GHz', () => wifi.text === 'CarPlay Wi-Fi: 2.4 GHz' && wifi.visible === true && hint.visible === true &&
            hint.text === 'Audio may cut out. On your iPhone, turn Wi-Fi off and on.');
        patch.setWifi({ band: '6', iface: 'p2p-wlan0-1', freq: 5955 });
        await until('a band the app does not know', () => wifi.visible === false && hint.visible === false);
        patch.setWifi({ band: '2.4', iface: 'p2p-wlan0-1', freq: 2462 });
        await until('2.4 GHz again', () => wifi.visible === true && hint.visible === true);
        patch.setWifi(null);
        await until('unknown', () => wifi.visible === false && hint.visible === false);
        console.log('ok   CarPlay Wi-Fi: 5 GHz alone, 2.4 GHz with the line under it; neither while the band is unknown');

        assert.deepStrictEqual([...shownOrHidden].filter((name) => !/^wocLogs/.test(name)).sort(),
            ['wocAuraShiftedEdge', 'wocCapture', 'wocCaptureStatus', 'wocFullscreenRetry', 'wocFullscreenRetryHint', 'wocHudZoom', 'wocMapScale',
                'wocModeMapExtension', 'wocPanelRenderer', 'wocPanelRendererHint',
                'wocRestart', 'wocRestartStatus', 'wocSpeedLimitShade', 'wocTurnCardPreview', 'wocTurnCardPreviewLabel',
                'wocTurnCardSize', 'wocWifi', 'wocWifiHint'],
            'only status rows and controls that depend on renderer support can change visibility');
        ['wocGuide', 'wocShowOn', 'wocProfile', 'wocHudSize', 'wocHudLeft', 'wocHudCentre', 'wocHudKeep']
            .forEach((n) => assert.deepStrictEqual([...byName[n].enabledSeen].sort(), [false, true], `${n} greyed and enabled in place`));
        const valueRow = /^[A-Z][A-Za-z ]+: [A-Z0-9\u2014]/;
        ['wocStatus', 'wocHud', 'wocHudSize', 'wocHudPos', 'wocRestartStatus']
            .forEach((n) => assert(valueRow.test(byName[n].text), `${n}: "${byName[n].text}" as Name: Value`));
        console.log('ok   settings stay in place as the system status rows change');

        /* ---- the Logs page ---- */
        const lserver = new FakeLogs(LSOCK);
        await lserver.listen();
        const main = byName.ST_OnlineApps_Fullmap;
        const logsState = byName.ST_OnlineApps_FullmapLogs;
        await until('the Logs button', () => byName.wocLogs.visible === true);
        byName.wocLogs.emit('action');
        await until('Logs opened', () => rhmi.opened.indexOf('ST_OnlineApps_FullmapLogs') >= 0);
        const inactiveBefore = inactiveReports;
        main.emit('visible', { visible: false });
        await sleep(100);
        logsState.emit('visible', { visible: true });
        await until('logs socket open', () => lserver._clients.size === 1);
        await sleep(900);
        assert.strictEqual(inactiveReports, inactiveBefore, 'moving to the Logs page keeps the app shown');
        assert.strictEqual(patch._clients.size, 1, 'and its sockets open');
        await until('logs state shown', () => byName.wocLogsStatus.text === 'Saved logs: None' &&
            byName.wocLogsUrl.text === `Address: ${lserver.url}` && byName.wocLogsSave.enabled === true);
        const qr1 = byName.wocLogsQr.text;
        assert(qr1 && rhmi.handles.has(qr1), 'the QR code shown through a resource handle');
        assert.deepStrictEqual(fs.readFileSync(qr1).slice(0, 8), Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]));
        assert.strictEqual(fs.statSync(qr1).mode & 0o777, 0o644, 'the HMI reads it');
        console.log('ok   Logs opens the Logs page; the app stays shown; the page shows the address and its QR code');

        byName.wocLogsSave.emit('action');
        ['wocLogsStatus', 'wocLogsUrl'].forEach((n) => assert(/^[A-Z][a-z ]+: [A-Z0-9h]/.test(byName[n].text), byName[n].text));
        await until('saved', () => byName.wocLogsStatus.text === 'Saved logs: 1' &&
            /^woc-logs-\d{8}T\d{6}Z\.tar\.gz · 412 KB$/.test(byName.wocLogsRow1.text));
        assert.strictEqual(lserver.count('save'), 1);
        assert.strictEqual(byName.wocLogsRow2.text, '');
        console.log('ok   Save logs saves once and lists the archive');

        const send = byName.wocLogsSend;
        assert(!send.visible, 'old log service and unconfigured server hide the send button');
        const support = { host: 'support.example.invalid', url: 'https://support.example.invalid/v1/fullmap/reports',
            state: 'ready', ready: true };
        lserver.support = support;
        lserver.announce();
        await until('send action with VIN disclosure', () => send.visible && send.enabled &&
            byName.wocLogsSendInfo.text === 'Sends VIN and logs to support.example.invalid');
        assert.strictEqual(lserver.count('send-support'), 0);
        send.press();
        await until('explicit support send', () => lserver.count('send-support') === 1);
        assert.deepStrictEqual(lserver.received.find((msg) => msg.cmd === 'send-support'),
            { cmd: 'send-support' });
        lserver.support = Object.assign({}, support, { state: 'sending', ready: false });
        lserver.announce();
        await until('in-progress send', () => !send.enabled && byName.wocLogsSendStatus.text === 'Sending logs…');
        lserver._broadcast({ ev: 'support-archive',
            source: 'http://127.0.0.1:1234/0123456789abcdef0123456789abcdef/woc-logs-20261229T000000Z.tar.gz',
            destination: 'https://support.example.invalid/v1/fullmap/reports' });
        await until('archive persisted before network sends', () => !!finishSupportReport && lserver.count('support-result') === 1);
        assert.deepStrictEqual(lserver.received.find((msg) => msg.cmd === 'support-result'),
            { cmd: 'support-result', queued: true });
        lserver.support = support;
        lserver.announce();
        finishSupportReport();
        await until('support receipt', () => byName.wocLogsSendStatus.text === 'Logs sent: 1234567890abcdef');
        console.log('ok   support sends only on request, discloses VIN and destination, and shows the receipt');

        lserver.url = 'http://172.16.222.97:8475/fedcba9876543210fedcba9876543210/';
        lserver.announce();
        await until('a new QR code', () => byName.wocLogsUrl.text === `Address: ${lserver.url}` && byName.wocLogsQr.text !== qr1);
        await until('the old one gone', () => !fs.existsSync(qr1) && !rhmi.handles.has(qr1));
        lserver.url = null;
        lserver.announce();
        await until('no address', () => byName.wocLogsUrl.text === 'Address: Wi-Fi hotspot off');
        await until('QR hidden', () => byName.wocLogsQr.visible === false);
        console.log('ok   a new address gets a new QR code, the old one removed; no address hides the QR');

        /* an overlay takes the screen (ROOT_APP gone) and gives it back; the
         * Logs page says nothing of its own */
        lserver.url = 'http://172.16.222.97:8475/0123456789abcdef0123456789abcdef/';
        lserver.announce();
        rhmi.emit('applicationStackChanged', { OVERLAY: 1 });
        await until('hidden: logs socket closed', () => lserver._clients.size === 0);
        rhmi.emit('applicationStackChanged', { ROOT_APP: 1 });
        await until('back: logs socket open', () => lserver._clients.size === 1 && byName.wocLogsUrl.text === `Address: ${lserver.url}` &&
            byName.wocLogsStatus.text !== 'Saved logs: Connecting…');
        console.log('ok   back from an overlay on the Logs page, the logs socket opens again');

        logsState.emit('visible', { visible: false });
        main.emit('visible', { visible: true });
        await until('logs socket closed', () => lserver._clients.size === 0);
        rhmi.emit('applicationStackChanged', { OVERLAY: 1 });
        await sleep(50);
        rhmi.emit('applicationStackChanged', { ROOT_APP: 1 });
        await sleep(200);
        assert.strictEqual(lserver._clients.size, 0, 'back on the main page: no logs socket');

        /* left from the Logs page, launched again from the tile: the main
         * page, no logs socket (which would start the page server) */
        byName.wocLogs.emit('action');
        main.emit('visible', { visible: false });
        logsState.emit('visible', { visible: true });
        await until('on the Logs page', () => lserver._clients.size === 1);
        rhmi.emit('applicationStackChanged', { OTHER_APP: 1 });
        await until('left: logs socket closed', () => lserver._clients.size === 0);
        rhmi.emit('applicationStackChanged', { ROOT_APP: 1 });
        OnlineApp.instance.emit('entryPointExecute', APP_JSON.application.entryPoints[0].uuid);
        await sleep(400);
        assert.strictEqual(lserver._clients.size, 0, 'a tile launch opens no logs socket');
        assert.strictEqual(patch._clients.size, 1, 'the main page\'s sockets are open');
        console.log('ok   launched from the tile after leaving on the Logs page: the main page, no logs socket');
        assert.strictEqual(patch._clients.size, 1, 'the main page keeps its sockets');
        console.log('ok   leaving the Logs page closes the logs socket');

        /* the display language: every row in its words, English for a word it lacks */
        assert.deepStrictEqual(hmiContexts, ['de.bmw.infotainment.hmi.hmicontext.HMIContext HMI_CID'], 'HMIContext HMI_CID followed');
        const de = require('../src/locales.js').find((l) => l.code === 'de');
        const deWords = de.words;
        de.words = { Projection: 'Projektion', 'Save logs': 'Logs speichern',
            'Status: {0}': 'Zustand: {0}', 'Saved logs: {0}': 'Gespeicherte Logs: {0}', "Hide BMW's turn box": 'BMW-Abbiegebox ausblenden',
            'HUD map: {0}': 'Karte im HUD: {0}', 'Show on': 'Anzeigen auf', 'HUD mode': 'HUD-Modus', 'Move left': 'Nach links' };
        const before = ['wocStatus', 'wocLogsStatus', 'wocHud', 'wocHudPos'].map((n) => byName[n].text);
        displayLanguage('DEUTSCH');
        await until('German', () => byName.wocHeadGeneral.text === 'Projektion' && byName.wocLogsSave.text === 'Logs speichern' &&
            byName.wocGuide.text === 'BMW-Abbiegebox ausblenden' && byName.wocStatus.text === before[0].replace(/^Status:/, 'Zustand:') &&
            byName.wocLogsStatus.text.startsWith('Gespeicherte Logs: ') &&
            byName.wocHud.text === before[2].replace(/^HUD map:/, 'Karte im HUD:') && byName.wocShowOn.cells.HeaderText === 'Anzeigen auf' &&
            byName.wocShowOn.cells['1:ItemText'] === 'HUD-Modus' && byName.wocShowOn.cells['0:ItemText'] === 'Map mode' &&
            byName.wocHudLeft.text === 'Nach links');
        assert.strictEqual(byName.wocHudPos.text, before[3], 'a word German lacks: its English');
        displayLanguage('ENGLISCH__US');
        await until('English again', () => byName.wocHeadGeneral.text === 'Projection' &&
            byName.wocLogsSave.text === 'Save logs' && byName.wocGuide.text === "Hide BMW's turn box" && byName.wocStatus.text === before[0] &&
            byName.wocHud.text === before[2] && byName.wocHudLeft.text === 'Move left');
        de.words = deWords;
        console.log('ok   a display language change writes every row again in its words, English for a word it lacks');
        await lserver.close();
    } finally {
        await render.close();
        await patch.close();
        await updater.close();
        [RSOCK, PSOCK, USOCK, PENDING, LSOCK].forEach((p) => { try { fs.unlinkSync(p); } catch (e) { /* gone */ } });
    }
}

/* The app's sockets keep retrying, so the run ends here. */
const scenario = process.argv.includes('--about') ? aboutScenario :
    process.argv.includes('--language') ? languageScenario : main;
scenario().then(() => {
    console.log('all passed');
    exit(0);
}, (err) => {
    console.log(`FAIL ${err && err.stack}`);
    exit(1);
});
