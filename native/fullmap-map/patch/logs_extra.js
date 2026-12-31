#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Robert Nisipeanu
'use strict';
/* logs_extra — the parts of the Save logs archive (collect-logs.sh) that
 * are read with care: only read, each file at most CAP bytes, and every text
 * passed through scrub(), which replaces anything shaped like a VIN (17
 * characters) or a short VIN (7) with <VIN>.
 *
 *   node logs_extra.js report <dir>
 *       as the logs service's user, into dir:
 *       patch-record-carplay.json, patch-record-aapd.json
 *                          the patchers' records (patch_record.js)
 *       aa-boot-recovery.json
 *                          the aapd boot recovery's state (recovery.js)
 *       restart-record-<n>-<boot id>-<recmgr|crashhandler>.xml
 *                          the restart records the carplay boot step kept
 *                          (recovery.js keepRestartRecords)
 *       coding.txt         the cluster coding's KI_KOMBI_VARIANT, the number
 *                          only (aapd_patch.js readCoding)
 *       deploy.txt         the deploy tool's version; each tool installed
 *                          (/var/opt/<id>/current/component.json: id, kind,
 *                          version); and from the deploy tool's state.json
 *                          the tools' versions and firmware, the apps'
 *                          versions, the restarts pending in this boot and
 *                          the last bounce. Nothing else of it or of the
 *                          updater: not their tokens, credentials, sources,
 *                          config or backups.
 *       wifi-power.txt     recognised Wi-Fi driver / P2P failures, with
 *                          timestamps and event labels only
 *       0-summary.txt     current software and map state, and recent events
 *                          extracted from the archive's other reports
 *
 *   node logs_extra.js processes <dir>
 *       processes.txt     a one-second CPU and memory snapshot at save time.
 *                          Only process names, numeric counters and verified
 *                          app (UID) or service (cgroup) labels are recorded.
 *
 *   node logs_extra.js snapshot [dir]
 *       as root (fullmap-map-logs-fw.service before the logs service
 *       starts, or collect-logs.sh run by root): BMW's records under
 *       /var/opt/public, which only root reads, into dir (default SNAPSHOT,
 *       made group systemd-journal, mode 2750; files 0640; written into
 *       SNAPSHOT.new and renamed into place whole):
 *       restartInfo-recmgr.xml, restartInfo-crashhandler.xml
 *                          recmgr's and crashhandler's restart records, when
 *                          there (each deletes its own at its start)
 *       recmgr-crashes.txt recmgr_stats.db's modification time and its Crash
 *                          table's newest ROWS rows: key, the application's
 *                          name, crash id (and Timestamp and LC, which recmgr
 *                          leaves empty and 0). Not its UserID column (7
 *                          characters, the size of a short VIN). The
 *                          firmware's sqlite3 opens the database read-only
 *                          (file:...?mode=ro) and is killed after SQLITE_MS.
 *       core-dumps.txt     the names and modification times (UTC) of what
 *                          the crash handler and the kernel keep of crashes
 *                          (DUMPS, two levels deep, at most ENTRIES each),
 *                          never their contents
 *
 * A source that is absent is left out; one that cannot be read says why in
 * its file. A file cut short of its source says so in its last line. WOC_LOGS_ROOT
 * prefixes every path read (tests).
 *
 * Node 8 on the unit. No dependencies.
 */
var fs = require('fs');
var path = require('path');
var cp = require('child_process');

var ROOT = process.env.WOC_LOGS_ROOT || '';
var SNAPSHOT = '/run/fullmap-map-logs';
var CAP = 64 * 1024;
/* Read past CAP by this much, so a VIN that crosses CAP is whole when
 * scrubbed; cut to CAP - CUT_NOTE after it, with a note saying so. */
var OVERREAD = 128;
var CUT_NOTE = 64;
var ROWS = 200;
var ENTRIES = 100;
var SQLITE_MS = 2000;
var PROC_MAX = 768;
var PROC_SAMPLE_MS = 1000;
var WIFI_MAX_LINES = 40;
var CONNMAN_MAX_LINES = 12;
var SIN = '/var/opt/public/sin';
var DUMPS = [SIN + '/crashhandler/coredumps', SIN + '/crashhandler/gpu_hangs', SIN + '/gcd', SIN + '/dlt-cdh', '/var/opt/kerneldump'];

function r(p) { return ROOT + p; }

