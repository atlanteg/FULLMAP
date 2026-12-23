'use strict';
/**
 * speed_source - the car's live speed -> the native tool's self-drawn pod.
 *
 * Vehicle2.statusCarSpeed2 is the same signal the head unit's own "parked
 * only" logic uses: speedVehicleCentreOfGravity in 1/64 km/h, 65535 for "no
 * reading". The tool needs no SOME/IP of its own; it takes a whole km/h over
 * the control socket as {"cmd":"speed","kmh":"68"}.
 *
 * The control socket is open only while one of this app's pages is visible,
 * and the driver looks at the cluster, not at this app. So the reading also
 * goes to a world-readable file in /dev/shm that the tool polls; the file's
 * mtime is its freshness, and a stalled app shows dashes, not an old number.
 *
 * Push changes from the subscription and poll getValue() every 2 s to
 * refresh an unchanged speed. Publish each successful poll as it returns.
 */
const fs = require('fs');

const IFACE = 'de.bmw.infotainment.vehicle.Vehicle2';
const INSTANCE = '1';
const FIELD = 'statusCarSpeed2';
const POLL_MS = 2000;
const SCALE = 0.015625;
const INVALID = 65535;
const SHARED_PATH = '/dev/shm/fullmap-map-speed';

function kmhOf(value) {
    const raw = value && value.speedVehicleCentreOfGravity;
    if (typeof raw !== 'number' || !isFinite(raw) || raw === INVALID || raw < 0) return null;
    return Math.round(raw * SCALE);
}

/* A rename keeps the tool from reading half a number. /dev/shm is world
 * writable, so this needs no permission the app does not already have. */
function writeShared(kmh, path = SHARED_PATH) {
    const tmp = `${path}.tmp`;
    try {
        fs.writeFileSync(tmp, `${kmh === null ? -1 : kmh}\n`, { mode: 0o644 });
        fs.renameSync(tmp, path);
    } catch (err) {
        /* the socket may still be up; the tool then falls back to dashes */
    }
}

function watch(someipBuilders, control, log, options) {
    const pollMs = (options && options.pollMs) || POLL_MS;
    const sharedPath = (options && options.sharedPath) || SHARED_PATH;
    let proxy = null;
    let current = null;
    let stopped = false;
    let field = null;
    let pending = false;
    let revision = 0;
    let sentAt = 0;

    const send = () => {
        if (stopped) return;
        const value = current === null ? -1 : current;
        const t = process.hrtime();
        const at = t[0] * 1000 + Math.floor(t[1] / 1e6);
        sentAt = Date.now();
        writeShared(value, sharedPath);
        /* The socket is closed whenever the page is hidden. A send on a
         * closed socket must never take the timer (or the process) down:
         * the shared file above is what keeps the pod fed while hidden. */
        try {
            control.render.send({ cmd: 'speed', kmh: String(value), speed_at_ms: String(at) });
        } catch (_) {}
    };

    const tick = () => {
        if (stopped || !field || pending) return;
        pending = true;
        const before = revision;
        Promise.resolve()
            .then(() => field.getValue())
            .then((v) => {
                if (stopped || before !== revision) return;
                current = kmhOf(v);
                send();
            }, () => { /* The previous sample keeps its original timestamp. */ })
            .then(() => { pending = false; });
    };

    Promise.resolve()
        .then(() => someipBuilders.buildTypedProxy(IFACE, INSTANCE))
        .then((p) => { proxy = p; return proxy.init(); })
        .then(() => proxy.waitUntilAvailable())
        .then(() => proxy[FIELD].subscribe((v) => {
            if (stopped) return;
            const next = kmhOf(v);
            ++revision;
            if (next === current && Date.now() - sentAt < pollMs) return;
            current = next;
            send();
        }))
        .then(() => { field = proxy[FIELD]; tick(); })
        .catch((err) => {
            if (log) log.warn(`vehicle speed unavailable from ${IFACE}: ${err && err.message}`);
            if (current === null) send();
        });

    /* Do NOT unref this timer. With the page hidden the control socket is
     * closed, and an unref'd interval is the last handle keeping the app's
     * event loop alive: Node then exits and the shared file stops being
     * written, which is exactly the "always dashes" failure on the car.
     * stop() clears it on shutdown, so this does not block a clean exit. */
    const timer = setInterval(tick, pollMs);

    return {
        stop() {
            stopped = true;
            if (timer) clearInterval(timer);
        },
        speed: () => current,
    };
}

module.exports = { watch, kmhOf, writeShared, IFACE, INSTANCE, FIELD, POLL_MS, SCALE, INVALID, SHARED_PATH };
