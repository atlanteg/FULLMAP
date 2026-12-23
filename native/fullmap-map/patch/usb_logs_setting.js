// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

var fs = require('fs');
var path = require('path');

function flag(dir) { return path.join(dir, '.usb-logs-enabled'); }

function enabled(dir) {
    try {
        var st = fs.lstatSync(flag(dir));
        return st.isFile() && st.nlink === 1 && st.size === 0;
    } catch (err) {
        if (err.code === 'ENOENT') return false;
        throw err;
    }
}

function setEnabled(dir, on) {
    if (on) {
        if (!enabled(dir)) fs.writeFileSync(flag(dir), '', { flag: 'wx', mode: 0o640 });
    } else {
        try { fs.unlinkSync(flag(dir)); } catch (err) {
            if (err.code !== 'ENOENT') throw err;
        }
    }
}

module.exports = { enabled: enabled, setEnabled: setEnabled };