/* A VIN (17 of A-HJ-NPR-Z0-9, with a letter and a digit) or a short VIN (a
 * letter and 6 digits, or 2 and 5), standing alone: <VIN>. */
var VIN = /(^|[^A-Za-z0-9])([A-HJ-NPR-Z0-9]{17}|[A-Z][0-9]{6}|[A-Z]{2}[0-9]{5})(?![A-Za-z0-9])/gi;
function scrub(text) {
    return String(text).replace(VIN, function (m, pre, tok) {
        if (tok.length === 17 && !(/[0-9]/.test(tok) && /[A-Z]/i.test(tok))) return m;
        return pre + '<VIN>';
    });
}

/* A regular file's first cap + OVERREAD bytes (or its last cap bytes)
 * as { text, more }, where more means bytes were omitted. Do not follow
 * links. Return null for an absent or nonregular file. Throw on read errors. */
function readSource(file, cap, fromEnd) {
    var st;
    try { st = fs.lstatSync(file); } catch (e) { if (e.code === 'ENOENT') return null; throw e; }
    if (!st.isFile()) return null;
    var fd = fs.openSync(file, 'r');
    try {
        var pos = fromEnd ? Math.max(0, st.size - cap) : 0;
        var b = Buffer.alloc(Math.min(st.size - pos, cap + OVERREAD)), n = fs.readSync(fd, b, 0, b.length, pos);
        return { text: b.slice(0, n).toString('utf8'), more: st.size > n };
    } finally { fs.closeSync(fd); }
}

/* text scrubbed, then cut to cap bytes with a note when it is longer or
 * its source was (more), as a Buffer. */
function redact(text, cap, more) {
    var b = Buffer.from(scrub(text), 'utf8');
    if (b.length <= cap && !more) return b;
    var keep = Math.min(b.length, cap - CUT_NOTE);
    return Buffer.concat([b.slice(0, keep), Buffer.from('\n... (cut at ' + keep + ' bytes)\n')]);
}

function put(dir, name, part) {
    var src = typeof part === 'string' ? { text: part, more: false } : part;
    fs.writeFileSync(path.join(dir, name), redact(src.text, CAP, src.more), { mode: 0o640 });
}

/* Each part [name, text()] into dir: text() (a string or readSource's
 * result) null leaves it out, a throw writes why. */
function writeParts(dir, parts) {
    parts.forEach(function (p) {
        var text;
        try { text = p[1](); } catch (e) { text = '(failed: ' + (e.code || e.message) + ')\n'; }
        if (text !== null) put(dir, p[0], text);
    });
}

function fileText(file) { return function () { return readSource(file, CAP); }; }

function readJson(file) {
    var src = readSource(file, CAP);
    return src === null ? null : JSON.parse(src.text);
}

function iso(ms) { return new Date(ms).toISOString().replace(/\.\d+Z$/, 'Z'); }
function str(v) { return typeof v === 'string' || typeof v === 'number' ? String(v) : '?'; }

function optionalJson(file) {
    try { return readJson(file) || {}; } catch (e) { return {}; }
}

function optionalText(file, cap, fromEnd) {
    try { return (readSource(file, cap || CAP, fromEnd) || {}).text || ''; } catch (e) { return ''; }
}

/* Only short printable labels and numeric readings reach the summary. */
function label(value) {
    if (typeof value !== 'string' && typeof value !== 'number') return '';
    var s = scrub(String(value).trim());
    return /^[A-Za-z0-9_.+()<> -]{1,120}$/.test(s) && !/^(github_pat_|gh[pousr]_)/i.test(s) ? s : '';
}

function setting(value) {
    return value === 1 || value === true ? 'yes' : value === 0 || value === false ? 'no' : 'unknown';
}

/* The log may mention network data on the same line as a failure. Emit
 * only a recognised event label and a monotonic timestamp. */
