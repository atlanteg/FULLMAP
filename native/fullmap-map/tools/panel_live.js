// SPDX-License-Identifier: GPL-3.0-or-later
/* A live bench for the on-board computer pages, beside panel_bench --watch.
 *
 * It runs bc_feed.js's own state machine (required as a module, so no
 * SOME/IP is touched), presses the BC button on either steering-column
 * channel with the timings asked for, and writes the shared file the way
 * bc_feed.js does (formatSharedFile). panel_bench --watch draws the panel
 * from that file into panel.png, which the page here shows.
 *
 *   node tools/panel_live.js [--out DIR] [--port 8090] [--page trip]
 *
 * The page listens on 127.0.0.1 only. */
'use strict';

var fs = require('fs');
var http = require('http');
var path = require('path');

var bc = require('../patch/bc_feed.js');

var CH_A = 'IndicatorSteeringColumn';
var CH_B = 'IndicatorSteeringColumnComplete';

function argValue(name, fallback) {
    var i = process.argv.indexOf(name);
    return i >= 0 && i + 1 < process.argv.length ? process.argv[i + 1] : fallback;
}

var OUT_DIR = path.resolve(argValue('--out', path.join(__dirname, '..', '..', '..', 'out')));
var PORT = parseInt(argValue('--port', '8090'), 10);
var BC_FILE = path.join(OUT_DIR, 'bc-live.txt');
var PNG_FILE = path.join(OUT_DIR, 'panel.png');
var T0 = Date.now();
var log = [];

function addLog(line) {
    var t = ((Date.now() - T0) / 1000).toFixed(3);
    log.push(t + '  ' + line);
    if (log.length > 200) log.shift();
    console.log(t + '  ' + line);
}

function writeAtomic(file, text) {
    var tmp = file + '.tmp.' + process.pid;
    fs.writeFileSync(tmp, text);
    fs.renameSync(tmp, file);
}

fs.mkdirSync(OUT_DIR, { recursive: true });

var sm = bc.createStateMachine(argValue('--page', 'trip'), function (snap, reason, source) {
    if (reason === 'init' || reason === 'profile' || reason === 'page') {
        addLog('[bc_feed] page=' + snap.page + ' reason=' + reason + (source ? ' source=' + source : ''));
    }
    writeAtomic(BC_FILE, bc.formatSharedFile(snap));
});

/* The subscriptions start with a snapshot of each channel; the state machine
 * takes the first value of a channel as that, not as a press. */
sm.onStalk({ operationColumnStalks: 0 }, Date.now(), CH_A);
sm.onStalk({ operationColumnStalks: 0 }, Date.now(), CH_B);
sm.updateData({
    trip_km_x10: 1370, odometer_km: 48210, drive_min: 562, fuel_x10: 127, range_km: 372,
    tpms_p: [240, 230, 240, 240], tpms_target: [240, 240, 240, 240], tpms_t: [3, 2, 3, 3],
    title: 'Track', artist: 'Artist', playing: 1, pos_s: 42, dur_s: 215
}, Date.now());
sm.emitNow(Date.now(), 'init');

function stalk(channel, down) {
    var accepted = sm.onStalk({ operationColumnStalks: down ? bc.BC_BIT : 0 }, Date.now(), channel);
    addLog('stalk ' + (channel === CH_A ? 'A' : 'B') + ' ' + (down ? 'down' : 'up') +
        (accepted ? '  -> counted as a press' : ''));
}

/* One press: channel A held for holdMs; in "both" mode channel B reports the
 * same press delayMs later (negative: before A). */
function press(mode, holdMs, delayMs) {
    var hold = Math.max(0, holdMs);
    var startA = delayMs < 0 ? -delayMs : 0;
    var startB = delayMs < 0 ? 0 : delayMs;
    addLog('press mode=' + mode + ' hold=' + hold + 'ms' + (mode === 'both' ? ' delayB=' + delayMs + 'ms' : ''));
    if (mode === 'a' || mode === 'both') {
        setTimeout(function () { stalk(CH_A, true); }, startA);
        setTimeout(function () { stalk(CH_A, false); }, startA + hold);
    }
    if (mode === 'b' || mode === 'both') {
        var s = mode === 'b' ? 0 : startB;
        setTimeout(function () { stalk(CH_B, true); }, s);
        setTimeout(function () { stalk(CH_B, false); }, s + hold);
    }
}

function num(v, fallback) {
    var n = Number(v);
    return isFinite(n) ? n : fallback;
}

