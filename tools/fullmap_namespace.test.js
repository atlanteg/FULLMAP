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

const oldRoot='/var/opt/waze-on-cluster',current=oldRoot+'/current',settings=oldRoot+'/map.state.conf';
const deployState='/var/opt/mgu-deploy/state.json',backup=oldRoot+'/fullmap-legacy-link-case/current';
const oldApp='robertn_waze_cluster',oap='/var/opt/public/oap';
const managerData=oap+'/oap_12201/data',entry=managerData+'/apps/'+oldApp+'.json';
const customApps=managerData+'/custom_apps.json',home=oap+'/oap_12223';
const preinstalled='/usr/lib/oap-mainapp/preinstalled_apps';
const bootId='11111111-1111-4111-8111-111111111111',priorBootId='22222222-2222-4222-8222-222222222222';
const missing=()=>Object.assign(Error('missing'),{code:'ENOENT'});
function migration(options={}){
 const target=options.target||'versions/0.18.5';
 const dir={isDirectory:()=>true,uid:0,mode:0o755};
 const file={isFile:()=>true,uid:0,mode:0o644,size:300};
 const link={isSymbolicLink:()=>true,uid:0,dev:1,ino:2};
 const data=new Map([[oldRoot,dir],[oldRoot+'/versions',dir],[deployState,file],[settings,file]]);
 if(!options.clean)data.set(current,link);
 if(options.installed)data.set(oldRoot+'/'+target,dir);
 if(options.entry)data.set(entry,Object.assign({},file,{uid:12201,mode:0o650}));
 if(options.home)data.set(home,dir);
 if(options.installing)data.set(entry+'.tmp',file);
 if(options.custom)data.set(customApps,file);
 if(options.preinstalled)data.set(preinstalled,dir);
 let moves=0,calls=0;
 const io=Object.assign(fixture(null,options.process),{
  lstatSync(p){if(data.has(p))return data.get(p);throw missing();},
  readFileSync(p){
   if(p===deployState)return JSON.stringify({
    tools:options.registered?{'waze-on-cluster':{version:'0.18.5'}}:{},
    apps:options.appRegistered?{[oldApp]:{uid:12223,version:'0.11.0'}}:{},
    held:options.held?{[oldApp]:{version:'0.11.0'}}:{},
    pending_reboot:options.pending?[{id:'waze-on-cluster',boot:options.pending}]:[]
   });
   if(p==='/proc/sys/kernel/random/boot_id')return bootId+'\n';
   if(p===entry)return options.corrupt?'{':JSON.stringify({userId:options.invalidUid?'../12':12223});
   if(p===customApps)return JSON.stringify({[oldApp]:{}});
   return fixture(null,options.process).readFileSync(p);
  },
  readdirSync(p){return p===preinstalled?[oldApp+'@0.11.0.tgz']:fixture().readdirSync(p);},
  readlinkSync(p){assert.equal(data.get(p),link);return target;},
  realpathSync(p){return p;},
  mkdtempSync(prefix){assert.equal(prefix,oldRoot+'/fullmap-legacy-link-');return backup.slice(0,-'/current'.length);},
  renameSync(from,to){assert.equal(data.get(from),link);assert(!data.has(to));data.delete(from);data.set(to,link);moves++;}
 });
 const runner={spawnSync(command,args){
  assert.equal(command,'systemctl');
  assert.deepStrictEqual(args.slice(options.entry?-2:-1),
    options.entry?['waze-on-cluster*','fullmap-render*']:['waze-on-cluster*']);
  return {status:options.systemdFailure?1:0,stdout:options.service&&args[0]==='list-units'?'● waze-on-cluster.service loaded active running\n':''};
 }};
 const activate=()=>{calls++;assert(!data.has(current));return options.activationFailed?1:0;};
 return {io,runner,activate,data,count:()=>[moves,calls]};
}
for(const options of [{},{clean:true},{activationFailed:true}]){
 const m=migration(options);
 assert.equal(guard.activateMap(m.io,m.runner,m.activate),options.activationFailed?1:0);
 assert.deepStrictEqual(m.count(),[options.activationFailed?2:options.clean?0:1,1]);
 assert.equal(m.data.has(current),!!options.activationFailed);
 assert.equal(m.data.has(backup),!options.clean&&!options.activationFailed);
 assert(m.data.has(settings));
}
for(const options of [{installed:true},{registered:true},{service:true},{systemdFailure:true},
 {target:'/var/opt/unrelated/current'},{process:'node\0/var/opt/waze-on-cluster/current/patchd.js\0'}]){
 const m=migration(options);
 assert.throws(()=>guard.activateMap(m.io,m.runner,m.activate),/legacy|unknown/i);
 assert.deepStrictEqual(m.count(),[0,0]);
 assert(m.data.has(current));
 assert(m.data.has(settings));
}

// The exact old ID can survive in MainApp even when neither its code nor
// engine exists. Store can now proceed without editing the app registry.
for(const clean of [true,false]){
 const m=migration({clean,entry:true});
 const record=m.data.get(entry);
 assert.equal(guard.activateMap(m.io,m.runner,m.activate),0);
 assert.deepStrictEqual(m.count(),[clean?0:1,1]);
 assert.strictEqual(m.data.get(entry),record);
 assert(m.data.has(settings));
}
const failed=migration({entry:true,activationFailed:true});
assert.equal(guard.activateMap(failed.io,failed.runner,failed.activate),1);
assert.deepStrictEqual(failed.count(),[2,1]);
assert(failed.data.has(entry)&&failed.data.has(current)&&!failed.data.has(backup));
const rebooted=migration({clean:true,entry:true,pending:priorBootId});
assert.equal(guard.activateMap(rebooted.io,rebooted.runner,rebooted.activate),0);
assert.deepStrictEqual(rebooted.count(),[0,1]);

for(const [options,reason] of [
 [{home:true},/legacy app has files/],
 [{installing:true},/legacy app has files/],
 [{preinstalled:true},/legacy app package/],
 [{custom:true},/MainApp still lists/],
 [{appRegistered:true},/Store still records the legacy app/],
 [{held:true},/Store still records the legacy app/],
 [{pending:bootId},/pending change/],
 [{pending:'unknown'},/pending change/],
 [{registered:true},/legacy engine/],
 [{service:true},/legacy service/],
 [{systemdFailure:true},/systemd could not verify/],
 [{invalidUid:true},/legacy app user/],
 [{corrupt:true},SyntaxError],
 [{process:'node\0'+home+'/source/index.js\0'},/legacy Maps on Cluster app is still running/],
 [{process:'node\0/var/opt/waze-on-cluster/current/patchd.js\0'},/legacy engine is still running/]
]){
 const m=migration(Object.assign({clean:true,entry:true},options));
 assert.throws(()=>guard.activateMap(m.io,m.runner,m.activate),reason);
 assert.deepStrictEqual(m.count(),[0,0]);
 assert(m.data.has(entry)&&m.data.has(settings));
}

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
assert.equal(map.requires['cluster-render'],'0.11.1');assert(!map.requires['fullmap-render']);
const conf=fs.readFileSync(path.join(base,'native/fullmap-map/fullmap-map.conf'),'utf8');assert(/^render_socket = \/dev\/shm\/cluster-render\/render.sock$/m.test(conf));assert(/^map_updates = 1$/m.test(conf));
console.log('FULLMAP private map/app IDs/UUIDs, legacy-map guards and single shared official renderer: PASS');