var WIFI_FAILURES = [
    [/\b(?:Event HANG|HANG was sent|FW TRAP|TRAP occurred|EVENT_FW_HANG_REPORT|driver hang|dongle is not up|bus is down)\b/i, 'Wi-Fi driver hang'],
    [/\b(?:dhd_bus_init failed|failed to download firmware|FW download failure|request_firmware failed)\b/i, 'Wi-Fi firmware start failed'],
    [/\b(?:p2p_ifdel failed|Set P2P in firmware failed|P2P[-_ ](?:GROUP|GO|CONNECT|IFACE)[-_ A-Za-z]*(?:FAIL(?:URE|ED)?|TIMEOUT)|(?:add|create) (?:P2P|p2p-)\S* (?:interface )?failed)\b/i, 'P2P operation failed'],
    [/\b(?:DHCP|802_1X)\[p2p-[^\]]{1,24}\].{0,120}\b(?:fail(?:ed|ure)?|timeout|timed out)\b/i, 'P2P authentication or DHCP failed'],
    [/\b(?:IOCTL timeout|Resumed on timeout)\b/i, 'Wi-Fi driver timeout'],
];
var CONNMAN_FAILURES = [
    [/^gsupplicant\/supplicant\.c:[a-z_]*p2p[a-z_]*\(\) (?:P2P group add failure|Unable to start p2p group)/i, 'ConnMan P2P group start failed'],
    [/^gsupplicant\/supplicant\.c:[a-z_]*p2p[a-z_]*\(\) Unable to set P2P Device configuration/i, 'ConnMan P2P configuration failed'],
];

function wifiEvents(text, connman) {
    var events = [];
    var rules = connman ? CONNMAN_FAILURES : WIFI_FAILURES;
    var limit = connman ? CONNMAN_MAX_LINES : WIFI_MAX_LINES;
    text.split('\n').forEach(function (line) {
        var time = /^\[\s*(\d{1,9}\.\d{1,6})\]/.exec(line);
        if (!time) return;
        var message = line.slice(time[0].length).trim();
        message = message.replace(connman ? /^(?:[^\s]+\s+)?connmand?(?:\[\d+\])?:\s*/ : /^(?:[^\s]+\s+)?kernel:\s*/, '');
        var found = rules.find(function (rule) { return rule[0].test(message); });
        if (!found) return;
        var iface = /\bp2p-(?:wlan|wfd)\d{1,2}-\d{1,3}\b/.exec(message);
        events.push('[' + time[1] + '] ' + found[1] + (iface ? ' (' + iface[0] + ')' : ''));
        if (events.length > limit) events.shift();
    });
    return events;
}

function wifiFailures() {
    var opt = { encoding: 'utf8', timeout: 1500, killSignal: 'SIGKILL', maxBuffer: 512 * 1024,
        stdio: ['ignore', 'pipe', 'ignore'] };
    var journal = cp.spawnSync('journalctl', ['-k', '-b', '-o', 'short-monotonic', '--no-pager', '-n', '1500'], opt);
    var events = wifiEvents(journal.stdout || ''), source = 'kernel journal';
    if (!events.length) {
        var kernel = cp.spawnSync('dmesg', [], opt);
        events = wifiEvents(kernel.stdout || '');
        if (events.length) source = 'dmesg';
        else if (journal.status !== 0 && kernel.status !== 0) source = 'unavailable';
    }
    var connman = cp.spawnSync('journalctl', ['-b', '-o', 'short-monotonic', '--no-pager', '-n', '300', '-u', 'connman'], opt);
    var p2p = wifiEvents(connman.stdout || '', true);
    return 'Recognised Wi-Fi/P2P failures (at most ' + WIFI_MAX_LINES + ', source: ' + source + ')\n' +
        (events.length ? events.join('\n') : '(none found in the readable sample)') + '\n' +
        'ConnMan P2P failures (at most ' + CONNMAN_MAX_LINES + ')\n' +
        (p2p.length ? p2p.join('\n') : connman.status === 0 ? '(none found in the readable sample)' : '(unavailable)') + '\n';
}

