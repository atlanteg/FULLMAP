#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

require('./head_unit_env.js');

var assert = require('assert');
var crypto = require('crypto');
var fs = require('fs');
var net = require('net');
var path = require('path');
var cp = require('child_process');
var tmp = require('./tmp.js');

var dir = tmp.dir(), state = path.join(dir, 'state'), runtime = path.join(dir, 'run');
var storeStatus = path.join(state, 'status.json'), runtimeStatus = path.join(runtime, 'status.json');
var sock = path.join(dir, 'p.sock'), carplay = path.join(dir, 'carplay'), aapd = path.join(dir, 'aapd');
var cpMode = path.join(dir, 'cp-mode'), aaMode = path.join(dir, 'aa-mode');
var cpRecord = path.join(state, 'inmem-carplay.json'), cpPlan = path.join(state, 'inmem-carplay.plan');
var armError = path.join(state, 'inmem-carplay.armerror'), aaRecord = aapd + '.fullmap-patch.json';
var fixture = path.join(dir, 'status-fixture.js'), bin = path.join(dir, 'bin');

fs.mkdirSync(state);
fs.mkdirSync(runtime, 0o755);
fs.mkdirSync(bin);
fs.writeFileSync(path.join(bin, 'journalctl'), '#!/bin/sh\nexit 0\n', { mode: 0o755 });
fs.writeFileSync(carplay, 'fixture carplay');
fs.writeFileSync(aapd, 'fixture Android Auto');
function fixtureMain() {
    var fs = require('fs');
    var target = process.argv[process.argv.indexOf('--target') + 1];
    var car = target === process.env.WOC_CARPLAY;
    var mode = fs.readFileSync(car ? process.env.TEST_CP_MODE : process.env.TEST_AA_MODE, 'utf8');
    if (mode === 'error') {
        process.stderr.write('Error: Cannot find module fixture\n');
        process.exit(1);
    }
    if (mode === 'signal') process.kill(process.pid, 'SIGTERM');
    console.log('size: 100\nknown: yes, pristine\nbackup: none\nproven: yes\ncoding: KI_KOMBI_VARIANT 7');
    console.log(car ? 'variant: ORIGINAL\nsink: ORIGINAL'
        : 'gate: ORIGINAL\nselfstart-call: ORIGINAL\nselfstart-guard: ORIGINAL\nscreen: ORIGINAL\ngeometry: ORIGINAL');
    console.log('end: complete');
}
fs.writeFileSync(fixture, '(' + fixtureMain.toString() + ')();\n');

function versioned(file, values) {
    var st = fs.statSync(file);
    return Object.assign({ ino: st.ino, size: st.size, mtime: st.mtime.getTime() }, values);
}
function carplayEnabled(on) {
    fs.writeFileSync(cpPlan, 'fixture plan');
    var planSha256 = crypto.createHash('sha256').update(fs.readFileSync(cpPlan)).digest('hex');
    fs.writeFileSync(cpRecord, JSON.stringify(versioned(carplay, { v: 1, enabled: on, planSha256: planSha256 })));
}
function writeMode(file, mode) { fs.writeFileSync(file, mode); }
function problem() {
    try { return JSON.parse(fs.readFileSync(storeStatus, 'utf8')).problem || ''; }
    catch (e) { if (e.code === 'ENOENT') return ''; throw e; }
}
function sleep(ms) { return new Promise(function (resolve) { setTimeout(resolve, ms); }); }
async function waitFor(test, predicate) {
    for (var end = Date.now() + 12000; Date.now() < end;) {
        if (predicate()) return;
        await sleep(40);
    }
    assert.fail(test + ': ' + problem());
}
function status() {
    return new Promise(function (resolve, reject) {
        var c = net.connect(sock), text = '';
        c.setEncoding('utf8');
        c.setTimeout(10000, function () { c.destroy(new Error('patchd status timeout')); });
        c.on('error', reject);
        c.on('data', function (d) {
            text += d;
            var i;
            while ((i = text.indexOf('\n')) >= 0) {
                var msg = JSON.parse(text.slice(0, i));
                text = text.slice(i + 1);
                if (msg.ev === 'status') { c.destroy(); resolve(msg); return; }
            }
        });
    });
}
async function expect(text) {
    // Coalesced UI reads may see the last status while a boot probe is running.
    for (var i = 0; i < 15; i++) {
        await status();
        if (problem() === text) return;
        await sleep(30);
    }
    assert.strictEqual(problem(), text);
}
async function start() {
    try { fs.unlinkSync(sock); } catch (e) { if (e.code !== 'ENOENT') throw e; }
    var child = cp.spawn(process.execPath, [path.join(__dirname, '..', 'patchd.js')], {
        env: Object.assign({}, process.env, {
            PATH: bin + path.delimiter + process.env.PATH,
            WOC_PATCH_SOCK: sock,
            WOC_STATE_DIR: state,
            WOC_STORE_STATUS_RUN: runtimeStatus,
            WOC_CAPTURE_SOCK: path.join(dir, 'no-capture.sock'),
            WOC_LAYOUT_RUN: path.join(dir, 'layouts'),
            WOC_PRELOAD_DIR: path.join(dir, 'preload'),
            WOC_CARPLAY: carplay,
            WOC_AAPD: aapd,
            WOC_AAPD_CONF: path.join(dir, 'aapd.conf'),
            WOC_CARPLAY_PATCHER: fixture,
            WOC_AAPD_PATCHER: fixture,
            TEST_CP_MODE: cpMode,
            TEST_AA_MODE: aaMode
        }),
        stdio: ['ignore', 'pipe', 'inherit']
    });
    var ready = false, output = '';
    child.stdout.setEncoding('utf8');
    child.stdout.on('data', function (chunk) {
        if (ready) return;
        output += chunk;
        ready = output.indexOf('patchd listening on ' + sock + '\n') >= 0;
    });
    await waitFor('patchd listening', function () { return ready; });
    return child;
}
function stop(child, signal) {
    return new Promise(function (resolve) {
        child.once('exit', resolve);
        child.kill(signal || 'SIGTERM');
    });
}

