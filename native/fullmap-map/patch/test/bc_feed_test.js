#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 FullView contributors
'use strict';

var assert = require('assert');
var fs = require('fs');
var os = require('os');
var path = require('path');
var vm = require('vm');
var bc = require('../bc_feed.js');

var passed = 0, total = 0;
function ok(name, cond) {
    total++;
    if (cond) passed++;
    process.stdout.write((cond ? 'ok   ' : 'FAIL ') + name + '\n');
}

/* 1. Stalk bitmask 0x40 cycles the five pages on a short press (<= 1200ms). */
(function () {
    var emits = [];
    var sm = bc.createStateMachine('trip', function (snap, reason) {
        emits.push({ page: snap.page, reason: reason });
    });
    ok('initial page is trip', sm.state().page === 'trip');

    /* Other stalk bits (left turn 0x01, high beam 0x04) must not trigger BC. */
    sm.onStalk({ operationColumnStalks: 0x01 }, 1000);
    sm.onStalk({ operationColumnStalks: 0x00 }, 1100);
    ok('non-BC stalk bits ignored', sm.state().page === 'trip' && emits.length === 0);

    /* Short press 1: trip -> tpms */
    sm.onStalk({ operationColumnStalks: 0x40 }, 2000);
    sm.onStalk({ operationColumnStalks: 0x00 }, 2250);
    ok('short press 250ms cycles trip -> tpms', sm.state().page === 'tpms' && emits.length === 1);

    /* Short press 2 at boundary 1200ms: tpms -> media */
    sm.onStalk({ operationColumnStalks: 0x40 }, 3000);
    sm.onStalk({ operationColumnStalks: 0x00 }, 4200);
    ok('short press 1200ms cycles tpms -> media', sm.state().page === 'media');

    /* Long press 1201ms: ignored to preserve OEM trip reset */
    sm.onStalk({ operationColumnStalks: 0x40 }, 5000);
    sm.onStalk({ operationColumnStalks: 0x00 }, 6201);
    ok('long press > 1200ms is ignored', sm.state().page === 'media');

    /* Short presses: media -> energy -> off -> trip. */
    sm.onStalk({ operationColumnStalks: 0x40 }, 7000);
    sm.onStalk({ operationColumnStalks: 0x00 }, 7150);
    ok('cycles media -> energy', sm.state().page === 'energy');
    sm.onStalk({ operationColumnStalks: 0x40 }, 7500);
    sm.onStalk({ operationColumnStalks: 0x00 }, 7650);
    ok('cycles energy -> off', sm.state().page === 'off' && emits[3].page === 'off');
    sm.onStalk({ operationColumnStalks: 0x40 }, 7900);
    sm.onStalk({ operationColumnStalks: 0x00 }, 8050);
    ok('cycles off -> trip', sm.state().page === 'trip');
    sm.dispose();
})();

/* The two Light notifications can deliver the same press out of sync. */
(function () {
    var sm = bc.createStateMachine('tpms');
    var short = 'IndicatorSteeringColumn', complete = 'IndicatorSteeringColumnComplete';
    function edge(source, down, at) {
        return sm.onStalk({ operationColumnStalks: down ? bc.BC_BIT : 0 }, at, source);
    }
    edge(short, false, 1000);
    edge(complete, false, 1010);
    edge(short, true, 1250);
    ok('BC press selects Media', edge(short, false, 1400) && sm.state().page === 'media');
    edge(complete, true, 1450);
    ok('late mirror of the Media press cannot select Energy',
        !edge(complete, false, 1600) && sm.state().page === 'media');
    edge(short, true, 1610);
    ok('a separate fast press on the original channel still selects Energy',
        edge(short, false, 1710) && sm.state().page === 'energy');
    edge(complete, true, 2450);
    ok('a later press reported only on the other channel still works',
        edge(complete, false, 2600) && sm.state().page === 'off');
    sm.dispose();
})();

