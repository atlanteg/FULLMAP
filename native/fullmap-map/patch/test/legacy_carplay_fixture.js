// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

/* Old releases left a backup alongside the synthetic CarPlay image these
 * tests use. Seed that disk state directly when exercising current revert. */
const assert = require('assert');
const crypto = require('crypto');
const fs = require('fs');
const patcher = require('../carplay_patch.js');

function backup(target, original, mode) {
    fs.writeFileSync(target + '.fullmap-orig', original, { mode: 0o600 });
    const st = fs.statSync(target);
    fs.writeFileSync(target + '.fullmap-orig.json', JSON.stringify({
        target: target,
        sha256_original: crypto.createHash('sha256').update(original).digest('hex'),
        mode: mode === undefined ? st.mode & 0o7777 : mode,
        uid: st.uid,
        gid: st.gid
    }), { mode: 0o600 });
}

function seed(target, original) {
    const state = patcher.classify(original);
    assert(state.ok, 'synthetic fixture should classify');
    const change = patcher.edited(original, state, original, 'high', undefined, patcher.resFor('high'));
    assert(!change.wrong && !change.out.equals(original), 'synthetic fixture should contain legacy map changes');
    backup(target, original);
    fs.writeFileSync(target, change.out);
    return change.out;
}

module.exports = { backup: backup, seed: seed };
