#!/usr/bin/env node
// SPDX-License-Identifier: GPL-3.0-or-later
/* Executable permissions across planning and recovery of a legacy install,
 * under a restrictive installer umask. Uses only synthetic ELF fixtures. */
'use strict';

var assert = require('assert');
var fs = require('fs');
var os = require('os');
var path = require('path');
var cp = require('child_process');
require('./head_unit_env.js');
var synthetic = require('./synthetic_carplay.js');
var legacy = require('./legacy_carplay_fixture.js');
var script = path.join(__dirname, '..', 'carplay_patch.js');
var dir = fs.mkdtempSync(path.join(os.tmpdir(), 'woc-permissions-'));
var target = path.join(dir, 'carplay');
var preload = path.join(dir, 'preload.js');
var original = synthetic.build().buf;
var checks = 0;

function mode(file) { return fs.statSync(file).mode & 0o7777; }
function run(cmd, yes, busy) {
    var args = ['--require', preload, script, cmd, '--target', target];
    if (cmd === 'plan') args = args.concat(['--panel', 'high', '--out', path.join(dir, 'map.plan')]);
    if (yes) args.push('--yes');
    return cp.spawnSync(process.execPath, args, {
        encoding: 'utf8', env: Object.assign({}, process.env, { WOC_TEST_BUSY: busy ? '1' : '' })
    });
}
function success(r) { assert.strictEqual(r.status, 0, r.stdout + r.stderr); }
function check(name, fn) { fn(); checks++; console.log('ok   ' + name); }
function statusRestorable(want) {
    var r = run('status'); success(r);
    assert.strictEqual(/^restorable: yes$/m.test(r.stdout), want, r.stdout);
}

try {
    fs.writeFileSync(preload, "process.umask(0o077);\n" +
        "if (process.env.WOC_TEST_BUSY === '1') { var fs = require('fs'), rename = fs.renameSync;" +
        " fs.renameSync = function(a, b) { if (/\\.fullmap-tmp$/.test(a)) { var e = new Error('busy'); e.code = 'EBUSY'; throw e; } return rename(a, b); }; }\n");
    fs.writeFileSync(target, original);
    fs.chmodSync(target, 0o755);
    var owner = fs.statSync(target);

    check('plan under umask 077 keeps original bytes, mode and owner', function () {
        success(run('plan'));
        assert(fs.readFileSync(target).equals(original));
        assert.strictEqual(mode(target), 0o755);
        assert.strictEqual(fs.statSync(target).uid, owner.uid);
        assert.strictEqual(fs.statSync(target).gid, owner.gid);
        assert(!fs.existsSync(target + '.fullmap-orig'));
    });
    check('revert under umask 077 restores a legacy backup, including mode and owner', function () {
        legacy.seed(target, original);
        assert.strictEqual(mode(target + '.fullmap-orig'), 0o600);
        fs.chmodSync(target, 0o700);
        assert.notStrictEqual(run('revert').status, 0);
        assert.strictEqual(mode(target), 0o700);
        success(run('revert', true));
        assert(fs.readFileSync(target).equals(original));
        assert.strictEqual(mode(target), 0o755);
        assert.strictEqual(fs.statSync(target).uid, owner.uid);
        assert.strictEqual(fs.statSync(target).gid, owner.gid);
    });
    check('original bytes with 0700 request recovery; status is read-only', function () {
        fs.chmodSync(target, 0o700);
        statusRestorable(true);
        assert.strictEqual(mode(target), 0o700);
    });
    check('permissions-only revert needs --yes, repairs mode and clears recovery request', function () {
        assert.notStrictEqual(run('revert').status, 0);
        assert.strictEqual(mode(target), 0o700);
        success(run('revert', true));
        assert(fs.readFileSync(target).equals(original));
        assert.strictEqual(mode(target), 0o755);
        statusRestorable(false);
    });
    check('revert repairs a restrictive temporary file before replacing the executable', function () {
        legacy.seed(target, original);
        fs.writeFileSync(target + '.fullmap-tmp', 'interrupted write', { mode: 0o600 });
        success(run('revert', true));
        assert.strictEqual(mode(target), 0o755);
        assert(fs.readFileSync(target).equals(original));
    });
    check('busy-rename fallback repairs permissions on revert', function () {
        legacy.seed(target, original);
        fs.chmodSync(target, 0o700);
        success(run('revert', true, true));
        assert.strictEqual(mode(target), 0o755);
        assert(fs.readFileSync(target).equals(original));
    });
    check('a firmware replacement is not eligible for permissions-only recovery', function () {
        var other = synthetic.build({ pad: 16 }).buf;
        fs.writeFileSync(target, other);
        fs.chmodSync(target, 0o700);
        statusRestorable(false);
        assert.notStrictEqual(run('revert', true).status, 0);
        assert.strictEqual(mode(target), 0o700);
        assert(fs.readFileSync(target).equals(other));
    });
    check('an original at 0555 runs for carplay.service\'s user: plan and revert leave its mode', function () {
        fs.writeFileSync(target, original);
        fs.chmodSync(target, 0o555);
        statusRestorable(false);
        success(run('revert'));
        assert.strictEqual(mode(target), 0o555);
        success(run('plan'));
        assert.strictEqual(mode(target), 0o555);
        success(run('revert', true));
        assert(fs.readFileSync(target).equals(original));
        fs.chmodSync(target, 0o555);
        success(run('revert'));
        assert.strictEqual(mode(target), 0o555);
        fs.chmodSync(target, 0o700);
    });
    check('unknown equal bytes and backup do not request permissions-only recovery', function () {
        fs.writeFileSync(target, 'unknown build');
        fs.writeFileSync(target + '.fullmap-orig', 'unknown build');
        fs.unlinkSync(target + '.fullmap-orig.json');
        statusRestorable(false);
        assert.strictEqual(mode(target), 0o700);
    });
    console.log('\n' + checks + ' checks passed');
} finally {
    cp.execFileSync('rm', ['-rf', dir]);
}
