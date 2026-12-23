#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

/* A separate logger keeps slow USB I/O off the map and journal keeper.
 * Directory descriptors tie writes to the USB mount through removal. */
var fs = require('fs');
var path = require('path');
var cp = require('child_process');
var crypto = require('crypto');
var setting = require('./usb_logs_setting.js');

var SAVED = '/var/opt/fullmap-map/saved';
var JOURNAL = '/var/opt/fullmap-map/journal';
var LEASE = '/run/fullmap-map-usb-logs/restore.json';
var ARCHIVE = /^woc-logs-\d{8}T\d{6}Z\.tar\.gz$/;
var POLL_MS = 10000;
var LIVE_MS = 30000;
var LIVE_MAX = 8 * 1024 * 1024;
var LIVE_BATCH = 384 * 1024;
var ARCHIVE_MAX = 16 * 1024 * 1024;
var MIN_FREE = 1024 * 1024;
var NOFOLLOW = fs.constants.O_NOFOLLOW;
var DIR_FLAGS = fs.constants.O_RDONLY | fs.constants.O_DIRECTORY | NOFOLLOW;
var READ_FLAGS = fs.constants.O_RDONLY | fs.constants.O_NONBLOCK | NOFOLLOW;

function unescapeMount(s) {
    return s.replace(/\\([0-7]{3})/g, function (_, n) { return String.fromCharCode(parseInt(n, 8)); });
}

function mediaMounts(text, isUsb) {
    var result = new Map();
    text.split('\n').forEach(function (line) {
        var f = line.split(' '), dash = f.indexOf('-');
        if (dash < 6 || f.length < dash + 4 || f[3] !== '/') return;
        var target = unescapeMount(f[4]), source = unescapeMount(f[dash + 2]), type = f[dash + 1];
        if (path.dirname(target) !== '/media' || path.normalize(target) !== target ||
            !/^\/dev\//.test(source) || !/^(vfat|msdos|exfat|fuseblk|ntfs3?|ext[234])$/.test(type) ||
            !isUsb(source)) return;
        var flags = f[5].split(',');
        result.set(target, {
            id: f[0], target: target, source: source, flags: flags,
            readOnly: flags.indexOf('ro') >= 0 || f[dash + 3].split(',').indexOf('ro') >= 0
        });
    });
    return Array.from(result.values());
}

function isUsbBlock(source) {
    try {
        var device = fs.realpathSync(source);
        return path.dirname(device) === '/dev' && fs.statSync(device).isBlockDevice() &&
            /\/usb\d+\//.test(fs.realpathSync('/sys/class/block/' + path.basename(device)));
    } catch (_) { return false; }
}

function deviceMounts() {
    return mediaMounts(fs.readFileSync('/proc/self/mountinfo', 'utf8'), isUsbBlock);
}

function fdPath(fd) { return '/proc/self/fd/' + fd; }
function mountId(fd) {
    var m = /^mnt_id:\s+(\d+)$/m.exec(fs.readFileSync('/proc/self/fdinfo/' + fd, 'utf8'));
    return m && m[1];
}

function pinDirectory(directory, id) {
    var fd = fs.openSync(directory, DIR_FLAGS);
    try {
        if (mountId(fd) !== id) throw new Error('USB mount changed');
        return fd;
    } catch (err) { fs.closeSync(fd); throw err; }
}

function sameMount(a, b) {
    return a.id === b.id && a.target === b.target && a.source === b.source;
}

function remount(mount, mode) {
    var preserve = mount.flags.filter(function (f) {
        return /^(nosuid|nodev|noexec|nosymfollow|noatime|nodiratime|relatime|strictatime|sync|dirsync|lazytime)$/.test(f);
    });
    var r = cp.spawnSync('mount', ['-o', ['remount', mode].concat(preserve).join(','), '--', mount.target],
        { encoding: 'utf8', timeout: 6000, maxBuffer: 4096 });
    if (r.error || r.status !== 0) throw new Error('USB remount ' + mode + ' failed');
}

function recover(lease, getMounts, changeMount) {
    var previous;
    try { previous = JSON.parse(fs.readFileSync(lease, 'utf8')); }
    catch (err) { if (err.code === 'ENOENT') return; throw err; }
    var mount = getMounts().find(function (m) { return sameMount(m, previous); });
    if (mount && !mount.readOnly) changeMount(mount, 'ro');
    if (getMounts().some(function (m) { return sameMount(m, previous) && !m.readOnly; }))
        throw new Error('USB is still writable after restoration');
    fs.unlinkSync(lease);
}

function whileWritable(mount, lease, getMounts, changeMount, fn) {
    function current() { return getMounts().find(function (m) { return sameMount(m, mount); }); }
    var fresh = current();
    if (!fresh) throw new Error('USB mount changed');
    if (!fresh.readOnly) return fn();
    if (!missing(lease)) throw new Error('previous USB mount has not been restored');
    var pending = lease + '.tmp';
    fs.writeFileSync(pending, JSON.stringify(fresh) + '\n', { mode: 0o600 });
    fs.renameSync(pending, lease);
    try {
        changeMount(fresh, 'rw');
        fresh = current();
        if (!fresh || fresh.readOnly) throw new Error('USB mount is not writable');
        return fn();
    } finally { recover(lease, getMounts, changeMount); }
}