/* A profile switch restores a page and cancels a press started in the old profile. */
(function () {
    var dir = fs.mkdtempSync(path.join(os.tmpdir(), 'fullmap-bc-profiles-'));
    var profiles = path.join(dir, 'bc.profile');
    var shared = path.join(dir, 'bc.state');
    var a = 'a'.repeat(64), b = 'b'.repeat(64);
    ok('shared BC page when there is no profile slot', bc.pageFile(profiles, shared) === shared);
    fs.writeFileSync(profiles, a + '\n');
    ok('driver A uses its own BC page file', bc.pageFile(profiles, shared) === shared + '.' + a);
    fs.writeFileSync(profiles, b + '\n');
    ok('driver B uses a different BC page file', bc.pageFile(profiles, shared) === shared + '.' + b);
    fs.writeFileSync(profiles, '../outside\n');
    ok('invalid BC slot falls back to the shared page', bc.pageFile(profiles, shared) === shared);
    fs.unlinkSync(profiles);
    fs.rmdirSync(dir);
    var reasons = [];
    var sm = bc.createStateMachine('media', function (snap, reason) { reasons.push(reason); });
    sm.onStalk({ operationColumnStalks: 0 }, 900);
    sm.onStalk({ operationColumnStalks: bc.BC_BIT }, 1000);
    sm.selectPage('tpms', 1100);
    sm.onStalk({ operationColumnStalks: 0 }, 1200);
    ok('restoring a profile page does not cycle or save it on the old press release',
        sm.state().page === 'tpms' && reasons.join(',') === 'profile');
    sm.onStalk({ operationColumnStalks: bc.BC_BIT }, 1300);
    sm.onStalk({ operationColumnStalks: 0 }, 1400);
    ok('next short press advances the new profile page', sm.state().page === 'media' && reasons.join(',') === 'profile,page');
    sm.dispose();
})();

