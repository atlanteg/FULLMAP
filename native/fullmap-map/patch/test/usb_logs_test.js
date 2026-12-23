// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

var assert = require('assert'), fs = require('fs'), os = require('os'), path = require('path');
var usb = require('../usb_logs.js'), setting = require('../usb_logs_setting.js');
var tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'fullmap-usb-'));
try {
    var saved = path.join(tmp, 'saved'), dest = path.join(tmp, 'stick'), lease = path.join(tmp, 'restore.json');
    fs.mkdirSync(saved);
    fs.mkdirSync(dest);
    assert.strictEqual(setting.enabled(saved), false);
    setting.setEnabled(saved, true);
    setting.setEnabled(saved, true);
    assert.strictEqual(setting.enabled(saved), true);
    setting.setEnabled(saved, false);
    assert.strictEqual(setting.enabled(saved), false);

    var rows = [
        '41 20 8:1 / /media/TEST\\040USB ro,nosuid,nodev - vfat /dev/sda1 ro',
        '42 20 8:2 / /media/AUX rw,nosuid,nodev - exfat /dev/sda2 rw',
        '43 20 8:3 / /media/NONUSB rw - ext4 /dev/sda3 rw',
        '44 20 8:1 / /var/opt rw - ext4 /dev/sda1 rw',
        '45 20 8:1 /a /media/bind rw - vfat /dev/sda1 rw'
    ];
    var mounts = usb.mediaMounts(rows.join('\n'), function (source) { return /^\/dev\/sda[12]$/.test(source); });
    assert.deepStrictEqual(mounts.map(function (m) { return [m.id, m.target, m.readOnly]; }),
        [['41', '/media/TEST USB', true], ['42', '/media/AUX', false]]);
    var mount = mounts[0], events = [], active = mounts.slice();
    function getMounts() { return active.slice(); }
    function remount(m, mode) { events.push(m.id + ':' + mode); m.readOnly = mode === 'ro'; }
    assert.throws(function () {
        usb.whileWritable(mount, lease, getMounts, remount, function () {
            assert.strictEqual(mount.readOnly, false);
            assert(fs.existsSync(lease));
            throw new Error('disk full');
        });
    }, /disk full/);
    assert.deepStrictEqual(events, ['41:rw', '41:ro']);
    assert.strictEqual(fs.existsSync(lease), false);
    assert.strictEqual(usb.whileWritable(mounts[1], lease, getMounts, remount, function () { return 7; }), 7);
    fs.writeFileSync(lease, JSON.stringify(mount));
    mount.readOnly = false;
    usb.recover(lease, getMounts, remount);
    assert.strictEqual(events.pop(), '41:ro');
    fs.writeFileSync(lease, JSON.stringify(mount));
    active = [Object.assign({}, mount, { id: '96', source: '/dev/sdc1' })];
    usb.recover(lease, getMounts, remount);
    assert.deepStrictEqual(events, ['41:rw', '41:ro']);

    var archive = 'woc-logs-20261223T031500Z.tar.gz', source = path.join(saved, archive);
    fs.writeFileSync(source, 'archive');
    assert.strictEqual(usb.pendingArchives(saved, new Map()).length, 1);
    usb.copyArchive(source, dest, archive);
    usb.copyArchive(source, dest, archive);
    assert.deepStrictEqual(fs.readdirSync(dest), [archive]);
    fs.writeFileSync(source, 'second archive');
    usb.copyArchive(source, dest, archive);
    usb.copyArchive(source, dest, archive);
    assert.strictEqual(fs.readFileSync(path.join(dest, archive), 'utf8'), 'archive');
    assert.strictEqual(fs.readdirSync(dest).length, 2);
    fs.symlinkSync(source, path.join(saved, 'woc-logs-20261223T031501Z.tar.gz'));
    assert.strictEqual(usb.pendingArchives(saved, new Map()).length, 1);

    var log = path.join(tmp, 'journal.log');
    fs.writeFileSync(log, 'before attachment\n');
    var snap = usb.recentJournal(tmp, null, Buffer.alloc(0));
    assert.strictEqual(snap.data.length, 0);
    fs.appendFileSync(log, 'first\npartial');
    snap = usb.recentJournal(tmp, snap.offsets, snap.carry);
    assert.strictEqual(snap.data.toString(), 'first\n');
    fs.appendFileSync(log, ' complete\n');
    fs.renameSync(log, log + '.1');
    fs.writeFileSync(log, 'after rotation\n');
    snap = usb.recentJournal(tmp, snap.offsets, snap.carry);
    assert.strictEqual(snap.data.toString(), 'partial complete\nafter rotation\n');
    var session = {};
    usb.appendLive(dest, session, snap.data);
    var live = path.join(dest, session.live.name);
    usb.appendLive(dest, session, Buffer.from('second batch\n'));
    assert(fs.readFileSync(live, 'utf8').endsWith('after rotation\nsecond batch\n'));
    fs.unlinkSync(live);
    fs.symlinkSync(source, live);
    assert.throws(function () { usb.appendLive(dest, session, Buffer.from('not written')); });
    assert.strictEqual(fs.readFileSync(source, 'utf8'), 'second archive');
    fs.unlinkSync(live);
    usb.appendLive(dest, session, Buffer.from('new file after deletion\n'));
    assert.notStrictEqual(path.join(dest, session.live.name), live);
    console.log('USB logs: opt-in, mount selection, restoration, archive collisions, live rotation and symlink refusal PASS');
} finally {
    require('child_process').execFileSync('rm', ['-rf', tmp]);
}
