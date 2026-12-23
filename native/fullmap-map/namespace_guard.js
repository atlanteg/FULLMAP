// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';
// Replace only the legacy map engine. Keep the single shared official
// cluster-render backend and its other clients (for example TurnView).
var fs=require('fs'),path=require('path'),cp=require('child_process');
var oldRoot='/var/opt/waze-on-cluster',oldCurrent=oldRoot+'/current';
var legacyPaths=[
 oldCurrent,'/var/opt/fullmap-render/current',
 '/var/opt/public/oap/oap_12201/data/apps/robertn_waze_cluster.json',
 '/etc/systemd/system/waze-on-cluster.service','/etc/systemd/system/fullmap-render.service'
];
function check(io,runtime,inspectOrphan){
 io=io||fs;
 legacyPaths.forEach(function(p){
  if((runtime&&p.indexOf('/var/opt/public/oap/')===0)||(inspectOrphan&&p===oldCurrent))return;
  if(stat(io,p))throw Error('FULLMAP: remove legacy Maps/AuraMap through its installer before migration ('+p+')');
 });
 io.readdirSync('/proc').filter(function(n){return /^\d+$/.test(n);}).forEach(function(n){
  var args;try{args=io.readFileSync('/proc/'+n+'/cmdline','utf8').split('\0');}catch(e){if(['ENOENT','ESRCH','EACCES'].indexOf(e.code)>=0)return;throw e;}
  var name=path.basename(args[0]||'');
  if(['waze-on-cluster','fullmap-render','fullmap-render-idrive7','fullmap-render-idrive8'].indexOf(name)>=0||args.some(function(a){return /^\/var\/opt\/(?:waze-on-cluster|fullmap-render)\//.test(a);}))throw Error('FULLMAP: legacy engine is still running (PID '+n+'); finish its removal first');
 });
 return {ok:true,product:'FULLMAP',legacyEngineAbsent:true,sharedRenderer:true};
}

function stat(io,p){
 try{return io.lstatSync(p);}catch(e){
  if(e.code==='ENOENT')return null;
  throw Error('FULLMAP cannot inspect legacy component '+p+': '+e.code);
 }
}

function rootDir(io,p){
 var s=stat(io,p);
 if(!s||!s.isDirectory()||s.uid!==0||(s.mode&0o022)!==0||io.realpathSync(p)!==p)
  throw Error('FULLMAP: unverified migration directory '+p);
}

// Activation already runs inside the deploy transaction. Only a provably
// dangling current link can be quarantined here. Uninstalling an installed
// package is a separate deploy transaction.
function activateMap(io, runner, activate){
 var current=stat(io,oldCurrent);
 if(!current){check(io,false);return activate();}
 check(io,false,true);
 rootDir(io,oldRoot);
 if(!current.isSymbolicLink()||current.uid!==0)throw Error('FULLMAP: legacy current is not a deploy symlink');
 var target=io.readlinkSync(oldCurrent);
 if(!/^versions\/\d+\.\d+\.\d+$/.test(target))throw Error('FULLMAP: unknown legacy link target');
 if(stat(io,oldRoot+'/versions'))rootDir(io,oldRoot+'/versions');
 if(stat(io,oldRoot+'/'+target))throw Error('FULLMAP: legacy Maps/AuraMap is still installed; remove it through Store first');

 var stateFile='/var/opt/mgu-deploy/state.json',stateStat=stat(io,stateFile);
 if(!stateStat||!stateStat.isFile()||stateStat.uid!==0||(stateStat.mode&0o022)!==0||stateStat.size>2097152)
  throw Error('FULLMAP: cannot verify deploy state');
 var state=JSON.parse(io.readFileSync(stateFile,'utf8'));
 if(!state||!state.tools||typeof state.tools!=='object'||Array.isArray(state.tools)||
    Object.prototype.hasOwnProperty.call(state.tools,'waze-on-cluster'))
  throw Error('FULLMAP: deploy still records the legacy engine or its state is unknown');
 ['list-unit-files','list-units'].forEach(function(command){
  var flags=command==='list-units'?['--all','--no-legend']:['--no-legend'];
  var result=runner.spawnSync('systemctl',[command].concat(flags,['waze-on-cluster*']),{encoding:'utf8',timeout:6000,maxBuffer:65536});
  if(result.error||result.status!==0||/^\s*(?:●\s*)?waze-on-cluster[^\s]*\.(?:service|socket|timer)\s/m.test(String(result.stdout||'')))
   throw Error('FULLMAP: a legacy service remains or systemd could not verify its absence');
 });

 var verified=stat(io,oldCurrent);
 if(!verified||!verified.isSymbolicLink()||verified.uid!==0||verified.dev!==current.dev||verified.ino!==current.ino||
    io.readlinkSync(oldCurrent)!==target||stat(io,oldRoot+'/'+target))throw Error('FULLMAP: legacy link changed during verification');
 var backup=io.mkdtempSync(oldRoot+'/fullmap-legacy-link-')+'/current';
 io.renameSync(oldCurrent,backup);
 try{
  check(io,false);
  var status=activate();
  if(status===0)return status;
 }catch(error){
  restoreOrphan(io,backup);
  throw error;
 }
 restoreOrphan(io,backup);
 return status;
}

function restoreOrphan(io,backup){
 if(stat(io,oldCurrent))throw Error('FULLMAP: legacy link path changed; original saved at '+backup);
 io.renameSync(backup,oldCurrent);
}

module.exports={check:check,legacyPaths:legacyPaths,activateMap:activateMap};
if(require.main===module){
 try{
  var mode=process.argv[2];if(['activate-map','activate-renderer','runtime-map','runtime-renderer'].indexOf(mode)<0)throw Error('Unknown FULLMAP guard mode');
  if(mode==='activate-map'){
   process.exitCode=activateMap(fs,cp,function(){
    var r=cp.spawnSync(process.execPath,[path.join(__dirname,'patchd.js'),'activate'],{stdio:'inherit'});
    if(r.error)throw r.error;
    return r.status===null?1:r.status;
   });
  }else{
   check(null,mode.indexOf('runtime-')===0);
   console.log(JSON.stringify({status:'FULLMAP map namespace and shared renderer policy verified'}));
  }
 }catch(e){console.error(e.message);process.exitCode=1;}
}
