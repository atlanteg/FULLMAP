// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const upload = require('./support_upload.js');
const GAP = 8000;
const HOUR = 3600000;
const RETRIES = [5000, 30000, 120000, 600000];
const OAP_DATA = '/var/opt/public/oap';
const MIN_CHUNK = 768;
const LINK_POLICY_KEYS = ['chunk', 'reducedUntil', 'attemptedAt', 'network', 'backupCount',
    'priorityUntil', 'priorityLength', 'noSessionUntil'];

function fsyncDirectory(dir) {
    const fd = fs.openSync(dir, 'r');
    try { fs.fsyncSync(fd); } finally { fs.closeSync(fd); }
}

function writeAtomic(dir, name, data) {
    const temporary = path.join(dir, '.' + name);
    const fd = fs.openSync(temporary, 'w', 0o600);
    try {
        fs.writeFileSync(fd, data);
        fs.fsyncSync(fd);
    } finally { fs.closeSync(fd); }
    fs.renameSync(temporary, path.join(dir, name));
    fsyncDirectory(dir);
}

function routeMatches(job, route) {
    return route && job && job.primary === route.primary && job.backup === route.backup;
}

class SupportQueue {
    constructor(change, options) {
        const opts = options || {};
        this.dir = opts.dir || path.join(OAP_DATA, 'oap_' + process.getuid(), 'data', 'fullmap-support');
        this.change = change;
        this.gap = opts.gap === undefined ? GAP : opts.gap;
        this.timeout = opts.timeout || 15000;
        this.retries = opts.retries || RETRIES;
        this.pending = null;
        this.receipt = null;
        this.policy = null;
        this.sessions = new Map();
        this.route = null;
        this.timer = null;
        this.cancel = null;
        this.storageError = false;
        try {
            const saved = JSON.parse(fs.readFileSync(path.join(this.dir, 'state.json'), 'utf8'));
            this.pending = saved.pending || null;
            this.receipt = saved.receipt || null;
            this.policy = saved.policy || null;
        } catch (e) {
            if (e.code !== 'ENOENT') this.storageError = true;
        }
    }

    stage(route, vin, data) {
        if (this.pending || this.storageError || !upload.validVin(vin) || !upload.endpoint(route.primary) ||
            (route.backup && !upload.endpoint(route.backup))) return false;
        try {
            try { fs.mkdirSync(this.dir, 0o700); }
            catch (e) { if (e.code !== 'EEXIST') throw e; }
            fs.chmodSync(this.dir, 0o700);
            if (!data || data.length > upload.MAX_BYTES || data.length < 3 ||
                data[0] !== 0x1f || data[1] !== 0x8b || data[2] !== 0x08) return false;
            writeAtomic(this.dir, 'archive.gz', data);
            this.pending = {
                id: crypto.randomBytes(16).toString('hex'), vin, bytes: data.length,
                sha: crypto.createHash('sha256').update(data).digest('hex'),
                primary: route.primary, backup: route.backup, offset: 0,
                chunk: upload.MAX_CHUNK, reducedUntil: 0, due: 0, attempts: 0, attemptedAt: 0,
                network: null, backupCount: 0, priorityUntil: 0, priorityLength: 0,
                noSessionUntil: {}, blocked: false
            };
            if (routeMatches(this.policy, route)) {
                LINK_POLICY_KEYS.forEach((key) => { this.pending[key] = this.policy[key]; });
            }
            this.receipt = null;
            return this.persist();
        } catch (_) {
            this.storageError = true;
            return false;
        }
    }

    persist() {
        try {
            writeAtomic(this.dir, 'state.json', JSON.stringify({
                pending: this.pending, receipt: this.receipt, policy: this.policy
            }));
            return true;
        } catch (_) {
            this.storageError = true;
            return false;
        }
    }

    start(route, manual) {
        if (!routeMatches(this.pending, route) || this.storageError) return;
        this.route = route;
        if (manual && this.pending.blocked) {
            this.pending.blocked = false;
            this.persist();
        }
        this.schedule();
    }

    stop() {
        this.route = null;
        clearTimeout(this.timer);
        this.timer = null;
        if (this.cancel) this.cancel();
        this.cancel = null;
    }

    schedule() {
        if (!this.route || !this.pending || this.pending.blocked || this.storageError || this.timer || this.cancel) return;
        const wait = Math.max(this.pending.due, this.pending.attemptedAt + this.gap) - Date.now();
        this.timer = setTimeout(() => {
            this.timer = null;
            this.attempt();
        }, Math.min(2147483647, Math.max(0, wait)));
    }

