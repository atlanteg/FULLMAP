// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

const assert = require('assert');
const cp = require('child_process');
const crypto = require('crypto');
const fs = require('fs');
const http = require('http');
const https = require('https');
const net = require('net');
const os = require('os');
const path = require('path');
const zlib = require('zlib');
const { SupportQueue } = require('../apps/atlanteg_fullmap/src/support_queue.js');

const VIN = 'ZZZ00000000000001';
const UPLOAD = '/v1/fullmap/reports';
const TCP_LIMIT = 5400;
const gzip = zlib.gzipSync(crypto.randomBytes(15000));
const MAX_CHUNK = 6144;
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'fullmap-support-'));
const servers = [];
const sockets = new Set();

function sleep(ms) { return new Promise((resolve) => setTimeout(resolve, ms)); }
async function until(test, why) {
    for (let i = 0; i < 500; i++) {
        if (test()) return;
        await sleep(20);
    }
    throw new Error('Timed out: ' + why);
}

async function listen(server) {
    servers.push(server);
    server.on('connection', (sock) => {
        sockets.add(sock);
        sock.on('close', () => sockets.delete(sock));
        sock.on('error', () => {});
    });
    await new Promise((resolve, reject) => {
        server.once('error', reject);
        server.listen(0, '127.0.0.1', resolve);
    });
    return server.address().port;
}

function freezeAfterLimit(port, limit, hits) {
    return net.createServer((client) => {
        const upstream = net.connect(port, '127.0.0.1');
        let bytes = 0;
        function forward(data, socket) {
            const remaining = limit - bytes;
            bytes += data.length;
            if (remaining > 0) socket.write(data.subarray(0, remaining));
            if (remaining > 0 && bytes >= limit) hits.push(bytes);
        }
        client.on('data', (data) => forward(data, upstream));
        upstream.on('data', (data) => forward(data, client));
        client.on('close', () => upstream.destroy());
        upstream.on('close', () => client.destroy());
        upstream.on('error', () => client.destroy());
    });
}

const url = (port) => `https://127.0.0.1:${port}${UPLOAD}`;
function queue(name) {
    return new SupportQueue(() => {}, { dir: path.join(tmp, name), gap: 20, timeout: 500, retries: [20, 40] });
}
function verifyReport(root, id) {
    assert.deepStrictEqual(fs.readFileSync(path.join(root, id, 'logs.tar.gz')), gzip);
    assert.strictEqual(JSON.parse(fs.readFileSync(path.join(root, id, 'report.json'))).vin, VIN);
    assert.strictEqual(fs.statSync(path.join(root, id)).mode & 0o777, 0o700);
    assert.strictEqual(fs.statSync(path.join(root, id, 'logs.tar.gz')).mode & 0o777, 0o600);
    assert.strictEqual(fs.statSync(path.join(root, id, 'report.json')).mode & 0o777, 0o600);
}

