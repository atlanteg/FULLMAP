// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';
const assert=require('assert'),fs=require('fs'),path=require('path');
const base=path.resolve(__dirname,'..');
const guard=require('../native/fullmap-map/namespace_guard.js');
assert.equal(guard.check(fixture(null,'/usr/bin/cluster-render\0')).sharedRenderer,true);
function fixture(exists,args){return {lstatSync(p){if(p===exists)return {};throw Object.assign(Error('missing'),{code:'ENOENT'});},readdirSync(){return ['12','13'];},readFileSync(p){return args&&p.includes('/12/')?args:'/var/opt/fullmap-map/current/fullmap-map\0';}};}
assert(guard.check(fixture()).ok);
for(const p of guard.legacyPaths)assert.throws(()=>guard.check(fixture(p)),/legacy/);
for(const p of ['/usr/bin/fullmap-render\0','/var/opt/fullmap-render/versions/1.0.0/fullmap-render-idrive7\0','node\0/var/opt/waze-on-cluster/current/patchd.js\0'])assert.throws(()=>guard.check(fixture(null,p)),/legacy engine/);
const restricted=fixture();const originalStat=restricted.lstatSync;restricted.lstatSync=function(p){if(p.indexOf('/var/opt/public/oap/')===0)throw Object.assign(Error('private app registry'),{code:'EACCES'});return originalStat(p);};assert(guard.check(restricted,true).ok);assert.throws(()=>guard.check(restricted,false),/EACCES/);
const app=JSON.parse(fs.readFileSync(path.join(base,'apps/atlanteg_fullmap/mgu-app.json')));
assert.equal(app.id,'atlanteg_fullmap');
const ui=JSON.parse(fs.readFileSync(path.join(base,'apps/atlanteg_fullmap/package/rhmiData/application.json'))).application;
assert.equal(ui.name,app.id);assert.notEqual(ui.uuid,'4cf1bcda-5c71-473a-b104-9819ff081a93');
for(const id of ['fullmap-map']){
 const p=path.join(base,'native',id),c=JSON.parse(fs.readFileSync(path.join(p,'component.json')));
 assert.equal(c.id,id);assert(c.activate.includes('namespace_guard.js'));
 for(const u of c.units){assert(u.name.startsWith(id));const text=fs.readFileSync(path.join(p,u.from),'utf8');assert(!text.includes('/var/opt/waze-on-cluster/')&&!text.includes('/dev/shm/cluster-render/'));}
 const text=fs.readFileSync(path.join(p,'systemd',id+'.service'),'utf8');assert(text.includes('ExecStartPre=/usr/bin/node /var/opt/'+id+'/current/namespace_guard.js'));
}
const map=JSON.parse(fs.readFileSync(path.join(base,'native/fullmap-map/component.json')));
assert.equal(map.requires['cluster-render'],'0.11.0');assert(!map.requires['fullmap-render']);
const conf=fs.readFileSync(path.join(base,'native/fullmap-map/fullmap-map.conf'),'utf8');assert(/^render_socket = \/dev\/shm\/cluster-render\/render.sock$/m.test(conf));assert(/^map_updates = 1$/m.test(conf));
console.log('FULLMAP private map/app IDs/UUIDs, legacy-map guards and single shared official renderer: PASS');