async function main() {
    var cpFailure = 'CarPlay patch status check failed', aaFailure = 'Android Auto patch status check failed';
    writeMode(cpMode, 'error');
    writeMode(aaMode, 'error');
    var child = await start();
    await expect('');
    assert(!fs.existsSync(runtimeStatus), 'without patch ownership, do not publish a problem');
    await stop(child);

    carplayEnabled(true);
    child = await start();
    await waitFor('boot publishes without opening the app', function () { return problem() === cpFailure; });
    assert.strictEqual(fs.readlinkSync(storeStatus), runtimeStatus);
    assert.strictEqual(fs.statSync(storeStatus).mode & 0o777, 0o644, 'updater can read via the tool path');
    var firstStat = fs.statSync(runtimeStatus);
    await expect(cpFailure);
    assert.strictEqual(fs.statSync(runtimeStatus).ino, firstStat.ino, 'an unchanged warning is not rewritten');

    writeMode(cpMode, 'ok');
    await expect('');
    assert(!fs.existsSync(storeStatus), 'healthy status clears the warning');
    fs.writeFileSync(armError, 'fixture arm failure\n');
    await expect('CarPlay patch could not be prepared for startup');
    fs.writeFileSync(path.join(dir, 'activation-pending'), JSON.stringify({ action: 'apply' }));
    await expect('');
    fs.unlinkSync(path.join(dir, 'activation-pending'));
    await expect('CarPlay patch could not be prepared for startup');
    carplayEnabled(false);
    await expect('');

    carplayEnabled(true);
    fs.unlinkSync(armError);
    writeMode(cpMode, 'signal');
    await expect('');
    fs.writeFileSync(aaRecord, JSON.stringify(versioned(aapd, { patched: true })));
    await expect(aaFailure);
    writeMode(cpMode, 'error');
    await expect(cpFailure + ' · ' + aaFailure);
    fs.writeFileSync(aaRecord, JSON.stringify(versioned(aapd, { patched: false, by: 'recovery' })));
    await expect(cpFailure);

    await stop(child);
    assert(!fs.existsSync(storeStatus), 'graceful stop clears the active warning');
    child = await start();
    await expect(cpFailure);
    await stop(child, 'SIGKILL');
    // systemd removes RuntimeDirectory even when patchd cannot clean up.
    fs.unlinkSync(runtimeStatus);
    fs.rmdirSync(runtime);
    assert.strictEqual(problem(), '', 'older package after rollback or reboot sees no persisted warning');
    child = await start();
    await expect('');
    assert(!fs.existsSync(runtimeStatus), 'missing runtime directory does not break UI replies');
    await stop(child);

    fs.mkdirSync(runtime, 0o755);
    fs.writeFileSync(storeStatus, '{"problem":"other publisher"}\n');
    child = await start();
    await expect('other publisher');
    await stop(child);
    assert.strictEqual(problem(), 'other publisher', 'patchd never changes an independently owned status file');
    console.log('Store patch status: ownership, boot, failures, pending, recovery, runtime cleanup and foreign status passed');
}

main().catch(function (e) { console.error(e.stack); process.exitCode = 1; }).then(function () {
    if (process.exitCode) process.exit(process.exitCode);
});
