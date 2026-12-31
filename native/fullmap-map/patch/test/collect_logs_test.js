#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Robert Nisipeanu
/* collect-logs.sh's wifi.txt, with stand-in /proc/net/dev, patchd's band
 * file, journalctl and dmesg: the band as patchd wrote it, each P2P
 * interface's counters and no other interface's, and the kernel's 802.1X
 * and DHCP lines for the P2P interfaces from the journal, from dmesg when
 * the journal has none, the last 60; "(none)" for what is missing. */
'use strict';
var assert = require('assert');
var cp = require('child_process');
var crypto = require('crypto');
var fs = require('fs');
var path = require('path');
var tmp = require('./tmp.js');

var SCRIPT = path.join(__dirname, '..', '..', 'tools', 'collect-logs.sh');
var dir = tmp.dir();
var bin = path.join(dir, 'bin');
fs.mkdirSync(bin);
fs.symlinkSync(process.execPath, path.join(bin, 'node'));
var DEV = path.join(dir, 'net-dev'), BAND = path.join(dir, 'wifi-band.json');
var KERNEL = path.join(dir, 'journal-kernel'), DMESG = path.join(dir, 'dmesg-out'), CONNMAN = path.join(dir, 'connman-out');
var RENDERER = path.join(dir, 'journal-renderer');
var missingLibrary = ': cannot open shared object file: No such file or directory';
var rendererJournal = [
    '[   10.100000] cluster-render-idrive7: error while loading shared libraries: libramses-shared-lib-wayland-ivi-egl-es-3-0.so.19.0' + missingLibrary,
    '[   10.200000] cluster-render-idrive7: error while loading shared libraries: libvsomeip3.so.3' + missingLibrary,
    '[   10.300000] cluster-render-idrive7: error while loading shared libraries: libvsomeip.so.2' + missingLibrary,
    '[   10.400000] cluster-render-idrive7: error while loading shared libraries: libother.so.1' + missingLibrary,
    '[   12.400000] cluster-render: dcsm: no heartbeat reply',
    '[   13.500000] cluster-render: target panel: the display accepted scene 0x10004f8 and has not mapped it for 3000 ms',
    '[   14.000000] cluster-render: dcsm: event 0x8008 (40 bytes) not decoded: 00 00',
].join('\n') + '\n';
fs.writeFileSync(RENDERER, rendererJournal);

/* Other journal queries have no records in this fixture. */
fs.writeFileSync(path.join(bin, 'journalctl'), '#!/bin/sh\ncase " $* " in\n*" -k "*) cat ' + KERNEL + ' 2>/dev/null ;;\n' +
    '*" -u connman "*) cat ' + CONNMAN + ' 2>/dev/null ;;\n' +
    '*" -u fullmap-map-bc-feed "*) printf "%s\\n" "[bc_feed] page=media reason=init scope=personal" ;;\n' +
    '*" -b -o short-monotonic --no-pager -u fullmap-map-speed "*) printf "%s\\n" "[   12.500000] speed reader: state=waiting_provider stage=reading_speed" ;;\n' +
    '*" -o short-monotonic "*" -n 300 -u cluster-render "*) cat ' + RENDERER + ' ;;\nesac\nexit 0\n', { mode: 0o755 });
fs.writeFileSync(path.join(bin, 'dmesg'), '#!/bin/sh\ncat ' + DMESG + ' 2>/dev/null\n', { mode: 0o755 });

var ENV = Object.assign({}, process.env, { PATH: bin + ':' + process.env.PATH, WOC_PROC_NET_DEV: DEV, WOC_WIFI_FILE: BAND });

function collect() {
    var out = path.join(dir, 'out-' + Date.now() + Math.random().toString(16).slice(2));
    fs.mkdirSync(out);
    var archive = cp.execFileSync('sh', [SCRIPT, '-o', out], { env: ENV, encoding: 'utf8' }).trim();
    cp.execFileSync('tar', ['-xzf', archive, '-C', out]);
    var name = path.basename(archive).replace(/\.tar\.gz$/, '');
    return fs.readFileSync(path.join(out, name, 'wifi.txt'), 'utf8');
}

var lines = [];
for (var i = 0; i < 70; i++) lines.push('Nov 05 06:53:' + String(i % 60).padStart(2, '0') + '.000000 mgu kernel: DHCP[p2p-wlan0-1] - REQUEST [TX] ' + i);
fs.writeFileSync(KERNEL, '[   11.575296] wlan_bridge: port 2(p2p-wlan0-0) entered forwarding state\n' +
    'Nov 05 06:53:00.000000 mgu kernel: ETHER_TYPE_802_1X[p2p-wlan0-1] [TX]: ver 2, type 3, replay 1\n' +
    'Nov 05 06:53:00.100000 mgu kernel: DHCP[wlan0] - DISCOVER [TX]\n' + lines.join('\n') + '\n');
