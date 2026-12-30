// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Robert Nisipeanu
/**
 * logs_control - the Logs page's client of fullmap-map's logs socket
 * (LOGS_PATH, group tm_oap_app). Connecting starts the logs service, which
 * serves the saved archives to a phone on the car's hotspot while the app
 * stays connected and for 15 minutes after a save; the app holds the
 * connection while the Logs page is visible.
 *
 *   app  -> logs  {"cmd":"save"}
 *   app  -> logs  {"cmd":"usb-logs","on":true|false}
 *   logs -> app   {"ev":"state","url":"http://<address>:8475/<token>/"|null,"saving",
 *                  "error":null|"no-space"|"too-large"|"failed","saved","archives":[{"name","size","mtime"}],
 *                  "usb":true|false|null}
 */
'use strict';

const EventEmitter = require('events');
const { LineSocket } = require('./waze_cluster_control.js');
const { t } = require('./i18n.js');
const supportUpload = require('./support_upload.js');
const { SupportQueue, routeMatches } = require('./support_queue.js');

const LOGS_PATH = '/dev/shm/fullmap-map/logs.sock';
const ROWS = 5;
/* A failed save, by the service's error (English keys of src/i18n.js). */
const ERRORS = { 'no-space': 'Not enough space', 'too-large': 'Too large to save', failed: 'Save failed' };

function size(bytes) {
    return bytes >= 1048576 ? t('{0} MB', (bytes / 1048576).toFixed(1)) : t('{0} KB', Math.max(1, Math.round(bytes / 1024)));
}

class LogsControl extends EventEmitter {
    /* options: path, retryMs, log. Emits 'change'. */
    constructor(options) {
        const o = options || {};
        super();
        this.state = null;
        this._readVin = o.readVin || (() => require('oap-sdk/src/utils/getVin')());
        this._readingVin = null;
        this._upload = null;
        this._supportError = null;
        this._queue = new SupportQueue(() => this.emit('change'), o.queue);
        this.socket = new LineSocket({
            path: o.path || LOGS_PATH,
            retryMs: o.retryMs,
            log: o.log,
            onMessage: (msg) => {
                if (msg.ev === 'state') {
                    this.state = msg;
                    this._queue.start(this.supportRoute());
                    this.emit('change');
                } else if (msg.ev === 'support-archive') {
                    this._uploadArchive(msg);
                } else if (msg.ev === 'support-aborted' && this._upload) {
                    this._clearUpload();
                    this._supportError = 'failed';
                    this.emit('change');
                }
            }
        });
        this.socket.on('connect', () => this.emit('change'));
        this.socket.on('close', () => {
            this.state = null;
            this._clearUpload();
            this.emit('change');
        });
    }

    open() {
        this.socket.open();
        this.emit('change');
    }

    close() {
        this.socket.close();
        this.state = null;
        this._clearUpload();
        this._supportError = null;
        this.emit('change');
    }

    shutdown() {
        this._queue.stop();
        this.close();
    }

    save() {
        if (this.canSave()) {
            this.socket.send({ cmd: 'save' });
        }
    }

    canSave() {
        return !!(this.state && !this.state.saving);
    }

    usbEnabled() {
        return this.state && typeof this.state.usb === 'boolean' ? this.state.usb : null;
    }

    toggleUsb() {
        const enabled = this.usbEnabled();
        if (enabled === null) return false;
        return this.socket.send({ cmd: 'usb-logs', on: !enabled });
    }

    supportHost() {
        const route = this.supportRoute();
        if (!route) return '';
        const main = supportUpload.endpoint(route.primary).host;
        return route.backup ? main + ' / ' + supportUpload.endpoint(route.backup).host : main;
    }

    supportRoute() {
        const support = this.state && this.state.support;
        const main = support && supportUpload.endpoint(support.url);
        const backup = support && supportUpload.endpoint(support.backup);
        return main ? { primary: main.href, backup: backup && backup.href !== main.href ? backup.href : null } : null;
    }