function available(fd) {
    var r = cp.spawnSync('df', ['-kP', '/proc/' + process.pid + '/fd/' + fd],
        { encoding: 'utf8', timeout: 3000, maxBuffer: 8192 });
    var fields = String(r.stdout || '').trim().split('\n').pop().trim().split(/\s+/);
    return r.status === 0 && fields.length >= 5 ? Number(fields[3]) * 1024 : 0;
}

function missing(file) {
    try { fs.lstatSync(file); return false; } catch (err) {
        if (err.code === 'ENOENT') return true;
        throw err;
    }
}

function regular(file, max) {
    var fd = fs.openSync(file, READ_FLAGS);
    try {
        var st = fs.fstatSync(fd);
        if (!st.isFile() || st.size > max) throw new Error('unexpected log file type or size');
        return { fd: fd, stat: st };
    } catch (err) { fs.closeSync(fd); throw err; }
}

function contents(file, max) {
    var source = regular(file, max);
    try {
        var b = Buffer.alloc(source.stat.size), n = 0, read;
        while (n < b.length && (read = fs.readSync(source.fd, b, n, b.length - n, n))) n += read;
        if (n !== b.length) throw new Error('log changed while reading');
        return b;
    } finally { fs.closeSync(source.fd); }
}

function suffix() { return crypto.randomBytes(6).toString('hex'); }
function liveName() {
    return 'live-' + new Date().toISOString().replace(/[:.]/g, '-') + '-' + suffix() + '.log';
}

function copyArchive(source, dir, name) {
    var data = contents(source, ARCHIVE_MAX), output = path.join(dir, name);
    if (!missing(output)) {
        try { if (contents(output, ARCHIVE_MAX).equals(data)) return; } catch (_) { /* preserve the file */ }
        var digest = crypto.createHash('sha256').update(data).digest('hex');
        output = path.join(dir, name.replace(/\.tar\.gz$/, '-' + digest + '.tar.gz'));
        if (!missing(output)) {
            if (contents(output, ARCHIVE_MAX).equals(data)) return;
            throw new Error('USB archive destination exists');
        }
    }
    var tmp = path.join(dir, '.archive-' + suffix() + '.part');
    var fd = fs.openSync(tmp, 'wx', 0o600), complete = false;
    try {
        try { fs.writeFileSync(fd, data); fs.fsyncSync(fd); } finally { fs.closeSync(fd); }
        if (!missing(output)) throw new Error('USB archive destination exists');
        fs.renameSync(tmp, output);
        complete = true;
    } finally {
        if (!complete) try { fs.unlinkSync(tmp); } catch (_) {}
    }
}

function pendingArchives(saved, seen) {
    var list;
    try { list = fs.readdirSync(saved); } catch (err) {
        if (err.code === 'ENOENT') return [];
        throw err;
    }
    return list.filter(function (name) { return ARCHIVE.test(name); }).sort().reduce(function (pending, name) {
        try {
            var st = fs.lstatSync(path.join(saved, name));
            if (!st.isFile() || st.size <= 0 || st.size > ARCHIVE_MAX) return pending;
            var change = [st.dev, st.ino, st.size, st.mtimeMs].join(':');
            if (seen.get(name) !== change) pending.push({ name: name, change: change });
        } catch (err) { if (err.code !== 'ENOENT') throw err; }
        return pending;
    }, []);
}

/* Follow the local rotation ring by inode, starting at attachment time. */
function recentJournal(dirname, offsets, oldCarry) {
    var next = new Map(), buffers = [], remaining = LIVE_BATCH, carry = oldCarry;
    var list;
    try { list = fs.readdirSync(dirname); } catch (err) {
        if (err.code !== 'ENOENT') throw err;
        list = [];
    }
    list.filter(function (n) { return /^journal\.log(\.[1-9])?$/.test(n); }).sort(function (a, b) {
        function index(n) { return Number(n.slice('journal.log.'.length)); }
        return index(b) - index(a);
    }).forEach(function (name) {
        var source;
        try { source = regular(path.join(dirname, name), LIVE_BATCH); }
        catch (err) { if (err.code === 'ENOENT') return; throw err; }
        try {
            var st = source.stat, id = st.dev + ':' + st.ino;
            if (next.has(id)) return;
            var start = offsets ? offsets.get(id) || 0 : st.size;
            if (start > st.size) { start = 0; carry = Buffer.alloc(0); }
            var b = Buffer.alloc(Math.min(remaining, st.size - start));
            var n = b.length ? fs.readSync(source.fd, b, 0, b.length, start) : 0;
            if (n) buffers.push(b.slice(0, n));
            next.set(id, start + n);
            remaining -= n;
        } finally { fs.closeSync(source.fd); }
    });
    var combined = Buffer.concat([carry].concat(buffers)), end = combined.lastIndexOf(10) + 1;
    return { data: combined.slice(0, end), carry: combined.slice(end), offsets: next };
}