function readBody(req, done) {
    var chunks = [];
    req.on('data', function (c) { chunks.push(c); });
    req.on('end', function () {
        try { done(JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}')); } catch (e) { done(null); }
    });
}

var PAGE_HTML = [
    '<!doctype html><html><head><meta charset="utf-8"><title>FULLMAP panel live</title><style>',
    'body{background:#111;color:#ddd;font:14px -apple-system,sans-serif;margin:16px}',
    'img{width:100%;max-width:1920px;border:1px solid #333;background:#000}',
    'fieldset{border:1px solid #333;margin:8px 0;display:inline-block;vertical-align:top}',
    'input{width:64px;background:#222;color:#ddd;border:1px solid #444}',
    'button{background:#2a4d7a;color:#fff;border:0;padding:6px 10px;margin:2px;cursor:pointer}',
    'pre{background:#000;padding:8px;height:260px;overflow:auto;font-size:12px}',
    '#page{font-size:18px;color:#6cf}</style></head><body>',
    '<div>Страница: <span id="page">?</span> &nbsp; Картинка: <span id="png">ещё нет</span></div>',
    '<img id="panel" alt="panel.png появится, когда panel_bench --watch его нарисует">',
    '<div>',
    '<fieldset><legend>Кнопка BC</legend>',
    'Удержание, мс <input id="hold" value="150"> Задержка канала B, мс <input id="delay" value="100"><br>',
    '<button onclick="press(\'a\')">BC: канал A</button>',
    '<button onclick="press(\'b\')">BC: канал B</button>',
    '<button onclick="press(\'both\')">BC: оба канала</button></fieldset>',
    '<fieldset><legend>Страница напрямую</legend><span id="pages"></span></fieldset>',
    '<fieldset><legend>Данные</legend>',
    'Пробег, км <input id="trip" value="137.0"> ODO, км <input id="odo" value="48210"> Время, мин <input id="min" value="562"><br>',
    'Расход, л/100 <input id="fuel" value="12.7"> Запас, км <input id="range" value="372"><br>',
    'Шины, кПа FL <input id="p0" value="240"> FR <input id="p1" value="230"> RL <input id="p2" value="240"> RR <input id="p3" value="240"><br>',
    '<button onclick="sendData()">Применить</button></fieldset>',
    '</div><pre id="log"></pre>',
    '<script>',
    'var lastPng=0;',
    'function post(p,body){return fetch(p,{method:"POST",body:JSON.stringify(body||{})});}',
    'function v(id){return document.getElementById(id).value;}',
    'function press(mode){post("/press",{mode:mode,hold:+v("hold"),delay:+v("delay")});}',
    'function sendData(){post("/data",{trip_km_x10:Math.round(+v("trip")*10),odometer_km:+v("odo"),drive_min:+v("min"),',
    'fuel_x10:Math.round(+v("fuel")*10),range_km:+v("range"),tpms_p:[+v("p0"),+v("p1"),+v("p2"),+v("p3")]});}',
    'function tick(){fetch("/state").then(function(r){return r.json();}).then(function(s){',
    'document.getElementById("page").textContent=s.page;',
    'var pages=document.getElementById("pages");if(!pages.childNodes.length){s.pages.forEach(function(p){',
    'var b=document.createElement("button");b.textContent=p;b.onclick=function(){post("/page",{name:p});};pages.appendChild(b);});}',
    'if(s.png&&s.png!==lastPng){lastPng=s.png;document.getElementById("panel").src="/panel.png?t="+s.png;',
    'document.getElementById("png").textContent=new Date(s.png).toLocaleTimeString();}',
    'var l=document.getElementById("log");var bottom=l.scrollTop+l.clientHeight>=l.scrollHeight-4;',
    'l.textContent=s.log.join("\\n");if(bottom)l.scrollTop=l.scrollHeight;',
    '}).catch(function(){}).then(function(){setTimeout(tick,300);});}',
    'tick();',
    '</script></body></html>'
].join('\n');

var server = http.createServer(function (req, res) {
    var u = new URL(req.url, 'http://127.0.0.1');
    if (req.method === 'GET' && u.pathname === '/') {
        res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
        return res.end(PAGE_HTML);
    }
    if (req.method === 'GET' && u.pathname === '/panel.png') {
        return fs.readFile(PNG_FILE, function (err, data) {
            if (err) { res.writeHead(404); return res.end(); }
            res.writeHead(200, { 'Content-Type': 'image/png', 'Cache-Control': 'no-store' });
            res.end(data);
        });
    }
    if (req.method === 'GET' && u.pathname === '/state') {
        var png = 0;
        try { png = fs.statSync(PNG_FILE).mtimeMs; } catch (e) { png = 0; }
        res.writeHead(200, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
        return res.end(JSON.stringify({ page: sm.state().page, pages: bc.PAGES, png: png, log: log }));
    }
    if (req.method === 'POST') {
        return readBody(req, function (body) {
            if (!body) { res.writeHead(400); return res.end(); }
            if (u.pathname === '/press') {
                var mode = body.mode === 'b' || body.mode === 'both' ? body.mode : 'a';
                press(mode, num(body.hold, 150), num(body.delay, 0));
            } else if (u.pathname === '/page') {
                sm.selectPage(String(body.name), Date.now());
            } else if (u.pathname === '/data') {
                delete body.page;
                sm.updateData(body, Date.now());
                addLog('data ' + JSON.stringify(body));
            } else {
                res.writeHead(404);
                return res.end();
            }
            res.writeHead(204);
            res.end();
        });
    }
    res.writeHead(404);
    res.end();
});

server.listen(PORT, '127.0.0.1', function () {
    console.log('panel_live: http://127.0.0.1:' + PORT + '/  writing ' + BC_FILE + ', showing ' + PNG_FILE);
});
