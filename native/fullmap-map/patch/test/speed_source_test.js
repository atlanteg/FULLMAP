// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

const assert = require('assert');
const { SpeedSource } = require('../../tools/woc_speed_source.js');

const reading = kmh => ({ speedVehicleCentreOfGravity: kmh * 64 });

async function testStop() {
    let now = 100000;
    let notify;
    let completeRead;
    let reads = 0;
    const samples = [];
    const proxy = {
        subscribeToAvailability: () => Promise.resolve(),
        subscribe: ({ onReceive }) => { notify = onReceive; },
        isAvailable: () => true,
        getValue: () => {
            if (++reads === 1) return new Promise(resolve => { completeRead = resolve; });
            return Promise.reject(new Error('no provider'));
        },
        shutdown: () => Promise.resolve(),
    };
    const source = new SpeedSource(proxy, text => samples.push(text.trim().split(' ').map(Number)), () => now);
    try {
        await source.start();
        await new Promise(resolve => setImmediate(resolve));
        assert.equal(typeof completeRead, 'function');
        for (const speed of [10, 8, 3, 0]) {
            now += 100;
            notify(reading(speed));
            source.tick();
        }
        assert.deepStrictEqual(samples.slice(1), [[100100, 10], [100200, 8], [100300, 3], [100400, 0]]);

        completeRead(reading(8));
        await new Promise(resolve => setImmediate(resolve));
        assert.equal(source.pending, false);
        now += 100;
        source.tick();
        assert.equal(samples[samples.length - 1][1], 0, 'a late reply must not revive a speed before the stop');

        now += 1500;
        source.tick();
        assert.equal(samples[samples.length - 1][1], -1, 'a stale sample is not published as a fresh reading');
        await new Promise(resolve => setImmediate(resolve));
        notify(reading(0));
        source.tick();
        assert.deepStrictEqual(samples[samples.length - 1], [now, 0], 'a new stopped reading is valid zero');
    } finally {
        await source.stop();
    }
    console.log('Speed source: 10 → 8 → 3 → 0, late reply, expiry and fresh zero: PASS');
}

testStop().catch(error => { console.error(error); process.exitCode = 1; });