function firmwareLabel() {
    var fw = optionalText(r('/etc/os-release-id-dlt'), 512).split('\n')[0];
    if (label(fw)) return label(fw);
    var pretty = /^PRETTY_NAME=["']?([^"'\n]*)/m.exec(optionalText(r('/etc/os-release'), 2048));
    return pretty ? label(pretty[1]) : '';
}

function versionLabel(id, record) {
    var c = optionalJson(r('/var/opt/' + id + '/current/component.json'));
    return (c.id === id && label(c.version)) || (label(record && record.version) ? label(record.version) + ' (deploy record)' : 'unknown');
}

function transitionSummary(dir) {
    var types = ['request', 'presentation', 'first_frame_submitted', 'dcsm', 'end'];
    return optionalText(path.join(dir, 'map-transitions.jsonl')).split('\n').map(function (line) {
        var ev;
        try { ev = JSON.parse(line); } catch (e) { return ''; }
        if (!ev || !Number.isSafeInteger(ev.monotonic_ms) || ev.monotonic_ms < 0 || types.indexOf(ev.event) < 0) return '';
        var detail = ev.event === 'request' ? ev.mode : ev.event === 'presentation' ? ev.layer_state || ev.map_state :
            ev.event === 'dcsm' ? ev.availability : ev.event === 'end' ? ev.reason : ev.target;
        return '  ' + ev.monotonic_ms + ' ms in recorded boot: ' + ev.event + (label(detail) ? ' / ' + label(detail) : '');
    }).filter(Boolean).slice(-12);
}

function rendererMilestones(dir) {
    var markers = [
        [/error while loading shared libraries: (?:[^\s:]+\/)?libramses-shared-lib-wayland-ivi-egl-es-3-0\.so\.\d{1,3}\.\d{1,3}: cannot open shared object file: No such file or directory/, 'renderer loader could not find RAMSES'],
        [/error while loading shared libraries: (?:[^\s:]+\/)?libvsomeip3\.so\.3: cannot open shared object file: No such file or directory/, 'renderer loader could not find libvsomeip3.so.3'],
        [/error while loading shared libraries: (?:[^\s:]+\/)?libvsomeip\.so\.2: cannot open shared object file: No such file or directory/, 'renderer loader could not find libvsomeip.so.2'],
        [/no heartbeat reply/i, 'Dcsm2 heartbeat missing'],
        [/display service (?:not available|went away)|\bDcsm2 not available\b/i, 'Dcsm2/display service unavailable'],
        [/\bDcsm2 available\b/i, 'Dcsm2 available'],
        [/\btarget (?:map|panel): the display accepted scene .* has not mapped it\b/i, 'cluster scene accepted, display did not map it'],
        [/\btarget hud: the display accepted scene .* has not mapped it\b/i, 'HUD scene accepted, display did not map it'],
        [/\bdcsm: event 0x[0-9a-f]{4} \(\d{1,9} bytes\) not decoded:/i, 'Dcsm2 event could not be decoded'],
        [/\bquarantin\w*\b/i, 'renderer quarantine event'],
        [/renderer not subscribed/i, 'target mapped, renderer not subscribed'],
    ];
    function events(contents, timestamp, patterns) {
        return contents.split('\n').map(function (line) {
            var time = timestamp.exec(line);
            var match = time && patterns.find(function (marker) { return marker[0].test(line); });
            return match ? { time: time[1], label: match[1] } : null;
        }).filter(Boolean);
    }
    var journal = events(optionalText(path.join(dir, 'journal-cluster-render-monotonic.txt')),
        /^\[\s*(\d{1,9}\.\d{1,6})\]/, markers).slice(-8);
    var seen = new Set(journal.map(function (e) { return e.label; }));
    var fileTime = /^(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}) [IWE] /;
    var saved = ['cluster-render.log.1', 'cluster-render.log'].map(function (name) {
        return optionalText(path.join(dir, name), 512 * 1024, true);
    }).join('\n');
    var supplemental = events(saved, fileTime, markers).reverse().filter(function (e) {
        if (seen.has(e.label)) return false;
        seen.add(e.label);
        return true;
    }).slice(0, 4).reverse();
    var lines = journal.map(function (e) { return '  ' + e.time + ' s this boot: ' + e.label; });
    if (supplemental.length) {
        lines.push('  Saved renderer log (MGU clock, boot unknown):');
        supplemental.forEach(function (e) { lines.push('  ' + e.time + ': ' + e.label); });
    }
    var mapLog = ['fullmap-map.log.1', 'fullmap-map.log'].map(function (name) {
        return optionalText(path.join(dir, name), 512 * 1024, true);
    }).join('\n');
    var protection = events(mapLog, fileTime, [
        [/^[^ ]+ [^ ]+ W fullscreen guard: Dcsm2 link reset with a live panel\b/, 'fullscreen locked after a Dcsm2 reset with a live panel'],
        [/^[^ ]+ [^ ]+ W fullscreen guard: retry ended before confirmation\b/, 'fullscreen retry ended before confirmation'],
        [/^[^ ]+ [^ ]+ I fullscreen guard: retry confirmed after stable fullscreen presentation\b/, 'fullscreen retry confirmed'],
    ]).slice(-4);
    if (protection.length) {
        lines.push('  Saved fullscreen protection events (MGU clock, boot unknown):');
        protection.forEach(function (e) { lines.push('  ' + e.time + ': ' + e.label); });
    }
    return lines;
}

