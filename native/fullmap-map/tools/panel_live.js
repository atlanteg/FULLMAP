// SPDX-License-Identifier: GPL-3.0-or-later
/* A live bench for the on-board computer pages, beside panel_live_bench --watch.
 *
 * It runs bc_feed.js's own state machine (required as a module, so no
 * SOME/IP is touched), presses the BC button on either steering-column
 * channel with the timings asked for, and writes the shared file the way
 * bc_feed.js does (formatSharedFile). panel_live_bench --watch draws the panel
 * from that file into panel.png, which the page here shows.
 *
 * The page stacks, over the panel's 1920x720 pixels, whichever of these files
 * DIR holds: panel.png (the bench's panel with its stand-in map), panel-pods.png (the
 * image layers alone: the BC card and the glass pods), the map contour
 * panel-contour-EDGE.png (tools/panel_mask_preview.py) and the layer rects
 * from panel-layers.json. The pointer's position is shown in panel pixels and
 * inside the layer under it.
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
var EDGES = ['fullscreen', 'extended', 'soft', 'aura', 'aura-soft'];
/* the files the page may fetch, by name, from OUT_DIR */
var FILES = ['panel.png', 'panel-pods.png', 'panel-layers.json'].concat(
    EDGES.map(function (e) { return 'panel-contour-' + e + '.png'; }));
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
    '#wrap{max-width:1920px;margin:0 auto}#view{position:relative;width:100%}',
    'canvas{width:100%;display:block;border:1px solid #333;background:#000;cursor:crosshair}',
    '#at{font:13px ui-monospace,monospace;color:#fc6;min-height:18px;margin-top:4px}',
    '.grid{display:grid;grid-template-columns:repeat(2,auto auto);gap:6px 8px;align-items:center;justify-content:start}',
    '.grid label{text-align:right;color:#aaa}.grid .head{grid-column:1/-1;color:#6cf;margin-top:4px}',
    '.grid input{width:72px;text-align:right}.grid button{grid-column:1/-1;justify-self:start}',
    'fieldset{border:1px solid #333;margin:8px 0;min-width:0}',
    '.cols{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:8px;align-items:stretch}.cols fieldset{margin:0}',
    'input{width:64px;background:#222;color:#ddd;border:1px solid #444}',
    'input[type=range]{width:90px;vertical-align:middle}',
    'button{background:#2a4d7a;color:#fff;border:0;padding:6px 10px;margin:2px;cursor:pointer}',
    'button.on{outline:2px solid #6cf}.missing{color:#666}',
    '#legend{margin:6px 0 0;color:#bbb}#legend i{display:inline-block;width:22px;height:0;vertical-align:middle;margin:0 6px 0 14px}',
    'pre{background:#000;padding:8px;height:260px;overflow:auto;font-size:12px}',
    '#page{font-size:18px;color:#6cf}</style></head><body>',
    '<div id="wrap"><div>Page: <span id="page">?</span> &nbsp; Panel drawn: <span id="png">not yet</span></div>',
    '<div id="view"><canvas id="cv" width="1920" height="720"></canvas>',
    '<div id="at">Move the pointer over the panel</div></div>',
    '<fieldset><legend>Layers</legend><span id="layers"></span><br>',
    'Contour: <span id="edges"></span>',
    '<div id="legend"><i style="border-top:2px solid #00e6ff;margin-left:0"></i>map gone (alpha 0.03): the outer edge',
    '<i style="border-top:2px solid #f0f"></i>map half visible (alpha 0.5)',
    '<i style="border-top:2px dashed #fc3"></i>BC layer',
    '<i style="border-top:2px dashed #8f8"></i>other layers',
    '<i style="border-top:1px solid #fc6"></i>pointer</div></fieldset>',
    '<div class="cols">',
    '<fieldset><legend>BC button</legend><div class="grid">',
    '<label for="hold">Hold, ms</label><input id="hold" value="150"><span></span><span></span>',
    '<label for="delay">Channel B delay, ms</label><input id="delay" value="100"><span></span><span></span>',
    '</div><div style="margin-top:8px">',
    '<button onclick="press(\'a\')">BC: channel A</button>',
    '<button onclick="press(\'b\')">BC: channel B</button>',
    '<button onclick="press(\'both\')">BC: both channels</button></div></fieldset>',
    '<fieldset><legend>Select page</legend><span id="pages"></span></fieldset>',
    '<fieldset><legend>Data</legend><div class="grid">',
    '<div class="head">Trip</div>',
    '<label for="trip">Distance, km</label><input id="trip" value="137.0">',
    '<label for="min">Drive time, min</label><input id="min" value="562">',
    '<label for="odo">ODO, km</label><input id="odo" value="48210"><span></span><span></span>',
    '<label for="fuel">Avg. fuel, L/100 km</label><input id="fuel" value="12.7">',
    '<label for="range">Range, km</label><input id="range" value="372">',
    '<div class="head">Tyres, kPa</div>',
    '<label for="p0">FL</label><input id="p0" value="240"><label for="p1">FR</label><input id="p1" value="230">',
    '<label for="p2">RL</label><input id="p2" value="240"><label for="p3">RR</label><input id="p3" value="240">',
    '<button onclick="sendData()">Apply</button></div></fieldset>',
    '</div><pre id="log"></pre></div>',
    '<script>',
    /* name, file, default opacity in % */
    'var LAYERS=[{id:"panel",label:"Bench panel",file:"panel.png",op:100},',
    '{id:"pods",label:"BC card and pods",file:"panel-pods.png",op:100},',
    '{id:"contour",label:"Map contour",file:null,op:100},',
    '{id:"rects",label:"Layer rects",file:"panel-layers.json",op:100}];',
    'var EDGES=' + JSON.stringify(EDGES) + ',edge="extended",imgs={},rects=[],seen={},stamps={},pointer=null;',
    'var cv=document.getElementById("cv"),cx=cv.getContext("2d");',
    'function post(p,body){return fetch(p,{method:"POST",body:JSON.stringify(body||{})});}',
    'function v(id){return document.getElementById(id).value;}',
    'function press(mode){post("/press",{mode:mode,hold:+v("hold"),delay:+v("delay")});}',
    'function sendData(){post("/data",{trip_km_x10:Math.round(+v("trip")*10),odometer_km:+v("odo"),drive_min:+v("min"),',
    'fuel_x10:Math.round(+v("fuel")*10),range_km:+v("range"),tpms_p:[+v("p0"),+v("p1"),+v("p2"),+v("p3")]});}',
    'function fileOf(l){return l.id==="contour"?"panel-contour-"+edge+".png":l.file;}',
    'function op(id){var e=document.getElementById("op-"+id);return e&&document.getElementById("on-"+id).checked?+e.value/100:0;}',
    'function buildLayers(){var box=document.getElementById("layers");LAYERS.forEach(function(l){',
    'var s=document.createElement("span");s.id="row-"+l.id;s.innerHTML=\'<label><input type="checkbox" id="on-\'+l.id+\'" checked> \'+l.label+',
    '\'</label> <input type="range" min="0" max="100" id="op-\'+l.id+\'" value="\'+l.op+\'"> &nbsp; \';',
    'box.appendChild(s);});box.addEventListener("input",draw);',
    'var eb=document.getElementById("edges");EDGES.forEach(function(e){var b=document.createElement("button");',
    'b.textContent=e;b.id="edge-"+e;b.onclick=function(){edge=e;showEdges();reload("contour");};eb.appendChild(b);});showEdges();}',
    'function showEdges(){EDGES.forEach(function(e){var b=document.getElementById("edge-"+e);',
    'b.className=(e===edge?"on":"")+(stamps["panel-contour-"+e+".png"]?"":" missing");});}',
    'function reload(id){var l=LAYERS.filter(function(x){return x.id===id;})[0],f=fileOf(l),t=stamps[f];',
    'if(!t){delete imgs[id];if(id==="rects")rects=[];draw();return;}',
    'if(id==="rects"){fetch("/file/"+f+"?t="+t).then(function(r){return r.json();}).then(function(j){rects=j.layers||[];draw();});return;}',
    'var im=new Image();im.onload=function(){imgs[id]=im;draw();};im.src="/file/"+f+"?t="+t;}',
    'function draw(){cx.clearRect(0,0,1920,720);',
    '["panel","pods","contour"].forEach(function(id){var a=op(id);if(imgs[id]&&a>0){cx.globalAlpha=a;cx.drawImage(imgs[id],0,0,1920,720);}});',
    'var a=op("rects");cx.globalAlpha=a;if(a>0){cx.font="16px ui-monospace,monospace";cx.lineWidth=2;',
    'rects.forEach(function(r){if(!r.drawn)return;var bc=r.pod==="bc";cx.strokeStyle=bc?"#fc3":"#8f8";cx.fillStyle=cx.strokeStyle;',
    'cx.setLineDash([8,6]);cx.strokeRect(r.rect[0]+1,r.rect[1]+1,r.rect[2]-2,r.rect[3]-2);cx.setLineDash([]);',
    'cx.fillText((r.pod||r.kind)+" "+r.rect[0]+","+r.rect[1]+" "+r.rect[2]+"x"+r.rect[3],r.rect[0]+6,r.rect[1]+20);});}',
    'if(pointer){cx.globalAlpha=0.8;cx.strokeStyle="#fc6";cx.lineWidth=1;cx.beginPath();',
    'cx.moveTo(pointer.x+0.5,0);cx.lineTo(pointer.x+0.5,720);cx.moveTo(0,pointer.y+0.5);cx.lineTo(1920,pointer.y+0.5);cx.stroke();}',
    'cx.globalAlpha=1;}',
    'cv.addEventListener("mousemove",function(e){var b=cv.getBoundingClientRect();',
    'var x=Math.floor((e.clientX-b.left)*1920/b.width),y=Math.floor((e.clientY-b.top)*720/b.height);pointer={x:x,y:y};',
    'var t="panel "+x+","+y;rects.forEach(function(r){if(r.drawn&&x>=r.rect[0]&&y>=r.rect[1]&&x<r.rect[0]+r.rect[2]&&y<r.rect[1]+r.rect[3])',
    't+="   in "+(r.pod||r.kind)+" "+(x-r.rect[0])+","+(y-r.rect[1]);});document.getElementById("at").textContent=t;draw();});',
    'cv.addEventListener("mouseleave",function(){pointer=null;draw();});',
    'buildLayers();',
    'function tick(){fetch("/state").then(function(r){return r.json();}).then(function(s){',
    'document.getElementById("page").textContent=s.page;',
    'var pages=document.getElementById("pages");if(!pages.childNodes.length){s.pages.forEach(function(p){',
    'var b=document.createElement("button");b.textContent=p;b.onclick=function(){post("/page",{name:p});};pages.appendChild(b);});}',
    'var changed=false;Object.keys(s.files).forEach(function(f){if(stamps[f]!==s.files[f]){stamps[f]=s.files[f];changed=true;}});',
    'if(changed){showEdges();',
    'LAYERS.forEach(function(l){var f=fileOf(l);document.getElementById("row-"+l.id).className=stamps[f]?"":"missing";',
    'if(seen[f]!==stamps[f]){seen[f]=stamps[f];reload(l.id);}});}',
    'if(s.files["panel.png"])document.getElementById("png").textContent=new Date(s.files["panel.png"]).toLocaleTimeString();',
    'var l=document.getElementById("log");var bottom=l.scrollTop+l.clientHeight>=l.scrollHeight-4;',
    'l.textContent=s.log.join("\\n");if(bottom)l.scrollTop=l.scrollHeight;',
    '}).catch(function(){}).then(function(){setTimeout(tick,300);});}',
    'tick();',
    '</script></body></html>'
].join('\n');

function fileStamps() {
    var out = {};
    FILES.forEach(function (f) {
        try { out[f] = fs.statSync(path.join(OUT_DIR, f)).mtimeMs; } catch (e) { out[f] = 0; }
    });
    return out;
}

var server = http.createServer(function (req, res) {
    var u = new URL(req.url, 'http://127.0.0.1');
    if (req.method === 'GET' && u.pathname === '/') {
        res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
        return res.end(PAGE_HTML);
    }
    var name = u.pathname.indexOf('/file/') === 0 ? u.pathname.slice(6) : null;
    if (req.method === 'GET' && name !== null && FILES.indexOf(name) >= 0) {
        return fs.readFile(path.join(OUT_DIR, name), function (err, data) {
            if (err) { res.writeHead(404); return res.end(); }
            var type = /\.json$/.test(name) ? 'application/json' : 'image/png';
            res.writeHead(200, { 'Content-Type': type, 'Cache-Control': 'no-store' });
            res.end(data);
        });
    }
    if (req.method === 'GET' && u.pathname === '/state') {
        res.writeHead(200, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
        return res.end(JSON.stringify({ page: sm.state().page, pages: bc.PAGES, files: fileStamps(), log: log }));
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
