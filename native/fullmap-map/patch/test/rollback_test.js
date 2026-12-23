#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Robert Nisipeanu
/* The FULLMAP 3.1.2 downgrade contract. Verify the Store tool's hook names
 * and durable recovery records in both directions. Status, probe and verify
 * read only a non-executable fixture and must still refuse to identify it as
 * CarPlay. No hardware, legacy disk apply or network access is needed.
 *
 * Set FULLMAP_ROLLBACK_BASELINE_TGZ to the published fullmap-map@3.1.2.tgz
 * for release verification. A Git checkout can use its pinned source commit.
 */
'use strict';

var assert = require('assert');
var cp = require('child_process');
var crypto = require('crypto');
var fs = require('fs');
var os = require('os');
var path = require('path');
var currentRecord = require('../patch_record.js');

var BASE_VERSION = '3.1.2';
var BASE_COMMIT = 'e0b4da396a5a32f02264237f1f930c39de181201';
var BASE_ARCHIVE_SHA256 = 'a6f67db2f962f03be7872bf4553a8f6fa1ae123a3d857d614b7b5a384716c7ce';
var PATCH = path.resolve(__dirname, '..');
var REPO = path.resolve(PATCH, '../../..');
var SCRIPTS = ['carplay_patch.js', 'carplay_locate.js', 'head_unit.js', 'patch_record.js', 'file_mode.js',
    'patch_report.js', 'cinemo_view_locate.js', 'cinemo_layouts_locate.js', 'safe_area.js', 'coding.js',
    'inmem.js', 'x86_flow.js'];
var checks = 0;

function check(name, fn) {
    fn();
    checks++;
    console.log('ok   ' + name);
}

function git(args) {
    return cp.execFileSync('git', args, { cwd: REPO, stdio: ['ignore', 'pipe', 'pipe'] });
}