function summaryText(dir) {
    var state = optionalJson(r('/var/opt/mgu-deploy/state.json'));
    var tools = state.tools || {}, apps = state.apps || {};
    var origin = optionalJson(r('/var/opt/mgu-updater/state/origins.json'))['cluster-render'];
    var source = origin && origin.source;
    var map = optionalJson(path.join(dir, 'run-fullmap-map-status.json'));
    var q = map.renderer_quarantine, lock = optionalText(path.join(dir, 'fullscreen-protection.txt'), 512);
    var coding = /^KI_KOMBI_VARIANT (\d{1,3})$/m.exec(optionalText(path.join(dir, 'coding.txt'), 512));
    var wifi = optionalText(path.join(dir, 'wifi-power.txt'), 8192).split('\n').filter(function (line) { return /^\[/.test(line); });
    var rendererVersion = versionLabel('cluster-render', tools['cluster-render']);
    var lines = ['FULLMAP diagnostic summary', 'Firmware: ' + (firmwareLabel() || 'unknown'),
        'KI_KOMBI_VARIANT: ' + (coding ? coding[1] : 'unknown'),
        'App: ' + (label((apps.atlanteg_fullmap || {}).version) || 'unknown'),
        'Map engine: ' + versionLabel('fullmap-map', tools['fullmap-map']),
        'Cluster renderer: ' + rendererVersion];
    if (rendererVersion !== 'unknown' && (source === 'idrive-apps' || (typeof source === 'string' &&
        /^[A-Za-z0-9_.-]{1,39}\/[A-Za-z0-9_.-]{1,80}$/.test(source) && !/(?:^|\/)(?:github_pat_|gh[pousr]_)/i.test(source))))
        lines.push('Cluster renderer Store origin record: ' + source);
    lines.push('', 'Map state: ' + (label(map.state) || 'unknown'), 'Map phase: ' + (label(map.cluster_phase) || 'unknown'),
        'Target: ' + (label(map.target) || 'unknown'), 'Target state: ' + (label(map.target_state) || 'unknown'),
        'Target rendering: ' + (label(map.target_rendering) || 'unknown'), 'Dcsm2 link: ' + (label(map.dcsm2_link) || 'unknown'),
        'HUD state: ' + (label(map.hud_state) || 'unknown'), 'HUD waiting for display: ' + setting(map.hud_waiting_for_display),
        'Renderer quarantine: ' + (typeof q === 'string' && q ? 'active' : map.target_rendering === 'verified' ? 'clear (target verified)' : 'unknown'),
        'Renderer recovering: ' + setting(map.renderer_recovering), 'Phone stream active: ' + setting(map.phone_stream_active),
        'Fullscreen retry: ' + (label(map.fullscreen_retry) || 'unknown'), 'Fullscreen lock record: ' + (label(lock) || 'unknown'),
        'Wi-Fi failure events in sample: ' + (wifi.length ? wifi.length : 'none reported or unavailable'), '', 'Recent map transitions');
    var transitions = transitionSummary(dir), renderer = rendererMilestones(dir);
    return lines.concat(transitions.length ? transitions : ['  (none recorded)'], ['', 'Recent renderer milestones'],
        renderer.length ? renderer : ['  (none recorded)'], ['', 'See wifi-power.txt and processes.txt for the bounded samples.']).join('\n') + '\n';
}

/* ---- report ---------------------------------------------------------------- */

function codingText() {
    var cd = require('./aapd_patch.js').readCoding(r('/dev/shm/rawcodingdata'));
    return (cd.err ? 'unreadable (' + cd.err + ')' : 'KI_KOMBI_VARIANT ' + cd.variant) + '\n';
}

function deployText() {
    var out = [], varOpt = r('/var/opt'), v = null;
    try { v = fs.readlinkSync(path.join(varOpt, 'mgu-deploy', 'current')); } catch (e) { /* not installed */ }
    out.push('mgu-deploy ' + (v ? path.basename(v) : 'absent'));
    out.push('tools installed (/var/opt/<id>/current):');
    var names = [];
    try { names = fs.readdirSync(varOpt).sort(); } catch (e) { out.push('  (' + e.code + ')'); }
    names.forEach(function (n) {
        var cur = path.join(varOpt, n, 'current');
        try { if (!fs.lstatSync(cur).isSymbolicLink()) return; } catch (e) { return; }
        var c = null;
        try { c = readJson(path.join(cur, 'component.json')); } catch (e) { out.push('  ' + n + ' (component.json: ' + (e.code || 'not JSON') + ')'); return; }
        if (c && typeof c === 'object') out.push('  ' + str(c.kind) + ' ' + str(c.id) + ' ' + str(c.version));
    });
    var s = null;
    try { s = readJson(path.join(varOpt, 'mgu-deploy', 'state.json')); } catch (e) { out.push('state.json: ' + (e.code || 'not JSON')); }
    if (s && typeof s === 'object') {
        out.push('state.json:');
        var tools = s.tools && typeof s.tools === 'object' ? s.tools : {};
        Object.keys(tools).sort().forEach(function (id) {
            var t = tools[id] || {};
            out.push('  tool ' + id + ' ' + str(t.version) + (t.firmware ? ' firmware ' + str(t.firmware) : '') +
                (t.needsSetup ? ' (needs setup: ' + str(t.needsSetup) + ')' : '') + (t.afterFirmware ? ' (after a firmware update)' : ''));
        });
        var apps = s.apps && typeof s.apps === 'object' ? s.apps : {};
        Object.keys(apps).sort().forEach(function (id) { out.push('  app ' + id + ' ' + str((apps[id] || {}).version)); });
        var boot = require('./boot_id.js').bootId();
        (Array.isArray(s.pending_reboot) ? s.pending_reboot : []).forEach(function (p) {
            if (p && typeof p === 'object' && boot && p.boot === boot) out.push('  pending restart: ' + str(p.id) + ' - ' + str(p.reason));
        });
        if (typeof s.lastBounceAt === 'number' && s.lastBounceAt > 0) out.push('  last bounce: ' + iso(s.lastBounceAt * 1000));
    }
    return out.join('\n') + '\n';
}

function report(dir) {
    var records = r('/var/opt/fullmap-map/restart-records'), names = [];
    try { names = fs.readdirSync(records).filter(function (n) { return /\.xml$/.test(n); }).sort(); } catch (e) { /* none kept */ }
    writeParts(dir, [
        ['patch-record-carplay.json', fileText(r('/usr/bin/carplay.fullmap-patch.json'))],
        ['patch-record-aapd.json', fileText(r('/usr/bin/aapd.fullmap-patch.json'))],
        ['aa-boot-recovery.json', fileText(r('/var/opt/fullmap-map/aa-boot-recovery.json'))],
        ['coding.txt', codingText],
        ['deploy.txt', deployText],
        ['wifi-power.txt', wifiFailures],
        ['0-summary.txt', function () { return summaryText(dir); }],
    ].concat(names.map(function (n) { return ['restart-record-' + n, fileText(path.join(records, n))]; })));
}

/* Procfs files usually report size 0. Read them once through a bounded
 * buffer, without chasing links or copying any process command lines. */
function procText(name) {
    var fd;
    try {
        fd = fs.openSync(r('/proc/' + name), fs.constants.O_RDONLY | fs.constants.O_NOFOLLOW | fs.constants.O_NONBLOCK);
        if (!fs.fstatSync(fd).isFile()) return '';
        var b = Buffer.alloc(8192), n = fs.readSync(fd, b, 0, b.length, 0);
        return b.slice(0, n).toString('utf8');
    } catch (e) { return ''; } finally { if (fd !== undefined) fs.closeSync(fd); }
}

function cpuTotal() {
    var first = procText('stat').split('\n')[0].trim().split(/\s+/);
    if (first[0] !== 'cpu' || first.length < 5) return NaN;
    /* guest and guest_nice are already in user and nice. */
    return first.slice(1, 9).reduce(function (sum, x) { return sum + Number(x); }, 0);
}

function counters(pid) {
    var stat = procText(pid + '/stat'), start = stat.indexOf('('), end = stat.lastIndexOf(')');
    if (start < 0 || end <= start || Number(stat.slice(0, start)) !== pid) return null;
    var cols = stat.slice(end + 1).trim().split(/\s+/);
    var ticks = Number(cols[11]) + Number(cols[12]), since = Number(cols[19]);
    if (!Number.isSafeInteger(ticks) || ticks < 0 || !Number.isSafeInteger(since) || since < 0) return null;
    return { name: label(stat.slice(start + 1, end)) || 'process', ticks: ticks, start: since };
}

function appNamesByUid() {
    var out = Object.create(null);
    var apps = optionalJson(r('/var/opt/mgu-deploy/state.json')).apps || {};
    Object.keys(apps).forEach(function (id) {
        var app = apps[id];
        if (label(id) && app && /^\d{1,7}$/.test(String(app.uid)))
            out[app.uid] = Object.prototype.hasOwnProperty.call(out, app.uid) ? '' : id;
    });
    return out;
}

function resourceField(text, key) {
    var val = new RegExp('^' + key + ':\\s+(\\d+)', 'm').exec(text);
    return val ? val[1] : '?';
}

function serviceName(text) {
    var names = text.match(/\/[A-Za-z0-9_.@-]{1,80}\.service(?=\/|\s|$)/g);
    return names ? names[names.length - 1].slice(1) : '';
}

function processSample(dir, pids, before, firstTotal) {
    var total = cpuTotal() - firstTotal, apps = appNamesByUid(), rows = [];
    pids.forEach(function (pid) {
        var prev = before[pid];
        if (!prev) return;
        var status = procText(pid + '/status');
        if (!status) return;
        var uid = resourceField(status, 'Uid'), service = serviceName(procText(pid + '/cgroup'));
        var after = counters(pid);
        if (!after || after.start !== prev.start) return;
        var member = apps[uid] || service || '?';
        var delta = after.ticks - prev.ticks;
        rows.push({ name: after.name, pid: pid, member: member, rss: resourceField(status, 'VmRSS'),
            swap: resourceField(status, 'VmSwap'), cpu: total > 0 && delta >= 0 && delta <= total ? 100 * delta / total : -1 });
    });
    rows.sort(function (a, b) { return b.cpu - a.cpu || (Number(b.rss) || 0) - (Number(a.rss) || 0) || a.pid - b.pid; });
    /* Include our components even if little CPU is used while taking the archive. */
    var relevant = rows.filter(function (x) { return /^(?:fullmap-map(?:[-.]|$)|cluster-render(?:[-.]|$)|atlanteg_fullmap$)/.test(x.member); });
    var mem = procText('meminfo');
    var header = ['CPU share of all cores over one save-time sample (~1 s); memory at the end.',
        'Read up to ' + PROC_MAX + ' process slots; unknown values are marked ?.',
        'RAM total / available kB: ' + resourceField(mem, 'MemTotal') + ' / ' + resourceField(mem, 'MemAvailable'),
        'PID\tCPU%\tRSS_kB\tSWAP_kB\tPROCESS\tAPP_OR_SERVICE'];
    var sample = relevant.slice(0, 12).concat(rows.filter(function (row) { return relevant.indexOf(row) < 0; })).slice(0, 32);
    put(dir, 'processes.txt', header.concat(sample.map(function (row) {
        return [row.pid, row.cpu >= 0 ? row.cpu.toFixed(1) : '?', row.rss, row.swap, row.name, row.member].join('\t');
    }), sample.length ? [] : ['(no readable process samples)']).join('\n') + '\n');
}

function processes(dir) {
    var pids = [];
    try { pids = fs.readdirSync(r('/proc')).filter(function (n) { return /^\d{1,10}$/.test(n); }).map(Number).sort(function (a, b) { return a - b; }); }
    catch (e) { /* CPU diagnostics are optional. */ }
    pids = pids.slice(0, PROC_MAX);
    var firstTotal = cpuTotal(), before = Object.create(null);
    pids.forEach(function (pid) { before[pid] = counters(pid); });
    if (!pids.length) processSample(dir, pids, before, firstTotal);
    else setTimeout(function () { processSample(dir, pids, before, firstTotal); }, PROC_SAMPLE_MS);
}

/* ---- snapshot -------------------------------------------------------------- */

function crashesText() {
    var db = r(SIN + '/recmgr/recmgr_stats.db'), st;
    try { st = fs.lstatSync(db); } catch (e) { return null; }
    if (!st.isFile()) return null;
    var sql = 'SELECT c.CrashKey, c.Timestamp, a.Name, c.CrashID, c.LC FROM Crash c LEFT JOIN Appl a ON a.ID = c.AppID ' +
        'ORDER BY c.CrashKey DESC LIMIT ' + ROWS + ';';
    var res = cp.spawnSync('sqlite3', ['-header', 'file:' + db + '?mode=ro', sql],
        { cwd: '/', encoding: 'utf8', timeout: SQLITE_MS, killSignal: 'SIGKILL', maxBuffer: 4 * CAP, stdio: ['ignore', 'pipe', 'pipe'] });
    var head = '-- ' + SIN + '/recmgr/recmgr_stats.db, modified ' + iso(st.mtime.getTime()) + '\n' +
        '-- Crash, newest first (at most ' + ROWS + ')\n';
    if (res.error) return head + '(' + (res.error.code === 'ETIMEDOUT' ? 'sqlite3 killed after ' + SQLITE_MS + ' ms' : 'sqlite3: ' + res.error.code) + ')\n';
    return head + (res.stdout || '') + (res.status ? '(sqlite3 exit ' + res.status + ': ' + String(res.stderr || '').trim().slice(0, 300) + ')\n' :
        res.stdout ? '' : '(no rows)\n');
}

function dumpsText() {
    var out = [];
    DUMPS.forEach(function (base) {
        var lines = [];
        function walk(rel, depth) {
            var names;
            try { names = fs.readdirSync(r(base) + rel); } catch (e) {
                if (!rel) { if (e.code !== 'ENOENT') out.push('-- ' + base + '\n(' + e.code + ')'); return; }
                lines.push({ t: 0, s: '(' + e.code + ') ' + rel.slice(1) + '/' });
                return;
            }
            names.forEach(function (n) {
                var st;
                try { st = fs.lstatSync(r(base) + rel + '/' + n); } catch (e) { return; }
                lines.push({ t: st.mtime.getTime(), s: iso(st.mtime.getTime()) + '  ' + (rel + '/' + n).slice(1) + (st.isDirectory() ? '/' : '') });
                if (st.isDirectory() && depth < 2) walk(rel + '/' + n, depth + 1);
            });
            if (!rel) {
                lines.sort(function (a, b) { return b.t - a.t; });
                out.push('-- ' + base + (lines.length > ENTRIES ? ' (the newest ' + ENTRIES + ' of ' + lines.length + ')' : ''));
                lines.slice(0, ENTRIES).forEach(function (l) { out.push(l.s); });
                if (!lines.length) out.push('(empty)');
            }
        }
        walk('', 1);
    });
    return out.join('\n') + '\n';
}

function snapshot(dir) {
    writeParts(dir, [
        ['restartInfo-recmgr.xml', fileText(r(SIN + '/recmgr/restartInfo.xml'))],
        ['restartInfo-crashhandler.xml', fileText(r(SIN + '/crashhandler/restartInfo.xml'))],
        ['recmgr-crashes.txt', crashesText],
        ['core-dumps.txt', dumpsText],
    ]);
}

/* The snapshot into SNAPSHOT.new, then renamed into place whole: a copy
 * from SNAPSHOT under way never reads a file half written or emptied. */
function snapshotInPlace() {
    var next = SNAPSHOT + '.new', old = SNAPSHOT + '.old';
    cp.execFileSync('rm', ['-rf', next, old]);
    fs.mkdirSync(next, 0o750);
    fs.chownSync(next, 0, require('./group_dir.js').gid('systemd-journal'));
    fs.chmodSync(next, 0o2750);
    snapshot(next);
    try { fs.renameSync(SNAPSHOT, old); } catch (e) { if (e.code !== 'ENOENT') throw e; }
    fs.renameSync(next, SNAPSHOT);
    cp.execFileSync('rm', ['-rf', old]);
}

if (require.main === module) {
    var cmd = process.argv[2], dir = process.argv[3];
    if (cmd === 'report' && dir) report(dir);
    else if (cmd === 'processes' && dir) processes(dir);
    else if (cmd === 'snapshot' && dir) snapshot(dir);
    else if (cmd === 'snapshot') snapshotInPlace();
    else { process.stderr.write('usage: logs_extra.js report <dir> | processes <dir> | snapshot [dir]\n'); process.exit(2); }
}

module.exports = { scrub: scrub, readSource: readSource, redact: redact, report: report, snapshot: snapshot, processes: processes,
    CAP: CAP, ROWS: ROWS, ENTRIES: ENTRIES, SQLITE_MS: SQLITE_MS };