/* 2. KombiIF / TPMS / Media parsing */
(function () {
    var k1 = bc.parseKombi('statusBordcomputerTravelData', { distance: 123.4, drivingTimeMinutes: 95 });
    ok('KombiIF travel data parsed', k1 && k1.trip_km_x10 === 1234 && k1.drive_min === 95);
    var k2 = bc.parseKombi('consumptionAverage1BC1', { value: 8.4 });
    var k3 = bc.parseKombi('consumptionAverageElectricBC1', { value: 16.2 });
    var k4 = bc.parseKombi('statusRangeTankStatus', { range: 420 });
    var k5 = bc.parseKombi('displayRangeElectricVehicle', { range: 48 });
    ok('KombiIF consumption & range parsed',
        k2.fuel_x10 === 84 && k3.elec_x10 === 162 && k4.range_km === 420 && k5.ev_range_km === 48);
    var tank = bc.parseKombi('statusRangeTankStatus', { range: 420, mileageKilometre: 168235 });
    var invalid = bc.parseKombi('statusRangeTankStatus', { range: 420, mileageKilometre: 0xffffff });
    var sm = bc.createStateMachine('trip');
    sm.updateData(tank, 1000);
    ok('KombiIF total mileage is separate from trip distance and fuel range',
        tank.odometer_km === 168235 && tank.range_km === 420 && sm.state().trip_km_x10 === -1 &&
        bc.formatSharedFile(sm.state()).indexOf('odometer_km=168235\n') >= 0);
    sm.updateData(invalid, 1200);
    ok('BMW unavailable mileage clears the odometer without clearing fuel range',
        sm.state().odometer_km === -1 && sm.state().range_km === 420);
    sm.dispose();

    var t1 = bc.parseTpms('statusTargetTyrePressure', [2.4, 2.4, 2.4, 2.4]);
    var t2 = bc.parseTpms('statusTyrePressure', [240, 240, 175, 245], t1.tpms_target);
    var t3 = bc.parseTpms('statusTyreTemperature', [28, 29, 34, 27]);
    ok('TPMS pressure normalized & RL low-pressure flagged',
        t1.tpms_target[0] === 240 && t2.tpms_p[2] === 175 &&
        t2.tpms_w[0] === 0 && t2.tpms_w[2] === 1 && t3.tpms_t[2] === 34);

    var m1 = bc.parseMedia({ title: '晴天\nLive', artist: '周杰伦', playbackState: 'PLAYING', position: 65, duration: 240 });
    ok('Media metadata parsed and sanitized',
        m1.title === '晴天 Live' && m1.artist === '周杰伦' && m1.playing === 1 &&
        m1.pos_s === 65 && m1.dur_s === 240);

    var rk1 = bc.parseKombi('statusBordcomputerTravelData', { rideDurationHours: 1, rideDurationMinutes: 30, wayPassed: 16 });
    var rk2 = bc.parseKombi('statusConsumptionAverageElectricVehicle', { consumptionAverageElectricVehicleBC1: 175 });
    var rk3 = bc.parseKombi('displayRangeElectricVehicle', { displayRangeElectricVehicle: 372 });
    ok('Real ID7 KombiIF payloads parsed',
        rk1.trip_km_x10 === 160 && rk1.drive_min === 90 && rk2.elec_x10 === 175 && rk3.ev_range_km === 372);

    var ecoIce = bc.parseKombi('statusECORange', { displayRangeECO: 28 });
    var zeroElec = bc.parseKombi('statusConsumptionAverageElectricVehicle', { consumptionAverageElectricVehicleBC1: 0 });
    var zeroEvR = bc.parseKombi('displayRangeElectricVehicle', { displayRangeElectricVehicle: 0 });
    ok('Pure ICE ECO bonus and zero EV sentinels do not set EV fields',
        ecoIce === null && zeroElec === null && zeroEvR === null);

    var rt1 = bc.parseTpms('statusTargetTyrePressure', { targetPressureTyreFLH: 25, targetPressureTyreFRH: 25, targetPressureTyreRLH: 29, targetPressureTyreRRH: 29 });
    var rt2 = bc.parseTpms('statusTyrePressure', { actualValuePressureTyreFLH: 25, actualValuePressureTyreFRH: 25, actualValuePressureTyreRLH: 25, actualValuePressureTyreRRH: 26 }, rt1.tpms_target);
    var rt3 = bc.parseTpms('statusTyreTemperature', { actualValueTemperatureTyreFLH: 60, actualValueTemperatureTyreFRH: 59, actualValueTemperatureTyreRLH: 60, actualValueTemperatureTyreRRH: 59 });
    ok('Real ID7 TPMS payloads parsed (offset -40C & target diff)',
        rt1.tpms_target[2] === 290 && rt2.tpms_p[0] === 250 && rt2.tpms_w[0] === 0 && rt2.tpms_w[2] === 1 && rt3.tpms_t[0] === 20 && rt3.tpms_t[1] === 19);

    var coldTyres = bc.parseTpms('statusTyreTemperature', {
        actualValueTemperatureTyreFLH: 44, actualValueTemperatureTyreFRH: 45,
        actualValueTemperatureTyreRLH: 46, actualValueTemperatureTyreRRH: 45
    });
    ok('Cold tyre readings match the four stock iDrive temperatures',
        coldTyres.tpms_t.join(',') === '4,5,6,5');
    var partialTyres = bc.parseTpms('statusTyreTemperature', {
        actualValueTemperatureTyreFRH: 65535, actualValueTemperatureTyreRLH: 0,
        actualValueTemperatureTyreRRH: 35
    });
    ok('Missing or unavailable wheels do not prevent decoding the remaining raw temperatures',
        partialTyres.tpms_t.join(',') === '-999,-999,-40,-5');

    var rm1 = bc.parseMedia([
        { key: 'ARTIST', value: { stringValue: '望故乡' } },
        { key: 'TITLE', value: { stringValue: '稻香' } },
        { key: 'COVER_FILE', value: { stringValue: '/tmp/cover_art.jpg' } }
    ]);
    var rm2 = bc.parseMedia({ elapsed: 8438, total: 248139 });
    var rm3 = bc.parseMedia('PLAYER_STATE_PLAY');
    ok('Real ID7 MediaPlayer payloads parsed',
        rm1.title === '稻香' && rm1.artist === '望故乡' &&
        rm1.cover_file === '/tmp/cover_art.jpg' &&
        rm2.pos_s === 8 && rm2.dur_s === 248 && rm3.playing === 1);
})();