function appendLive(dir, session, data, id) {
    if (!session.live || session.live.bytes + data.length > LIVE_MAX ||
        missing(path.join(dir, session.live.name))) {
        var name = liveName(), file = path.join(dir, name);
        var fd = fs.openSync(file, 'wx', 0o600), st, complete = false;
        try {
            try {
                var header = Buffer.from('FULLMAP journal | ' + new Date().toISOString() + '\n');
                fs.writeFileSync(fd, Buffer.concat([header, data]));
                fs.fsyncSync(fd);
                st = fs.fstatSync(fd);
            } finally { fs.closeSync(fd); }
            complete = true;
        } finally { if (!complete) try { fs.unlinkSync(file); } catch (_) {} }
        session.live = { name: name, ino: st.ino, bytes: st.size };
        return;
    }
    if (!data.length) return;
    var fd = fs.openSync(path.join(dir, session.live.name),
        fs.constants.O_WRONLY | NOFOLLOW | fs.constants.O_NONBLOCK);
    try {
        var st = fs.fstatSync(fd);
        if (!st.isFile() || st.nlink !== 1 || st.ino !== session.live.ino || st.size !== session.live.bytes ||
            (id && mountId(fd) !== id)) throw new Error('USB live log changed');
        try {
            var written = 0;
            while (written < data.length) {
                var n = fs.writeSync(fd, data, written, data.length - written, st.size + written);
                if (n <= 0) throw new Error('incomplete USB journal write');
                written += n;
            }
            fs.fsyncSync(fd);
        } catch (err) { try { fs.ftruncateSync(fd, st.size); } catch (_) {} throw err; }
        session.live.bytes += data.length;
    } finally { fs.closeSync(fd); }
}

function advanceJournal(session, journal, now) {
    session.offsets = journal.offsets;
    session.carry = journal.carry;
    session.nextLive = now + LIVE_MS;
}

function sessionTick(mount, fd, session, now) {
    var archives = pendingArchives(SAVED, session.archives);
    var journal = now >= session.nextLive ? recentJournal(JOURNAL, session.offsets, session.carry) : null;
    var writeLive = journal && (!session.live || journal.data.length);
    if (!archives.length && !writeLive) {
        if (journal) advanceJournal(session, journal, now);
        return;
    }
    if (available(fd) < MIN_FREE) throw new Error('not enough room for FULLMAP logs on USB');
    var folder = path.join(fdPath(fd), 'FULLMAP-logs');
    whileWritable(mount, LEASE, deviceMounts, remount, function () {
        if (!setting.enabled(SAVED)) return;
        try { fs.mkdirSync(folder, 0o700); } catch (err) { if (err.code !== 'EEXIST') throw err; }
        var folderFd = pinDirectory(folder, mount.id), dir = fdPath(folderFd);
        try {
            archives.forEach(function (entry) {
                if (!setting.enabled(SAVED)) return;
                try { copyArchive(path.join(SAVED, entry.name), dir, entry.name); }
                catch (err) { if (err.code !== 'ENOENT') throw err; }
                session.archives.set(entry.name, entry.change);
            });
            if (writeLive && setting.enabled(SAVED)) {
                appendLive(dir, session, journal.data, mount.id);
                advanceJournal(session, journal, now);
            }
        } finally { fs.closeSync(folderFd); }
    });
}

function main() {
    var sessions = new Map(), previousError = '';
    function tick() {
        try {
            recover(LEASE, deviceMounts, remount);
            if (!setting.enabled(SAVED)) { sessions.clear(); previousError = ''; return; }
            var time = process.hrtime(), now = time[0] * 1000 + Math.floor(time[1] / 1000000);
            var mounts = deviceMounts();
            var present = new Set(mounts.map(function (m) { return m.id; }));
            sessions.forEach(function (_, id) { if (!present.has(id)) sessions.delete(id); });
            var errors = [];
            for (var i = 0; i < mounts.length; i++) {
                var mount = mounts[i];
                if (!sessions.has(mount.id)) sessions.set(mount.id, {
                    archives: new Map(), offsets: null, carry: Buffer.alloc(0), nextLive: 0, live: null
                });
                try {
                    var fd = pinDirectory(mount.target, mount.id);
                    try { sessionTick(mount, fd, sessions.get(mount.id), now); } finally { fs.closeSync(fd); }
                } catch (err) {
                    errors.push(err.message);
                    if (!missing(LEASE)) break;
                }
            }
            if (errors.length) throw new Error(errors.join(', '));
            previousError = '';
        } catch (err) {
            if (err.message !== previousError) console.error('USB logs: ' + err.message);
            previousError = err.message;
        }
    }
    tick();
    setInterval(tick, POLL_MS);
}

if (require.main === module) {
    if (process.argv[2] === 'restore') recover(LEASE, deviceMounts, remount);
    else main();
}
module.exports = { mediaMounts: mediaMounts, whileWritable: whileWritable, recover: recover,
    pendingArchives: pendingArchives, copyArchive: copyArchive, recentJournal: recentJournal, appendLive: appendLive };