fs.writeFileSync(DEV, 'Inter-|   Receive\n face |bytes packets\n    lo: 1 1 0 0 0 0 0 0 1 1 0 0 0 0 0 0\n' +
    '  wlan0: 5 1 0 0 0 0 0 0 6 1 0 0 0 0 0 0\n  p2p-wlan0-0: 100 1 0 0 0 0 0 0 200 1 0 0 0 0 0 0\n' +
    '  p2p-wlan0-1: 9000000 1 0 0 0 0 0 0 400000 1 0 0 0 0 0 0\n');
fs.writeFileSync(BAND, '{"band":"2.4","iface":"p2p-wlan0-1","freq":2462}\n');

var w = collect();
var sections = w.split(/^-- /m).slice(1);
assert.strictEqual(sections.length, 3, w);
assert(/^CarPlay Wi-Fi band \(patchd, .*wifi-band\.json\)\n\{"band":"2\.4","iface":"p2p-wlan0-1","freq":2462\}\n$/.test(sections[0]), sections[0]);
assert.deepStrictEqual(sections[1].split('\n').slice(1, -1).map(function (l) { return l.trim().split(':')[0]; }), ['p2p-wlan0-0', 'p2p-wlan0-1'],
    'the P2P interfaces only');
var k = sections[2].split('\n').slice(1, -1);
assert.strictEqual(k.length, 60, 'the last 60');
assert(/REQUEST \[TX\] 69$/.test(k[59]) && /REQUEST \[TX\] 10$/.test(k[0]), k[0]);
assert(!/DHCP\[wlan0\]|entered forwarding/.test(sections[2]), 'only the P2P interfaces\' 802.1X and DHCP lines');
console.log('ok   wifi.txt: patchd\'s band, the P2P interfaces\' counters, their last 60 802.1X and DHCP lines from the journal');

fs.writeFileSync(KERNEL, '');
fs.writeFileSync(DMESG, '[   29.966111] ETHER_TYPE_802_1X[p2p-wfd0-1] [TX]: ver 2, type 3, replay 1\n[   30.111144] DHCP[p2p-wfd0-1] - REQUEST [TX]\n');
w = collect();
assert(/802\.1X and DHCP lines.*\n\[   29\.966111\] ETHER_TYPE_802_1X\[p2p-wfd0-1\].*\n\[   30\.111144\] DHCP\[p2p-wfd0-1\] - REQUEST \[TX\]\n$/.test(w), w);
console.log('ok   none in the journal: dmesg\'s, NXP\'s p2p-wfd0-N');

fs.unlinkSync(BAND);
fs.unlinkSync(DMESG);
fs.writeFileSync(DEV, 'Inter-|   Receive\n face |bytes packets\n  eth0: 1 1 0 0 0 0 0 0 1 1 0 0 0 0 0 0\n');
w = collect();
assert.strictEqual(w.replace(/\(patchd, [^)]*\)/, '(patchd)').replace(/in \S+\n/, 'in DEV\n'),
    '-- CarPlay Wi-Fi band (patchd)\n(none)\n-- P2P interfaces in DEV\n(none)\n-- 802.1X and DHCP lines for P2P interfaces (the last 60)\n(none)\n');
console.log('ok   no band file, no P2P interface, no kernel line: each "(none)"');

/* The evidence logs_extra.js adds, from a stand-in unit (WOC_LOGS_ROOT) whose
 * files hold fake secrets: a GitHub token, a Wi-Fi passphrase, a private
 * key, a VIN and its short form, and a position. collect-logs.sh runs from
 * a copy of the installed folder (the script beside the patch tools). Not
 * root: the root-only part comes from the firewall unit's snapshot; as root
 * it takes it itself. Either way the archive holds the patch records, the
 * aapd recovery's state, the coding's variant, the aapd status, the deploy
 * tool's versions and state, the restart records, recmgr's crash table and
 * the list of kept core dumps, and none of the secrets. */
var SECRETS = ['ghp_FAKEtoken0123456789abcdefghijklmnop', 'hunter2-wifi-passphrase', 'BEGIN PRIVATE KEY', 'WBA8E9C50GK123456',
    'GK12345', '48.137154', '11.576124', 'CORE-DUMP-BYTES'];
