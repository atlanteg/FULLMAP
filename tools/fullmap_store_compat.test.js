// SPDX-License-Identifier: GPL-3.0-or-later
// Published catalog + unmodified official Store JS modules, no vehicle access.
// node tools/fullmap_store_compat.test.js <official-updater-js-dir> <catalog.json>
'use strict';
const assert = require('assert'),fs=require('fs'),path=require('path'),vm=require('vm');
const upstream=path.resolve(process.argv[2]),catalogFile=path.resolve(process.argv[3]);
const catalog=require(path.join(upstream,'catalog.js'));
const sources=require(path.join(upstream,'sources.js'));
const bytes=fs.readFileSync(catalogFile);
const parsed=catalog.parse(bytes.toString('utf8'));
assert.equal(parsed.components.length,3);
assert.deepStrictEqual(parsed.skipped||[],[]);
const ids=parsed.components.map(c=>c.id).sort();
assert.deepStrictEqual(ids,['cluster-render','robertn_waze_cluster','waze-on-cluster']);
const get=(id)=>parsed.components.find(c=>c.id===id);
const version=get('robertn_waze_cluster').version;
assert.equal(get('robertn_waze_cluster').requires['waze-on-cluster'],version);
assert.equal(get('waze-on-cluster').requires['cluster-render'],version);
assert.equal(get('robertn_waze_cluster').build,'unit');
const source=sources.checkStored({id:'fullmap',type:'github',repo:'atlanteg/FULLMAP',channel:'releases'});
const requested=[];
const reader=sources.reader(source,{
 githubApi:'https://api.github.com',version:'fullmap-compat-test',tokenFor:()=>'',
 net:{cached:(url,headers)=>{
  requested.push(url);assert(!headers.Authorization);
  assert.equal(url,'https://github.com/atlanteg/FULLMAP/releases/download/catalog/catalog.json');
  return Promise.resolve(bytes);
 },get:()=>{throw Error('unexpected download during listing');}}
});
(async()=>{
 const listing=await reader.catalog();
 assert.equal(listing.mode,'catalog');assert.equal(listing.channel,'releases');assert.equal(listing.public,true);
 assert.equal(listing.components.length,3);assert.equal(requested.length,1);
 const entries=parsed.components.map(entry=>({entry,source:'fullmap'}));
 assert(catalog.plan(entries,[]).every(r=>r.status==='available'));
 const installed=parsed.components.map(c=>({id:c.id,kind:c.kind,version:c.version}));
 assert(catalog.plan(entries,installed).every(r=>r.status==='installed'));
 // Hypothetical next version is a planner fixture only; it is never published.
 const next=version.split('.').map(Number);next[2]++;
 const future=JSON.parse(bytes.toString('utf8'));
 future.components.forEach(c=>{c.version=next.join('.');c.artifact.name=c.id+'@'+c.version+'.tgz';
  c.artifact.url='https://github.com/atlanteg/FULLMAP/releases/download/v'+c.version+'/'+c.artifact.name;
  Object.keys(c.requires).forEach(k=>{if(k!=='mgu-deploy')c.requires[k]=c.version;});});
 const futureEntries=catalog.parse(JSON.stringify(future)).components.map(entry=>({entry,source:'fullmap'}));
 const updates=catalog.plan(futureEntries,installed).filter(r=>r.status==='update');
 assert.deepStrictEqual(updates.map(r=>r.id).sort(),ids);
 assert(updates.every(r=>r.source==='fullmap'));
 if(process.argv[4]) {
  const ui=fs.readFileSync(path.resolve(process.argv[4]),'utf8');
  const start=ui.indexOf("case 'update-all': {");
  const end=ui.indexOf("case 'remove':",start);
  assert(start>=0&&end>start);
  const queued=[];
  const state={_connected:true,_st:{busy:null,components:updates.concat([
   {id:'another_app',source:'another_source',status:'update'},
   {id:'robertn_store',source:'builtin',status:'update'},
   {id:'already_current',status:'installed'},
   {id:'blocked_update',status:'update',blocked:'another origin'}
  ])},_install:id=>queued.push(id)};
  const run=vm.runInNewContext('(function(){switch("update-all"){'+ui.slice(start,end)+'}})',{
   APP_ID:'robertn_store',rowAction:row=>row.blocked?null:'install'
  });
  run.call(state);
  assert.deepStrictEqual(queued.slice().sort(),ids.concat(['another_app','robertn_store']).sort());
  assert.equal(queued[queued.length-1],'robertn_store');
  console.log('Official Store Update all handler: FULLMAP + other source updates queued together; Store last: PASS');
 }
 console.log('Official Store: public Releases reader, 3 components, dependencies, installed status and next-version updates: PASS');
})().catch(e=>{console.error(e);process.exitCode=1;});