async function tests(port, cert, key, reports) {
    const received = [];
    let ignoreFirst = false;
    let ignored = 0;
    let failPrimary = true;
    function proxy(req, res) {
        const record = { host: req.headers.host, range: req.headers['content-range'], upload: req.headers['x-fullmap-upload'],
            length: Number(req.headers['content-length']), connection: req.headers.connection,
            resumed: req.socket.isSessionReused() };
        received.push(record);
        const remote = http.request({ host: '127.0.0.1', port, path: req.url, method: req.method,
            headers: req.headers }, (response) => {
            if (ignoreFirst) {
                ignoreFirst = false;
                ignored++;
                response.resume();
                return;
            }
            res.writeHead(response.statusCode, response.headers);
            response.pipe(res);
        });
        remote.on('error', () => res.destroy());
        req.pipe(remote);
    }
    const settings = { cert: fs.readFileSync(cert), key: fs.readFileSync(key) };
    const normal = await listen(https.createServer(settings, proxy));
    const hits = [];
    const impaired = await listen(freezeAfterLimit(normal, TCP_LIMIT, hits));
    const primary = await listen(https.createServer(settings, (req, res) => {
        if (!failPrimary) return proxy(req, res);
        received.push({ offline: true, range: req.headers['content-range'], upload: req.headers['x-fullmap-upload'] });
        res.writeHead(503, { Connection: 'close' });
        res.end();
    }));
    const queues = [];
    function track(name) { const result = queue(name); queues.push(result); return result; }
    try {
        const shrink = track('shrinking');
        const slow = { primary: url(impaired), backup: null };
        assert(shrink.stage(slow, VIN, gzip));
        const firstId = shrink.pending.id;
        shrink.start(slow);
        await until(() => shrink.receipt, 'forwarding after silent TCP freeze');
        assert(hits.length > 0, 'a TCP socket silently stopped forwarding at the limit');
        assert(received.some((r) => r.upload === firstId && r.length === 3072), 'a post-TLS freeze halves the payload');
        verifyReport(reports, firstId);

        const backup = track('backup');
        const failover = { primary: url(primary), backup: url(normal) };
        assert(backup.stage(failover, VIN, gzip));
        const backupId = backup.pending.id;
        backup.start(failover);
        await until(() => backup.receipt, 'fallback delivery');
        const failoverAttempts = received.filter((r) => r.upload === backupId);
        assert.strictEqual(failoverAttempts.filter((r) => r.offline).length, 2, 'two fallback successes prefer the backup');
        assert.strictEqual(failoverAttempts[0].range, failoverAttempts[1].range, 'fallback retries the same byte range');
        verifyReport(reports, backupId);
        failPrimary = false;

        const lost = track('resume');
        const routes = { primary: url(normal), backup: null };
        assert(lost.stage(routes, VIN, gzip));
        const lostId = lost.pending.id;
        ignoreFirst = true;
        lost.start(routes);
        await until(() => ignored === 1, 'server committed before losing the response');
        assert.strictEqual(lost.pending.offset, 0);
        lost.stop();
        const restored = track('resume');
        assert.strictEqual(restored.pending.id, lostId);
        restored.start(routes);
        await until(() => restored.receipt, 'resuming a persisted upload');
        verifyReport(reports, lostId);
        assert.deepStrictEqual(fs.readdirSync(reports).sort(), [firstId, backupId, lostId].sort());
        const posted = received.filter((r) => Number.isInteger(r.length));
        assert(posted.every((r) => r.length <= MAX_CHUNK && r.connection === 'close'));
        assert(posted.some((r) => r.resumed), 'independent TLS connections resume a session');

        const missing = await new Promise((resolve, reject) => {
            https.get(url(normal) + '/' + lostId, { ca: fs.readFileSync(cert) }, (res) => {
                res.resume();
                resolve(res.statusCode);
            }).on('error', reject);
        });
        assert.strictEqual(missing, 404);
        console.log('FULLMAP support: silent TCP freeze, shrink, fallback replay, persisted resume, no duplicates, private files');
    } finally {
        queues.forEach((q) => q.stop());
    }
}

async function main(cert, key) {
    const reports = path.join(tmp, 'reports');
    const reserved = net.createServer();
    const port = await listen(reserved);
    await new Promise((resolve) => reserved.close(resolve));
    const env = Object.assign({}, process.env, { FULLMAP_REPORTS_DIR: reports, FULLMAP_REPORT_PORT: String(port) });
    const receiver = cp.spawn('python3', [path.join(__dirname, 'fullmap_support_receiver.py')],
        { env, stdio: ['ignore', 'inherit', 'inherit'] });
    try {
        await until(() => fs.existsSync(reports), 'Python report receiver');
        await tests(port, cert, key, reports);
    } finally {
        receiver.kill();
        await new Promise((resolve) => receiver.on('exit', resolve));
    }
}

if (process.argv[2] === '--trusted-ca') {
    main(process.argv[3], process.argv[4]).catch((err) => {
        console.error(err);
        process.exitCode = 1;
    }).finally(() => {
        sockets.forEach((socket) => socket.destroy());
        servers.forEach((server) => server.close());
        fs.rmSync(tmp, { recursive: true, force: true });
    });
} else {
    try {
        const cert = path.join(tmp, 'cert.pem');
        const key = path.join(tmp, 'key.pem');
        const config = path.join(tmp, 'tls.cnf');
        fs.writeFileSync(config, '[req]\nprompt=no\ndistinguished_name=dn\nx509_extensions=ext\n' +
            '[dn]\nCN=127.0.0.1\n[ext]\nsubjectAltName=IP:127.0.0.1\nbasicConstraints=critical,CA:TRUE\n');
        cp.execFileSync('openssl', ['req', '-new', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '1',
            '-keyout', key, '-out', cert, '-config', config], { stdio: 'ignore' });
        cp.execFileSync(process.execPath, [__filename, '--trusted-ca', cert, key], {
            env: Object.assign({}, process.env, { NODE_EXTRA_CA_CERTS: cert }), stdio: 'inherit', timeout: 40000
        });
    } finally {
        fs.rmSync(tmp, { recursive: true, force: true });
    }
}