var VINS = ['WBA8E9C50GK123456', 'GK12345'];
var U = path.join(dir, 'unit'), CUR = path.join(dir, 'current'), SNAP = path.join(dir, 'snapshot');
function mk(rel, text) {
    var f = path.join(U, rel);
    tmp.mkdirp(path.dirname(f));
    fs.writeFileSync(f, text);
    return f;
}
fs.mkdirSync(CUR);
fs.copyFileSync(SCRIPT, path.join(CUR, 'collect-logs.sh'));
fs.readdirSync(path.join(__dirname, '..')).filter(function (n) { return /\.js$/.test(n); }).forEach(function (n) {
    fs.copyFileSync(path.join(__dirname, '..', n), path.join(CUR, n));
});
mk('usr/bin/carplay.fullmap-patch.json', '{"patched":true,"proven":true,"trial":false,"ino":5,"size":3484912,"mtime":1794170822000}\n');
mk('usr/bin/aapd.fullmap-patch.json', '{"patched":false,"proven":true,"ino":6,"size":7367952,"mtime":1794170823000}\n');
mk('var/opt/fullmap-map/aa-boot-recovery.json', '{"fails":1,"unknown":0,"arm":null,"prev":"b1","starts":null,"ended":null}\n');
/* the coding image: KI_KOMBI_VARIANT 7, a VIN elsewhere in it */
var coding = Buffer.alloc(0x1030);
coding[0x28] = 0x09;
coding[0x2c + 0x75a] = 7 << 1;
coding.write('WBA8E9C50GK123456', 0x100);
mk('dev/shm/rawcodingdata', coding);
/* the deploy tool: its version, the tools, state.json with what must stay */
tmp.mkdirp(path.join(U, 'var/opt/mgu-deploy/versions/0.8.9'));
fs.symlinkSync('versions/0.8.9', path.join(U, 'var/opt/mgu-deploy/current'));
['fullmap-map@0.9.7', 'cluster-render@0.4.3'].forEach(function (t) {
    var id = t.split('@')[0], v = t.split('@')[1];
    mk('var/opt/' + id + '/versions/' + v + '/component.json', JSON.stringify({ id: id, kind: 'tool', version: v, token: 'ghp_FAKEtoken0123456789abcdefghijklmnop' }));
    fs.symlinkSync('versions/' + v, path.join(U, 'var/opt', id, 'current'));
});
mk('var/opt/mgu-deploy/state.json', JSON.stringify({
    tools: { 'fullmap-map': { version: '0.9.7', firmware: 'S18A-23-07-550', token: 'ghp_FAKEtoken0123456789abcdefghijklmnop' } },
    apps: { robertn_store: { uid: 12001, version: '1.4.0', passphrase: 'hunter2-wifi-passphrase' } },
    pending_reboot: [{ id: 'fullmap-map', reason: 'new units', boot: 'boot-now' }, { id: 'cluster-render', reason: 'done', boot: 'boot-old' }],
    lastBounceAt: 1794170000,
    vin: 'WBA8E9C50GK123456', position: { lat: 48.137154, lon: 11.576124 }, data_stash: { a: [{ path: '/var/opt/x' }] } }));
mk('var/opt/mgu-deploy/config.json', '{"token":"ghp_FAKEtoken0123456789abcdefghijklmnop"}\n');
mk('var/opt/mgu-updater/credentials/token-0a1b2c3d', 'ghp_FAKEtoken0123456789abcdefghijklmnop\n');
mk('var/opt/mgu-updater/sources.json', '{"wifi":{"psk":"hunter2-wifi-passphrase"},"key":"-----BEGIN PRIVATE KEY-----"}\n');
/* BMW's records: restart records, recmgr's database, kept core dumps */
mk('var/opt/public/sin/recmgr/restartInfo.xml', '<RestartInfo><name>carplay</name><crashID>WBA8E9C50GK123456-carplay</crashID>' +
    '<vin7>GK12345</vin7><resets>3</resets></RestartInfo>\n');
mk('var/opt/public/sin/crashhandler/restartInfo.xml', '<RestartInfo>' + 'x'.repeat(200000) + '</RestartInfo>\n');
var DB = mk('var/opt/public/sin/recmgr/recmgr_stats.db', 'SQLite format 3\0');
fs.utimesSync(DB, 1794298365, 1794298365);
/* restart records the boot step kept */
mk('var/opt/fullmap-map/restart-records/1-boot-old-recmgr.xml', '<RestartInfo><crashID>WBA8E9C50GK123456</crashID></RestartInfo>\n');
mk('var/opt/fullmap-map/restart-records/1-boot-old-crashhandler.xml', '<RestartInfo><name>carplay</name></RestartInfo>\n');
mk('boot_id', 'boot-now\n');
mk('var/opt/public/sin/crashhandler/coredumps/20261108204714_000_carplay/core.gz', 'CORE-DUMP-BYTES');
mk('var/opt/public/sin/crashhandler/coredumps/20261108204714_000_carplay/context_WBA8E9C50GK123456.txt', 'CORE-DUMP-BYTES');
mk('var/opt/public/sin/dlt-cdh/core.1794170822.carplay.4222.gz', 'CORE-DUMP-BYTES');
for (i = 0; i < 130; i++) mk('var/opt/kerneldump/dump-' + i, 'CORE-DUMP-BYTES');
/* sqlite3: records its arguments; rows as the firmware's would print them */
var SQL_ARGS = path.join(dir, 'sqlite-args');
fs.writeFileSync(path.join(bin, 'sqlite3'), '#!/bin/sh\nprintf "%s\\n" "$@" > ' + SQL_ARGS + '\n' +
    'printf "CrashKey|Timestamp|Name|CrashID|LC\\n2|2026-11-05 06:53:00|carplay|WBA8E9C50GK123456-7|41\\n1|2026-11-05 06:51:00|carplay|c1|40\\n"\n', { mode: 0o755 });