function loadBaseline(root, archive) {
    var read;
    if (archive) {
        var hash = crypto.createHash('sha256').update(fs.readFileSync(archive)).digest('hex');
        assert.strictEqual(hash, BASE_ARCHIVE_SHA256, 'the published FULLMAP 3.1.2 tool archive digest');
        read = function (file) { return cp.execFileSync('tar', ['-xzOf', archive, file]); };
    } else {
        try { git(['cat-file', '-e', BASE_COMMIT + '^{commit}']); } catch (e) { return null; }
        read = function (file) {
            return git(['show', BASE_COMMIT + ':native/fullmap-map/' + file.replace(/^files\//, 'patch/')]);
        };
    }
    var component = JSON.parse(read('component.json').toString('utf8'));
    assert.strictEqual(component.version, BASE_VERSION);
    var scripts = path.join(root, 'baseline');
    fs.mkdirSync(scripts);
    SCRIPTS.forEach(function (name) { fs.writeFileSync(path.join(scripts, name), read('files/' + name)); });
    console.log('baseline: FULLMAP ' + BASE_VERSION + (archive ? ' (published archive)' : ' (pinned Git source)'));
    return { component: component, record: require(path.join(scripts, 'patch_record.js')), scripts: scripts };
}

function verifyHooks(component) {
    assert.strictEqual(component.id, 'fullmap-map');
    assert.strictEqual(component.kind, 'tool');
    assert.deepStrictEqual(component.activate, ['node', 'namespace_guard.js', 'activate-map']);
    assert.deepStrictEqual(component.deactivate, ['node', 'patchd.js', 'deactivate']);
}

function fixtureStatus(dir, target, coding) {
    var script = path.join(dir, 'carplay_patch.js');
    function run(cmd) {
        var result = cp.spawnSync(process.execPath, [script, cmd, '--target', target, '--kombi', coding],
            { encoding: 'utf8', timeout: 10000 });
        assert.ifError(result.error);
        return result;
    }
    var status = run('status');
    assert.strictEqual(status.status, 0, status.stderr);
    assert(/^known:\s+NO\b/m.test(status.stdout), status.stdout);
    assert(/^restorable:\s+no\b/m.test(status.stdout), status.stdout);
    var probe = run('probe');
    assert.strictEqual(probe.status, 0, probe.stderr);
    assert(/^patchable:\s+no\b/m.test(probe.stdout), probe.stdout);
    var verify = run('verify');
    assert.strictEqual(verify.status, 1, verify.stdout + verify.stderr);
    assert(/^FAIL: /m.test(verify.stderr), verify.stderr);
}

function checkRecordPair(writeRecord, readRecord, target) {
    var fields = { patched: false, proven: false, by: 'recovery', fails: 3 };
    writeRecord.write(target, fields);
    var record = readRecord.current(target);
    assert(record, 'the other version reads the saved recovery record');
    Object.keys(fields).forEach(function (key) { assert.strictEqual(record[key], fields[key], key); });
    assert.strictEqual(record.ino, fs.statSync(target).ino);
    assert.strictEqual(record.size, fs.statSync(target).size);
    assert.strictEqual(record.mtime, fs.statSync(target).mtime.getTime());
}

var root = fs.mkdtempSync(path.join(os.tmpdir(), 'fullmap-rollback-'));
try {
    var base = loadBaseline(root, process.env.FULLMAP_ROLLBACK_BASELINE_TGZ);
    var component = JSON.parse(fs.readFileSync(path.join(PATCH, '..', 'component.json'), 'utf8'));
    var target = path.join(root, 'fixture');
    var coding = path.join(root, 'coding');
    fs.mkdirSync(coding);
    fs.writeFileSync(target, 'FULLMAP plain fixture\n');

    check('the candidate has the installed tool identity and the Store rollback hooks', function () {
        verifyHooks(component);
        if (base) verifyHooks(base.component);
        /* These two fields belong to the catalog and are absent from the packed tool manifest. */
        assert.strictEqual(component.uninstallable, true);
        assert.strictEqual(component.requires['mgu-deploy'], '0.7.17');
    });
    check('read-only status, probe and verify leave an unsupported file as it was', function () {
        var bytes = fs.readFileSync(target);
        var files = fs.readdirSync(root).sort();
        var st = fs.statSync(target);
        fixtureStatus(PATCH, target, coding);
        if (base) fixtureStatus(base.scripts, target, coding);
        assert(fs.readFileSync(target).equals(bytes));
        assert.deepStrictEqual(fs.readdirSync(root).sort(), files);
        assert.strictEqual(fs.statSync(target).ino, st.ino);
        assert.strictEqual(fs.statSync(target).mtime.getTime(), st.mtime.getTime());
    });
    check('recovery record survives a candidate restart', function () {
        checkRecordPair(currentRecord, currentRecord, target);
    });
    if (base) {
        check('candidate reads a recovery record saved by FULLMAP 3.1.2', function () {
            checkRecordPair(base.record, currentRecord, target);
        });
        check('FULLMAP 3.1.2 reads the candidate recovery record after downgrade', function () {
            checkRecordPair(currentRecord, base.record, target);
        });
    } else {
        console.log('SKIP: cross-version records need the published FULLMAP baseline or its pinned Git commit');
    }
    check('a recovery record for the replaced file is stale in both versions', function () {
        var replacement = target + '.new', st = fs.statSync(target);
        fs.writeFileSync(replacement, fs.readFileSync(target));
        fs.utimesSync(replacement, st.atime, st.mtime);
        fs.renameSync(replacement, target);
        assert.strictEqual(fs.statSync(target).size, st.size);
        assert.notStrictEqual(fs.statSync(target).ino, st.ino);
        assert.strictEqual(currentRecord.current(target), null);
        if (base) assert.strictEqual(base.record.current(target), null);
    });
    console.log(checks + ' checks passed');
} finally {
    cp.execFileSync('rm', ['-rf', root]);
}
