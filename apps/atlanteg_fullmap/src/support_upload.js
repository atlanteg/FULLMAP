// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

const fs = require('fs');
const dns = require('dns');
const net = require('net');
const http = require('http');
const https = require('https');
const { URL } = require('url');
const MAX_BYTES = 16 * 1024 * 1024;
const MAX_CHUNK = 6 * 1024;

function endpoint(value) {
    if (typeof value !== 'string' || value.length > 512) return null;
    try {
        const url = new URL(value);
        return url.protocol === 'https:' && url.hostname && !url.username && !url.password &&
            !url.search && !url.hash ? url : null;
    } catch (_) {
        return null;
    }
}

function validVin(vin) {
    return typeof vin === 'string' && /^[A-HJ-NPR-Z0-9]{17}$/.test(vin) && !/^0+$/.test(vin);
}

function uplink() {
    try {
        const lease = JSON.parse(fs.readFileSync('/run/mgu-uplink/lease.json', 'utf8'));
        const options = {};
        if (net.isIPv4(lease.ip)) options.localAddress = lease.ip;
        if (Array.isArray(lease.dns) && lease.dns.length) {
            const resolver = new dns.Resolver();
            resolver.setServers(lease.dns);
            options.lookup = (host, opts, cb) => resolver.resolve4(host, (err, ips) => cb(err, ips && ips[0], 4));
        }
        return { options, network: JSON.stringify([lease.interface, lease.ip, lease.router, lease.dns]) };
    } catch (_) {
        return { options: {}, network: '' };
    }
}

function capture(source, done) {
    const match = typeof source === 'string' &&
        /^http:\/\/127\.0\.0\.1:(\d{1,5})\/[a-f0-9]{32}\/woc-logs-\d{8}T\d{6}Z\.tar\.gz$/.exec(source);
    if (!match || Number(match[1]) < 1 || Number(match[1]) > 65535) {
        done(null);
        return () => {};
    }
    let req, response, finished = false;
    const timeout = setTimeout(() => finish(null), 30000);
    function finish(data) {
        if (finished) return;
        finished = true;
        clearTimeout(timeout);
        if (!data) {
            if (response) response.destroy();
            if (req) req.destroy();
        }
        done(data);
    }
    req = http.get(source, (res) => {
        response = res;
        res.on('error', () => finish(null));
        res.on('aborted', () => finish(null));
        const size = Number(res.headers['content-length']);
        if (res.statusCode !== 200 || !Number.isInteger(size) || size < 3 || size > MAX_BYTES) return finish(null);
        const data = Buffer.alloc(size);
        let received = 0;
        res.on('data', (chunk) => {
            if (received + chunk.length > size) return finish(null);
            received += chunk.copy(data, received);
        });
        res.on('end', () => finish(received === size ? data : null));
    });
    req.on('error', () => finish(null));
    return () => finish(null);
}

function retryAfter(value) {
    if (typeof value !== 'string') return 0;
    const delay = /^\d+$/.test(value) ? Number(value) * 1000 : Date.parse(value) - Date.now();
    return Number.isFinite(delay) ? Math.min(Number.MAX_SAFE_INTEGER - Date.now(), Math.max(0, delay)) : 0;
}

function request(destination, job, data, options, session, timeoutMs, done) {
    const url = endpoint(destination);
    let secure = false, socket, req, response, finished = false;
    const timer = setTimeout(() => finish({ failed: true, stalled: secure }), timeoutMs);
    function finish(result) {
        if (finished) return;
        finished = true;
        clearTimeout(timer);
        if (result.failed) {
            if (response) response.destroy();
            if (req) req.destroy();
        }
        done(result);
    }
    try {
        req = https.request(Object.assign({}, options, {
            hostname: url.hostname, port: url.port || 443, path: url.pathname, method: 'POST',
            agent: false, secureProtocol: 'TLSv1_2_method', rejectUnauthorized: true, session,
            headers: { 'Connection': 'close', 'Content-Type': 'application/octet-stream',
                'Content-Length': data.length, 'X-Fullmap-Vin': job.vin,
                'X-Fullmap-Upload': job.id, 'X-Fullmap-Sha256': job.sha,
                'Content-Range': `bytes ${job.offset}-${job.offset + data.length - 1}/${job.bytes}` }
        }), (res) => {
            response = res;
            const status = res.statusCode;
            const wait = retryAfter(res.headers['retry-after']);
            if ((status < 200 || status >= 300) && status !== 409) {
                return finish({ failed: true, status, wait });
            }
            let length = 0;
            const chunks = [];
            res.on('data', (chunk) => {
                length += chunk.length;
                if (length > 256) return finish({ failed: true, status });
                chunks.push(chunk);
            });
            res.on('aborted', () => finish({ failed: true }));
            res.on('error', () => finish({ failed: true }));
            res.on('end', () => {
                let ack;
                try { ack = JSON.parse(Buffer.concat(chunks).toString('utf8')); }
                catch (_) { return finish({ failed: true, status }); }
                finish({ status, wait, ack, session: socket && socket.getSession() });
            });
        });
        req.on('socket', (s) => {
            socket = s;
            s.once('secureConnect', () => { secure = true; });
        });
        req.on('error', () => finish({ failed: true }));
        req.end(data);
    } catch (_) {
        setImmediate(() => finish({ failed: true }));
    }
    return () => finish({ cancelled: true, failed: true });
}

module.exports = { endpoint, validVin, uplink, capture, request, MAX_BYTES, MAX_CHUNK };