var XENV = Object.assign({}, ENV, { WOC_LOGS_ROOT: U, WOC_LOGS_SNAPSHOT: SNAP, WOC_BOOT_ID: path.join(U, 'boot_id') });
mk('etc/os-release-id-dlt', 'BMW MGU P18_23w44.2-1-3 mgu-high\n' + SECRETS[0] + '\n');
mk('var/opt/cluster-render/log/cluster-render.log.1',
    '2026-12-07 15:45:57.664 W target hud: the display accepted scene 0x1000400 and has not mapped it for 3000 ms\n');
mk('var/opt/cluster-render/log/cluster-render.log',
    '2026-12-07 19:26:39.668 W target hud: the display accepted scene 0x1000400 and has not mapped it for 3000 ms\n' +
    '2026-12-07 19:26:40.670 W target panel: the display accepted scene 0x10004f8 and has not mapped it for 3000 ms\n');
mk('var/opt/mgu-updater/state/origins.json', JSON.stringify({
    'cluster-render': { source: 'robertnisipeanu/idrive-apps', token: SECRETS[0] },
    'fullmap-map': { source: 'https://user:' + SECRETS[1] + '@example.com' }
}));
var mapStatus = { state: 'idle', target: 'map', target_state: 'waiting', target_rendering: 'checking',
    cluster_phase: 'renderer-quarantined', dcsm2_link: 'ready', phone_stream_active: 1,
    hud_state: 'starting', hud_waiting_for_display: 1,
    renderer_quarantine: 'repeated display loss', renderer_recovering: 0, fullscreen_retry: 'locked' };
mk('run/fullmap-map/status.json', JSON.stringify(mapStatus) + '\n');
mk('proc/stat', 'cpu 100 0 50 700 10 0 0 0 0 0\n');
mk('proc/meminfo', 'MemTotal: 4096000 kB\nMemAvailable: 2300000 kB\n');
function processStat(pid, name, ticks, born) {
    var fields = new Array(22).fill('0');
    fields[0] = 'S';
    fields[11] = String(ticks);
    fields[19] = String(born);
    return pid + ' (' + name + ') ' + fields.join(' ') + '\n';
}
function mockProc(pid, name, uid, service, ticks, born) {
    mk('proc/' + pid + '/stat', processStat(pid, name, ticks, born));
    mk('proc/' + pid + '/status', 'Uid:\t' + uid + '\t' + uid + '\nVmRSS:\t2560 kB\nVmSwap:\t44 kB\n');
    mk('proc/' + pid + '/cgroup', '4:cpu:/system.slice/' + service + '.service\n');
    mk('proc/' + pid + '/cmdline', 'node\0--token=' + SECRETS[0] + '\0--psk=' + SECRETS[1] + '\0');
}
mockProc(12, 'node', 12001, 'oapcontroller', 100, 1);
mockProc(13, 'fullmap-map', 5000, 'fullmap-map', 120, 2);
mockProc(14, 'cluster-render-', 5000, 'cluster-render', 100, 3);
fs.writeFileSync(KERNEL, new Array(45).fill(0).map(function (_, n) {
    return '[ ' + (50 + n) + '.500000] mgu kernel: Event HANG sent up, SSID=' + SECRETS[1] + ' client=22:aa:bb:cc:dd:ee';
}).join('\n') + '\n[  95.800000] mgu kernel: p2p-wlan0-2: P2P-GROUP-FORMATION-FAILURE ssid=' + SECRETS[0] + '\n' +
    '[  96.000000] mgu kernel: other event that should stay out\n');
fs.writeFileSync(CONNMAN, '[  97.000000] mgu connmand[35]: gsupplicant/supplicant.c:listen_p2p_group() P2P group add failure ' + SECRETS[1] +
    '\n[  98.000000] mgu connmand[35]: gsupplicant/supplicant.c:set_p2p() Unable to set P2P Device configuration ' + SECRETS[0] +
    '\n[  99.000000] mgu connmand[35]: network found with name ' + SECRETS[1] + '\n');