    canSendSupport() {
        const route = this.supportRoute();
        if (!route || this._readingVin || this._upload || this._queue.storageError) return false;
        if (this._queue.pending) return routeMatches(this._queue.pending, route) && this._queue.pending.blocked;
        return this.state.support.ready === true;
    }

    sendSupport() {
        if (!this.canSendSupport()) return;
        const route = this.supportRoute();
        if (this._queue.pending) {
            this._queue.start(route, true);
            this.emit('change');
            return;
        }
        const request = Promise.resolve().then(() => this._readVin()).catch(() => null);
        this._readingVin = request;
        this._supportError = null;
        this.emit('change');
        request.then((vin) => {
            if (request !== this._readingVin) return;
            this._readingVin = null;
            const value = typeof vin === 'string' ? vin.trim().toUpperCase() : '';
            if (!supportUpload.validVin(value)) {
                this._supportError = 'no-vin';
            } else if (this.canSendSupport() && routeMatches(route, this.supportRoute()) &&
                       this.socket.send({ cmd: 'send-support' })) {
                this._upload = { primary: route.primary, backup: route.backup, vin: value, cancel: null };
            } else {
                this._supportError = 'failed';
            }
            this.emit('change');
        });
    }

    _uploadArchive(msg) {
        const job = this._upload;
        if (!job || !job.vin) return;
        const destination = supportUpload.endpoint(msg.destination);
        const complete = (data) => {
            if (this._upload !== job) return;
            this._upload = null;
            const queued = data && routeMatches(job, this.supportRoute()) && this._queue.stage(job, vin, data);
            if (!queued) this._supportError = 'failed';
            this.socket.send({ cmd: 'support-result', queued: !!queued });
            if (queued) this._queue.start(this.supportRoute());
            this.emit('change');
        };
        const vin = job.vin;
        job.vin = null;
        if (destination && destination.href === job.primary) {
            job.cancel = supportUpload.capture(msg.source, complete);
        } else {
            complete(null);
        }
    }

    _clearUpload() {
        this._readingVin = null;
        const job = this._upload;
        this._upload = null;
        if (job && job.cancel) job.cancel();
    }

    supportStatusText() {
        if (this._readingVin) return t('In progress');
        if (this._supportError === 'no-vin') return t('VIN unavailable');
        if (this._supportError === 'failed' || this._queue.storageError) return t('Could not send logs');
        if (this._queue.pending) {
            if (this._queue.pending.blocked || !routeMatches(this._queue.pending, this.supportRoute()))
                return t('Could not send logs');
            const progress = Math.floor(100 * this._queue.pending.offset / this._queue.pending.bytes);
            return (this._queue.cancel ? t('Sending logs…') : t('In progress')) + ' ' + progress + '%';
        }
        const receipt = this._queue.receipt;
        const route = this.supportRoute();
        if (receipt && route && receipt.primary === route.primary) return t('Logs sent: {0}', receipt.id);
        const support = this.state && this.state.support;
        switch (support && support.state) {
        case 'saving': return t('Saving…');
        case 'sending': return t('Sending logs…');
        default: break;
        }
        if (this._upload) return t('In progress');
        if (support && support.state === 'failed') return t('Could not send logs');
        return '';
    }

    url() {
        return (this.state && this.state.url) || null;
    }

    statusText() {
        return t('Saved logs: {0}', this._saved());
    }

    _saved() {
        const s = this.state;
        if (!s) {
            return this.socket.link === 'absent' ? t('Unavailable') : t('Connecting…');
        }
        if (s.saving) {
            return t('Saving…');
        }
        if (s.error) {
            return t(ERRORS[s.error] || ERRORS.failed);
        }
        return s.archives && s.archives.length ? String(s.archives.length) : t('None');
    }

    urlText() {
        return t('Address: {0}', this.state ? this.url() || t('Wi-Fi hotspot off') : '—');
    }

    /* ROWS rows: the archives, newest first, then empty ones. */
    rows() {
        const list = (this.state && this.state.archives) || [];
        return Array.from({ length: ROWS }, (_, i) => (list[i] ? `${list[i].name} · ${size(list[i].size)}` : ''));
    }
}

module.exports = { LogsControl, LOGS_PATH, ROWS, ERRORS };