/* 3. Throttling <= 12.5 Hz (THROTTLE_MS=80) for silky-smooth real-time energy widget */
(function () {
    var emits = 0;
    var sm = bc.createStateMachine('trip', function () { emits++; });
    sm.updateData({ range_km: 400 }, 10000);
    sm.updateData({ range_km: 399 }, 10020);
    sm.updateData({ range_km: 398 }, 10050);
    ok('rapid data updates throttled to 1 immediate emit within 80ms window', emits === 1);
    sm.updateData({ range_km: 397 }, 10100);
    ok('next update >= 80ms emits immediately', emits === 2);

    var shared = bc.formatSharedFile(sm.state());
    ok('formatSharedFile emits key=value lines',
        shared.indexOf('page=trip\n') >= 0 && shared.indexOf('range_km=397\n') >= 0 &&
        shared.indexOf('cover_rev=0\n') >= 0);
    sm.dispose();
})();

/* 4. FES + Climate2 + aux pure SOME/IP energy model */
(function () {
    var stopped = bc.computeFesEnergy({ speedKmh: 0, rpm: 0, trqNm: 0, pwrKw: 0, crankNm: 0, effMode: 32, acCompRaw: 127 });
    ok('stopped returns 0 kWh/100km and 0 bars', stopped.inst_elec_x10 === 0 && stopped.drive_pct === 0 && stopped.recup_pct === 0);

    var drive = bc.computeFesEnergy({ speedKmh: 50, rpm: 3000, trqNm: 30, pwrKw: 10, crankNm: 30, effMode: 264, acCompRaw: 0 });
    /* driveKw = 10*0.74 = 7.4, aux = 0.4 -> 7.8 kW @ 50 km/h = 15.6 kWh/100km */
    ok('drive overrides stale effMode=264 and computes kWh/100km',
        drive.recup_pct === 0 && drive.drive_pct > 0 && drive.inst_elec_x10 === 156);

    var withAc = bc.computeFesEnergy({ speedKmh: 50, rpm: 3000, trqNm: 30, pwrKw: 10, crankNm: 30, effMode: 288, acCompRaw: 254 });
    /* adds 3.5 kW AC -> 11.3 kW @ 50 km/h = 22.6 kWh/100km */
    ok('Climate2 AC compressor load adds to total consumption',
        withAc.inst_elec_x10 === 226 && withAc.inst_elec_x10 > drive.inst_elec_x10);

    var regen = bc.computeFesEnergy({ speedKmh: 30, rpm: 1500, trqNm: 0, pwrKw: 0, crankNm: -19, effMode: 264, acCompRaw: 0 });
    ok('regen sets inst_elec_x10=0 and recup_pct from 0.5 Nm/bit crank torque',
        regen.inst_elec_x10 === 0 && regen.drive_pct === 0 && regen.recup_pct === 15);
})();

/* 4. Cover art single/multi-chunk reassembly and deduplication */
(function () {
    var tmpCover = path.join(os.tmpdir(), 'bc_feed_cover_test_' + process.pid);
    var revs = [];
    var cm = bc.createCoverManager({
        coverPath: tmpCover,
        onRev: function (r) { revs.push(r); }
    });
    var sample1 = Buffer.from([0x89, 0x50, 0x4e, 0x47, 1, 2, 3, 4, 5, 6]);
    var okSingle = cm.feedCoverArt({ coverArt: sample1, coverArtId: '10', trackId: '1', totalSize: sample1.length, offset: 0 }, 1000);
    ok('single-chunk coverArt writes file and increments rev',
        okSingle && cm.rev() === 1 && Buffer.compare(fs.readFileSync(tmpCover), sample1) === 0);

    var dup = cm.feedCoverArt({ coverArt: sample1, coverArtId: '10', trackId: '1', totalSize: sample1.length, offset: 0 }, 1100);
    ok('duplicate coverArt payload is deduplicated', !dup && cm.rev() === 1);

    var partA = Buffer.from([0xff, 0xd8, 0xff, 0xe0, 10, 20]);
    var partB = Buffer.from([30, 40, 0xff, 0xd9]);
    var full2 = Buffer.concat([partA, partB]);
    var mid = cm.feedCoverArt({ coverArt: partA, coverArtId: '11', trackId: '2', totalSize: full2.length, offset: 0 }, 1200);
    var fin = cm.feedCoverArt({ coverArt: partB, coverArtId: '11', trackId: '2', totalSize: full2.length, offset: partA.length }, 1250);
    ok('multi-chunk coverArt reassembles and writes complete file',
        !mid && fin && cm.rev() === 2 && Buffer.compare(fs.readFileSync(tmpCover), full2) === 0);

    cm.feedCoverArt({ coverArt: Buffer.alloc(0), totalSize: 0 }, 1300);
    ok('transient empty coverArt keeps cover intact (anti-flicker)',
        cm.rev() === 2 && fs.existsSync(tmpCover));
    cm.clearCover(1350);
    ok('explicit clearCover removes file and advertises no artwork',
        cm.rev() === 0 && !fs.existsSync(tmpCover));
    ok('artwork after clear uses a new revision even when the zero snapshot is coalesced',
        cm.applyBytes(sample1, 1360) && cm.rev() === 3 &&
        revs.join(',') === '1,2,0,3' && Buffer.compare(fs.readFileSync(tmpCover), sample1) === 0);
    try { if (fs.existsSync(tmpCover)) fs.unlinkSync(tmpCover); } catch (e) {}
})();