var speedStatus = '{"state":"waiting_provider","stage":"reading_speed","reason":"no_fresh_speed","restarts":1}\n';
mk('run/fullmap-map-speed/status.json', speedStatus);
mk('run/fullmap-map-speed/sample', '12500 12\n');
mk('var/opt/fullmap-map/state/fullmap-map.state.conf.panel_lock', 'dcsm2-link-reset\n');
var mapLog = 'var/opt/fullmap-map/log/fullmap-map.log';
var oldEvents = [];
for (i = 0; i < 98; i++) {
    oldEvents.push('2190-01-01 00:00:01.000 I map transition: ' + JSON.stringify({ monotonic_ms: 12000 + i }));
}
mk(mapLog + '.1', oldEvents.join('\n') + '\n');
var recovered = { monotonic_ms: 12600, boot_id: 'test-boot', transition: 'test-transition', event: 'dcsm', availability: 'available' };
mk(mapLog, '2010-01-01 00:00:01.000 I map transition: ' + JSON.stringify(recovered) + '\n' +
    '2010-01-01 00:00:01.100 I unrelated message\n');
var asRoot = process.getuid && process.getuid() === 0;
if (!asRoot) {
    fs.mkdirSync(SNAP);
    cp.execFileSync(process.execPath, [path.join(CUR, 'logs_extra.js'), 'snapshot', SNAP], { env: XENV });
}
var out = path.join(dir, 'out-extra');
fs.mkdirSync(out);
var archive = cp.execFileSync('sh', [path.join(CUR, 'collect-logs.sh'), '-o', out], { env: XENV, encoding: 'utf8' }).trim();
cp.execFileSync('tar', ['-xzf', archive, '-C', out]);
var A = path.join(out, path.basename(archive).replace(/\.tar\.gz$/, ''));
function get(n) { return fs.readFileSync(path.join(A, n), 'utf8'); }

assert.strictEqual(get('fullscreen-protection.txt'), 'dcsm2-link-reset\n');
assert.deepStrictEqual(JSON.parse(get('run-fullmap-map-status.json')), mapStatus);

var trace = get('map-transitions.jsonl').trim().split('\n').map(function (line) { return JSON.parse(line); });
assert.strictEqual(trace.length, 96, 'the newest records across the two log files');
assert.strictEqual(trace[0].monotonic_ms, 12003);
assert.deepStrictEqual(trace[95], recovered, 'wall clock jumps do not reorder the trace');
assert.strictEqual(get('journal-cluster-render-monotonic.txt'), rendererJournal);
assert.strictEqual(get('journal-fullmap-map-bc-feed.txt'), '[bc_feed] page=media reason=init scope=personal\n');
console.log('ok   map transitions archive: rotates, caps and keeps monotonic renderer evidence across a wall clock jump');
var summary = get('0-summary.txt');
assert(summary.indexOf('Firmware: BMW MGU P18_23w44.2-1-3 mgu-high') >= 0, summary);
assert(summary.indexOf('Cluster renderer: 0.4.3\nCluster renderer Store origin record: robertnisipeanu/idrive-apps') >= 0, summary);
assert(summary.indexOf('Map phase: renderer-quarantined') >= 0 && summary.indexOf('Renderer quarantine: active') >= 0 &&
    summary.indexOf('Phone stream active: yes') >= 0 && summary.indexOf('Dcsm2 link: ready') >= 0, summary);
assert(summary.indexOf('12600 ms in recorded boot: dcsm / available') >= 0 && summary.indexOf('12.400000 s this boot: Dcsm2 heartbeat missing') >= 0, summary);
assert(summary.indexOf('10.100000 s this boot: renderer loader could not find RAMSES') >= 0, summary);
assert(summary.indexOf('10.200000 s this boot: renderer loader could not find libvsomeip3.so.3') >= 0, summary);
assert(summary.indexOf('10.300000 s this boot: renderer loader could not find libvsomeip.so.2') >= 0, summary);
assert(summary.indexOf('10.400000 s this boot:') < 0, summary);
assert(summary.indexOf('13.500000 s this boot: cluster scene accepted, display did not map it') >= 0, summary);
assert(summary.indexOf('14.000000 s this boot: Dcsm2 event could not be decoded') >= 0, summary);
assert(summary.indexOf('Saved renderer log (MGU clock, boot unknown):\n  2026-12-07 19:26:39.668: HUD scene accepted, display did not map it') >= 0, summary);
assert(summary.indexOf('15:45:57.664') < 0 && summary.indexOf('19:26:40.670') < 0, summary);
assert(summary.indexOf('HUD state: starting\nHUD waiting for display: yes') >= 0, summary);
var power = get('wifi-power.txt').trim().split('\n');
assert.strictEqual(power.length, 44, power.join('\n'));
assert.strictEqual(power[1], '[56.500000] Wi-Fi driver hang');
assert.strictEqual(power[40], '[95.800000] P2P operation failed (p2p-wlan0-2)');
assert.strictEqual(power[42], '[97.000000] ConnMan P2P group start failed');
assert.strictEqual(power[43], '[98.000000] ConnMan P2P configuration failed');
assert(power.join('\n').indexOf('22:aa:bb:cc:dd:ee') < 0, 'only approved diagnostic labels');
console.log('ok   summary records installed versions, Store origin, current map and bounded recent Wi-Fi/Dcsm2 events');
var proc = get('processes.txt');
assert(proc.indexOf('RAM total / available kB: 4096000 / 2300000') >= 0, proc);
assert(/12\t\?\t2560\t44\tnode\trobertn_store/m.test(proc), proc);
assert(/13\t\?\t2560\t44\tfullmap-map\tfullmap-map.service/.test(proc), proc);
assert(/14\t\?\t2560\t44\tcluster-render-\tcluster-render.service/.test(proc), proc);
console.log('ok   one-shot process snapshot maps app UID and service cgroup; unavailable CPU delta stays unknown');
assert.strictEqual(get('journal-fullmap-map-speed.txt'), '[   12.500000] speed reader: state=waiting_provider stage=reading_speed\n');
assert.strictEqual(get('run-fullmap-map-speed-status.json'), speedStatus);
assert(!fs.readdirSync(A).some(function (name) { return /speed.*sample/.test(name); }), 'live speed reading is not exported');
console.log('ok   speed reader: the archive includes its monotonic boot journal and status, without the live sample');