    attempt() {
        const job = this.pending;
        const waitUntil = Math.max(job.due, job.attemptedAt + this.gap);
        if (Date.now() < waitUntil) return this.schedule();
        const link = upload.uplink();
        const network = crypto.createHash('sha256').update(link.network).digest('hex');
        if (job.network !== network) {
            job.network = network;
            job.backupCount = 0;
            job.priorityUntil = 0;
            job.priorityLength = 0;
            job.alternate = null;
            this.sessions.clear();
        }
        const backupFirst = job.backup && job.priorityUntil > Date.now();
        const first = backupFirst ? job.backup : job.primary;
        const next = backupFirst ? job.primary : job.backup;
        const alternate = job.alternate;
        const destination = alternate ? alternate.url : first;
        const count = Math.min(alternate ? alternate.bytes : job.chunk, job.bytes - job.offset);
        const data = Buffer.alloc(count);
        try {
            const fd = fs.openSync(path.join(this.dir, 'archive.gz'), 'r');
            try {
                if (fs.readSync(fd, data, 0, count, job.offset) !== count) throw new Error('incomplete archive');
            } finally { fs.closeSync(fd); }
        } catch (_) {
            this.storageError = true;
            return this.change();
        }
        job.attemptedAt = Date.now();
        if (!this.persist()) return this.change();
        const savedSession = this.sessions.get(destination);
        const ticket = job.noSessionUntil[destination] > Date.now() ? null : savedSession && savedSession.ticket;
        this.cancel = upload.request(destination, job, data, link.options, ticket, this.timeout, (result) => {
            this.cancel = null;
            if (result.cancelled) return;
            this.updateSession(destination, ticket, savedSession, result);
            this.handle(job, data.length, destination, next, result);
            if (this.pending) this.persist();
            this.change();
            this.schedule();
        });
        this.change();
    }

    updateSession(destination, ticket, previous, result) {
        if (result.session) {
            this.sessions.set(destination, { ticket: result.session, failures: 0 });
        } else if (ticket && previous && ++previous.failures >= 2) {
            this.pending.noSessionUntil[destination] = Date.now() + HOUR;
            this.sessions.delete(destination);
        }
    }

    handle(job, count, destination, next, result) {
        const now = Date.now();
        const alternate = job.alternate;
        job.alternate = null;
        const ack = result.ack;
        const offset = ack && ack.next;
        const finished = offset === job.bytes && ack.id === job.id.slice(0, 16);
        const accepted = result.status >= 200 && result.status < 300 && Number.isInteger(offset) &&
            offset >= job.offset + count && offset <= job.bytes && (offset < job.bytes || finished);
        const tryAlternate = !alternate && next && destination !== next && result.status !== 429 && !result.wait;
        const stalled = tryAlternate ? false : !!(result.stalled || (alternate && alternate.stalled));
        if (stalled) {
            job.chunk = Math.max(MIN_CHUNK, Math.floor(job.chunk / 2));
            job.reducedUntil = now + HOUR;
        }
        if (accepted) {
            if (destination === job.primary) {
                job.backupCount = 0;
                job.priorityUntil = 0;
                job.priorityLength = 0;
            } else if (alternate) {
                if (++job.backupCount >= 2 || (job.priorityLength && job.priorityUntil <= now)) {
                    job.priorityLength = job.priorityLength ? Math.min(24 * HOUR, 2 * job.priorityLength) : HOUR;
                    job.priorityUntil = now + job.priorityLength;
                }
            }
            if (finished) {
                this.receipt = { id: ack.id, primary: job.primary };
                this.policy = { primary: job.primary, backup: job.backup };
                LINK_POLICY_KEYS.forEach((key) => { this.policy[key] = job[key]; });
                this.pending = null;
                if (this.persist()) {
                    try { fs.unlinkSync(path.join(this.dir, 'archive.gz')); } catch (_) {}
                }
                return;
            }
            job.offset = offset;
            job.attempts = 0;
            if (count === job.chunk && now >= job.reducedUntil) job.chunk = Math.min(upload.MAX_CHUNK, job.chunk * 2);
            job.due = now + Math.max(this.gap, result.wait || 0);
            return;
        }
        if (result.status === 409 && Number.isInteger(offset) && offset >= 0 && offset < job.offset) {
            job.offset = offset;
            job.due = now + Math.max(this.gap, result.wait || 0);
            return;
        }
        const transient = !result.status || result.status >= 500 || result.status === 429 || result.status === 408 ||
            (result.status >= 200 && result.status < 300);
        if (!transient) {
            job.blocked = true;
            return;
        }
        if (tryAlternate) {
            job.alternate = { url: next, bytes: count, stalled: !!result.stalled };
            job.due = now + this.gap;
            return;
        }
        if (job.priorityUntil <= now) job.backupCount = 0;
        const backoff = this.retries[Math.min(job.attempts++, this.retries.length - 1)];
        job.due = now + Math.max(this.gap, Math.round(backoff * (1 + Math.random() / 4)), result.wait || 0);
    }
}

module.exports = { SupportQueue, routeMatches };