/* Run the actual entry point with temporary state files and a mocked vehicle bus. */
async function testStartup() {
    var dir = fs.mkdtempSync(path.join(os.tmpdir(), 'fullmap-bc-startup-'));
    var profile = path.join(dir, 'bc.profile');
    var state = path.join(dir, 'bc.state');
    var output = path.join(dir, 'bc.out');
    var a = 'a'.repeat(64), b = 'b'.repeat(64);
    var short = 'IndicatorSteeringColumn', complete = 'IndicatorSteeringColumnComplete';
    var power = 'statusPowerRelativHybrid', fuel = 'statusBordcomputerAverage';
    var services = {
        'de.bmw.body.Light': { events: { [short]: true, [complete]: true } },
        'de.bmw.infotainment.KombiIF': { fields: { [fuel]: true } },
        'de.bmw.infotainment.vehicle.Vehicle2': { events: { statusCarSpeed2: true } },
        'de.bmw.infotainment.vehicle.CDS2': { events: { statusInjectionVolume: true } },
        'de.bmw.infotainment.drivingexcitement.Efficiencytainment2': { fields: { [power]: true } }
    };
    var source = fs.readFileSync(require.resolve('../bc_feed.js'), 'utf8');
    var subscriptions, profileChanged, now = 1000;
    var logs = [];
    function send(field, value) {
        now += 150;
        subscriptions[field](value);
    }
    function read(file) { return fs.readFileSync(file, 'utf8'); }
    async function boot() {
        subscriptions = {};
        var localModule = {};
        var mockFs = Object.create(fs);
        mockFs.readFileSync = function (file, encoding) {
            return file === '/etc/oap/someip/someip-interfaces.json' ? '{}' : fs.readFileSync(file, encoding);
        };
        mockFs.watchFile = function (file, options, callback) { profileChanged = callback; };
        function localRequire(name) {
            if (name === 'fs') return mockFs;
            if (name === './pmg_schema.js') return function (_, service) {
                if (!services[service]) throw new Error('fixture has no such service');
                return services[service];
            };
            if (name === '/usr/lib/someip.node') return {
                buildProxy: function () { return {
                    init: function () { return Promise.resolve(); },
                    subscribe: function (spec) { subscriptions[spec.name] = spec.onReceive; },
                    getValue: function () { return Promise.resolve(); }
                }; }
            };
            return require(name);
        }
        localRequire.main = localModule;
        vm.runInNewContext(source, {
            module: localModule, require: localRequire,
            process: { argv: [], pid: process.pid, env: {
                WOC_BC_PROFILE: profile, WOC_BC_STATE: state, WOC_BC_OUT: output,
                WOC_BC_COVER: path.join(dir, 'cover')
            } },
            console: { log: function (line) { logs.push(line); }, error: console.error }, Date: { now: function () { return now; } },
            setTimeout: function () {}, clearTimeout: function () {}, setInterval: function () {}
        });
        await new Promise(function (resolve) { setImmediate(resolve); });
    }
    try {
        fs.writeFileSync(profile, a + '\n');
        fs.writeFileSync(state, 'trip\n');
        fs.writeFileSync(state + '.' + a, 'media\n');
        fs.writeFileSync(state + '.' + b, 'tpms\n');
        fs.writeFileSync(output, 'page=energy\n');
        await boot();
        ok('startup restores the active driver\'s Media from persistent state', /^page=media$/m.test(read(output)));
        send(fuel, { consumptionAverage1BC1: 87 });
        send(power, { displayActualValuePowerRelativeDrivingElectric: 15, displayActualValuePowerRelativeRecuperation: 15 });
        ok('mild hybrid startup telemetry updates readings and keeps Media',
            /^page=media$/m.test(read(output)) && /^fuel_x10=87$/m.test(read(output)) && /^drive_pct=15$/m.test(read(output)));
        send('statusCarSpeed2', { speedVehicleCentreOfGravity: 40 * 64 });
        send('statusInjectionVolume', { injectionVolumeFuelEngine: 1000 });
        now += 150;
        send('statusInjectionVolume', { injectionVolumeFuelEngine: 2500 });
        ok('instant fuel data keeps a measured value above the 30 L/100 km scale',
            /^inst_fuel_x10=450$/m.test(read(output)));
        send(short, { operationColumnStalks: 0 });
        send(complete, { operationColumnStalks: 0x40 });
        send(complete, { operationColumnStalks: 0 });
        ok('held startup sample cannot replace the saved Media page',
            /^page=media$/m.test(read(output)) && read(state + '.' + a) === 'media\n');
        send(complete, { operationColumnStalks: 0x40 });
        send(complete, {});
        send(short, { operationColumnStalks: 0 });
        ok('invalid payload and the other channel cannot release a BC press', /^page=media$/m.test(read(output)));
        send(short, { operationColumnStalks: 0x40 });
        send(complete, { operationColumnStalks: 0 });
        send(short, { operationColumnStalks: 0 });
        ok('one real press mirrored by both channels switches once and persists',
            /^page=energy$/m.test(read(output)) && read(state + '.' + a) === 'energy\n');
        await boot();
        ok('next restart keeps the deliberately selected Energy page', /^page=energy$/m.test(read(output)));
        send(short, { operationColumnStalks: 0 });
        send(short, { operationColumnStalks: bc.BC_BIT });
        send(short, { operationColumnStalks: 0 });
        ok('the next BC press publishes and saves the blank page for driver A',
            /^page=off$/m.test(read(output)) && read(state + '.' + a) === 'off\n');
        await boot();
        send(fuel, { consumptionAverage1BC1: 92 });
        ok('restart and incoming telemetry keep BC blank',
            /^page=off$/m.test(read(output)) && /^fuel_x10=92$/m.test(read(output)));
        fs.writeFileSync(profile, b + '\n');
        profileChanged();
        ok('switching drivers restores their own BC page', /^page=tpms$/m.test(read(output)) && read(state) === 'trip\n');
        fs.writeFileSync(profile, a + '\n');
        profileChanged();
        ok('returning to driver A restores the blank BC page', /^page=off$/m.test(read(output)));
        ok('journal distinguishes a saved page on startup, a press and a profile change',
            logs.indexOf('[bc_feed] page=media reason=init scope=personal') >= 0 &&
            logs.indexOf('[bc_feed] page=energy reason=page scope=personal source=' + complete + ' saved=yes') >= 0 &&
            logs.indexOf('[bc_feed] page=tpms reason=profile scope=personal') >= 0);
    } finally {
        fs.readdirSync(dir).forEach(function (file) { fs.unlinkSync(path.join(dir, file)); });
        fs.rmdirSync(dir);
    }
}

testStartup().then(function () {
    console.log('bc_feed_test: ' + passed + '/' + total + ' passed');
    assert.strictEqual(passed, total);
}).catch(function (err) {
    console.error(err.stack);
    process.exitCode = 1;
});