assert.strictEqual(get('patch-record-carplay.json'), fs.readFileSync(path.join(U, 'usr/bin/carplay.fullmap-patch.json'), 'utf8'));
assert.strictEqual(get('patch-record-aapd.json'), fs.readFileSync(path.join(U, 'usr/bin/aapd.fullmap-patch.json'), 'utf8'));
assert.strictEqual(get('aa-boot-recovery.json'), fs.readFileSync(path.join(U, 'var/opt/fullmap-map/aa-boot-recovery.json'), 'utf8'));
assert.strictEqual(get('coding.txt'), 'KI_KOMBI_VARIANT 7\n');
assert(/^target: +\/usr\/bin\/aapd$|^error: /m.test(get('aapd-status.txt')), get('aapd-status.txt'));
assert.strictEqual(get('deploy.txt'), 'mgu-deploy 0.8.9\ntools installed (/var/opt/<id>/current):\n  tool cluster-render 0.4.3\n' +
    '  tool fullmap-map 0.9.7\nstate.json:\n  tool fullmap-map 0.9.7 firmware S18A-23-07-550\n  app robertn_store 1.4.0\n' +
    '  pending restart: fullmap-map - new units\n  last bounce: 2026-11-08T20:33:20Z\n');
assert.strictEqual(get('restartInfo-recmgr.xml'), '<RestartInfo><name>carplay</name><crashID><VIN>-carplay</crashID>' +
    '<vin7><VIN></vin7><resets>3</resets></RestartInfo>\n');
var big = fs.statSync(path.join(A, 'restartInfo-crashhandler.xml')).size;
assert(big <= 64 * 1024, 'capped: ' + big);
assert.strictEqual(get('restartInfo-crashhandler.xml').match(/\(cut at/g).length, 1, 'one note for the cut');
assert(/^<RestartInfo>x+\n\.\.\. \(cut at 65472 bytes\)\n$/.test(get('restartInfo-crashhandler.xml')));
assert.strictEqual(get('restart-record-1-boot-old-recmgr.xml'), '<RestartInfo><crashID><VIN></crashID></RestartInfo>\n');
assert.strictEqual(get('restart-record-1-boot-old-crashhandler.xml'), '<RestartInfo><name>carplay</name></RestartInfo>\n');
assert.strictEqual(get('recmgr-crashes.txt'), '-- /var/opt/public/sin/recmgr/recmgr_stats.db, modified 2026-11-10T08:12:45Z\n' +
    '-- Crash, newest first (at most 200)\n' +
    'CrashKey|Timestamp|Name|CrashID|LC\n2|2026-11-05 06:53:00|carplay|<VIN>-7|41\n1|2026-11-05 06:51:00|carplay|c1|40\n');
var sqlArgs = fs.readFileSync(SQL_ARGS, 'utf8').split('\n');
assert.strictEqual(sqlArgs[1], 'file:' + path.join(U, 'var/opt/public/sin/recmgr/recmgr_stats.db') + '?mode=ro', 'opened read-only');
assert(/^SELECT /.test(sqlArgs[2]) && !/UserID/.test(sqlArgs[2]) && /LIMIT 200;$/.test(sqlArgs[2]), sqlArgs[2]);
var dumps = get('core-dumps.txt').split('\n');
assert(dumps.indexOf('-- /var/opt/public/sin/crashhandler/coredumps') >= 0 && dumps.indexOf('-- /var/opt/public/sin/dlt-cdh') >= 0);
assert(dumps.some(function (l) { return /Z  20261108204714_000_carplay\/context_<VIN>\.txt$/.test(l); }), 'two levels, the VIN in a name hidden');
assert(dumps.some(function (l) { return /Z  core\.1794170822\.carplay\.4222\.gz$/.test(l); }));
assert(dumps.indexOf('-- /var/opt/kerneldump (the newest 100 of 130)') >= 0, 'at most 100 a folder');
assert.strictEqual(dumps.filter(function (l) { return / {2}dump-\d+$/.test(l); }).length, 100);
/* a VIN across the cap is scrubbed whole before the cut */
var edge = path.join(dir, 'edge');
fs.mkdirSync(edge);
mk('var/opt/public/sin/crashhandler/restartInfo.xml', 'y'.repeat(65472 - 8) + ' WBA8E9C50GK123456 ' + 'y'.repeat(300));
cp.execFileSync(process.execPath, [path.join(CUR, 'logs_extra.js'), 'snapshot', edge], { env: XENV });
var cut = fs.readFileSync(path.join(edge, 'restartInfo-crashhandler.xml'), 'utf8');
assert(cut.indexOf('WBA8E9') < 0 && / <VIN/.test(cut) && /\(cut at 65472 bytes\)\n$/.test(cut), cut.slice(-120));
/* a source past what is read that scrubbing shrinks under the cap still says it was cut */
mk('var/opt/public/sin/crashhandler/restartInfo.xml', new Array(5000).join('WBA8E9C50GK123456 '));
var edge2 = path.join(dir, 'edge2');
fs.mkdirSync(edge2);
cp.execFileSync(process.execPath, [path.join(CUR, 'logs_extra.js'), 'snapshot', edge2], { env: XENV });
var shrunk = fs.readFileSync(path.join(edge2, 'restartInfo-crashhandler.xml'), 'utf8');
assert(shrunk.length < 30000 && shrunk.indexOf('WBA') < 0 && /\n\.\.\. \(cut at \d+ bytes\)\n$/.test(shrunk), shrunk.slice(-80));
var everything = fs.readdirSync(A).map(get).join('\n');
SECRETS.forEach(function (x) { assert(everything.indexOf(x) < 0, 'the archive holds ' + x); });
console.log('ok   the archive adds the patch records, aapd recovery, coding, aapd status, deploy state, restart records, ' +
    'recmgr crashes and core-dump names (' + (asRoot ? 'as root' : 'from the snapshot') + '), capped, no secret or VIN');

var noisyLines = [];
for (i = 0; i < 1400; i++) noisyLines.push(crypto.randomBytes(96).toString('base64'));
var latestEvent = '2010-01-01 00:01:00.000 I LATEST-SUPPORT-EVENT\n';
var guardEvent = '2010-01-01 00:00:01.200 W fullscreen guard: Dcsm2 link reset with a live panel; released FULLMAP display layers\n';
var longMapLog = get('fullmap-map.log') + guardEvent + noisyLines.join('\n') + '\n' + latestEvent;
mk(mapLog, longMapLog);

function exportArchive(folder, flags) {
    var target = path.join(dir, folder);
    fs.mkdirSync(target);
    var file = cp.execFileSync('sh', [path.join(CUR, 'collect-logs.sh'), '-o', target].concat(flags),
        { env: XENV, encoding: 'utf8' }).trim();
    cp.execFileSync('tar', ['-xzf', file, '-C', target]);
    return { size: fs.statSync(file).size, dir: file.replace(/\.tar\.gz$/, '') };
}
var full = exportArchive('out-full', []);
var compact = exportArchive('out-support', ['--support']);
function compactFile(name) { return fs.readFileSync(path.join(compact.dir, name), 'utf8'); }
assert(full.size > 48 * 1024);
assert.strictEqual(fs.readFileSync(path.join(full.dir, 'fullmap-map.log'), 'utf8'), longMapLog);
assert(!fs.existsSync(path.join(full.dir, 'support-scope.txt')));
assert(compact.size <= 48 * 1024);
assert(compactFile('0-summary.txt').includes('2010-01-01 00:00:01.200: fullscreen locked after a Dcsm2 reset with a live panel'));
assert.deepStrictEqual(JSON.parse(compactFile('run-fullmap-map-status.json')), mapStatus);
var compactTrace = compactFile('map-transitions.jsonl').trim().split('\n').map(function (line) { return JSON.parse(line); });
assert.deepStrictEqual(compactTrace.pop(), recovered);
assert(compactFile('fullmap-map.log').endsWith(latestEvent));
assert(!compactFile('fullmap-map.log').includes(guardEvent));
assert(compactFile('fullmap-map.log').length <= 12288);
assert(/fullmap-map\.log: tail excerpt/.test(compactFile('support-scope.txt')));
var compactContents = fs.readdirSync(compact.dir).map(compactFile).join('\n');
SECRETS.forEach(function (x) { assert(compactContents.indexOf(x) < 0, 'the support archive holds ' + x); });
console.log('ok   the support archive keeps recent evidence under 48 KiB and the local export preserves the complete log');

/* sqlite3 that hangs is killed at 2 s; a missing database or folder is left out */
fs.writeFileSync(path.join(bin, 'sqlite3'), '#!/bin/sh\nexec sleep 30\n', { mode: 0o755 });
var snap2 = path.join(dir, 'snap2');
fs.mkdirSync(snap2);
// Allow for starting Node and writing the other reports on the host. The
// watchdog is still shorter than the fake sqlite3's 30-second sleep.
cp.execFileSync(process.execPath, [path.join(CUR, 'logs_extra.js'), 'snapshot', snap2],
    { env: XENV, timeout: 15000, killSignal: 'SIGKILL' });
assert(/\(sqlite3 killed after 2000 ms\)\n$/.test(fs.readFileSync(path.join(snap2, 'recmgr-crashes.txt'), 'utf8')));
cp.execFileSync('rm', ['-rf', path.join(U, 'var/opt/public/sin/recmgr'), path.join(U, 'var/opt/kerneldump')]);
var snap3 = path.join(dir, 'snap3');
fs.mkdirSync(snap3);
cp.execFileSync(process.execPath, [path.join(CUR, 'logs_extra.js'), 'snapshot', snap3], { env: XENV });
assert.deepStrictEqual(fs.readdirSync(snap3).sort(), ['core-dumps.txt', 'restartInfo-crashhandler.xml']);
assert(fs.readFileSync(path.join(snap3, 'core-dumps.txt'), 'utf8').indexOf('kerneldump') < 0);
console.log('ok   a hung sqlite3 is killed at 2 s; what is absent is left out');

/* Change the counters within the same event loop after the first snapshot.
 * A reused PID and a disappearing process must not appear in the results. */
var extra = path.join(CUR, 'logs_extra.js'), procOut = path.join(dir, 'proc-out');
fs.mkdirSync(procOut);
cp.execFileSync(process.execPath, ['-e',
    'var fs = require("fs"); var fixturePath = process.env.WOC_LOGS_ROOT; require(process.argv[1]).processes(process.argv[2]);' +
    'setTimeout(function () {' +
    'fs.writeFileSync(fixturePath + "/proc/stat", "cpu 110 0 55 785 10 0 0 0 0 0\\n");' +
    'fs.writeFileSync(fixturePath + "/proc/13/stat", ' + JSON.stringify(processStat(13, 'fullmap-map', 132, 2)) + ');' +
    'fs.writeFileSync(fixturePath + "/proc/14/stat", ' + JSON.stringify(processStat(14, 'cluster-render-', 112, 8)) + ');' +
    'fs.unlinkSync(fixturePath + "/proc/12/status");' +
    '}, 100);', extra, procOut], { env: XENV });
proc = fs.readFileSync(path.join(procOut, 'processes.txt'), 'utf8');
assert(/13\t12\.0\t2560\t44\tfullmap-map\tfullmap-map.service/.test(proc), proc);
assert(!/^(12|14)\t/m.test(proc), proc);
console.log('ok   process snapshot measures CPU between its two reads and ignores exited or reused PIDs');

/* Missing evidence leaves the corresponding fields unknown, and dmesg is
 * the fallback if the journal has no matching driver failures. */
fs.unlinkSync(KERNEL);
fs.unlinkSync(CONNMAN);
fs.unlinkSync(path.join(U, 'var/opt/mgu-updater/state/origins.json'));
fs.unlinkSync(path.join(U, 'etc/os-release-id-dlt'));
fs.writeFileSync(DMESG, '[  110.000000] p2p_ifdel failed MAC=22:aa:bb:cc:dd:ee\n');
var missing = path.join(dir, 'missing-report');
fs.mkdirSync(missing);
cp.execFileSync(process.execPath, [extra, 'report', missing], { env: XENV });
summary = fs.readFileSync(path.join(missing, '0-summary.txt'), 'utf8');
assert(/Firmware: unknown/.test(summary) && /Renderer quarantine: unknown/.test(summary), summary);
assert(!/Store origin/.test(summary), summary);
assert.strictEqual(fs.readFileSync(path.join(missing, 'wifi-power.txt'), 'utf8'),
    'Recognised Wi-Fi/P2P failures (at most 40, source: dmesg)\n[110.000000] P2P operation failed\n' +
    'ConnMan P2P failures (at most 12)\n(none found in the readable sample)\n');
console.log('ok   missing diagnostics stay unknown, Wi-Fi failure details fall back to dmesg');
