// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';
// Replace only the legacy map engine. Keep the single shared official
// cluster-render backend and its other clients (for example TurnView).
var fs=require('fs'),path=require('path'),cp=require('child_process');
var oldRoot='/var/opt/waze-on-cluster',oldCurrent=oldRoot+'/current';
var oldApp='robertn_waze_cluster',oap='/var/opt/public/oap',managerUid=12201;
var managerData=oap+'/oap_'+managerUid+'/data',oldEntry=managerData+'/apps/'+oldApp+'.json';
var oldEngine='waze-on-cluster',oldRenderer='fullmap-render';
var legacyPaths=[
 oldCurrent,'/var/opt/fullmap-render/current',
 oldEntry,
 '/etc/systemd/system/waze-on-cluster.service','/etc/systemd/system/fullmap-render.service'
];
function check(io,runtime,verifiedLink,verifiedEntry){
 io=io||fs;
 legacyPaths.forEach(function(p){
  if((runtime||verifiedEntry)&&p===oldEntry)return;
  if(verifiedLink&&p===oldCurrent)return;
  if(stat(io,p))throw Error('FULLMAP: remove legacy Maps/AuraMap through its installer before migration ('+p+')');
 });
 io.readdirSync('/proc').filter(function(n){return /^\d+$/.test(n);}).forEach(function(n){
  var args;try{args=io.readFileSync('/proc/'+n+'/cmdline','utf8').split('\0');}catch(e){if(['ENOENT','ESRCH','EACCES'].indexOf(e.code)>=0)return;throw e;}
  var name=path.basename(args[0]||'');
  if([oldEngine,oldRenderer,'fullmap-render-idrive7','fullmap-render-idrive8'].indexOf(name)>=0||args.some(function(a){return /^\/var\/opt\/(?:waze-on-cluster|fullmap-render)\//.test(a);}))throw Error('FULLMAP: legacy engine is still running (PID '+n+'); finish its removal first');
  if(verifiedEntry&&args.some(function(a){return a.indexOf(verifiedEntry+'/')===0;}))
   throw Error('FULLMAP: legacy Maps on Cluster app is still running (PID '+n+')');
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

function hasRecord(records,id){
 return Object.prototype.hasOwnProperty.call(records,id);
}

function isRecord(value){
 return value&&typeof value==='object'&&!Array.isArray(value);
}

function legacyAppError(reason){
 return Error('FULLMAP: '+reason+'. Remove legacy Maps on Cluster (Карты на приборах) and waze-on-cluster if listed in Store, then retry.');
}

function verifyDeployState(io,entry){
 var stateFile='/var/opt/mgu-deploy/state.json',stateStat=stat(io,stateFile);
 if(!stateStat||!stateStat.isFile()||stateStat.uid!==0||(stateStat.mode&0o022)!==0||stateStat.size>2097152)
  throw Error('FULLMAP: cannot verify deploy state');
 var state=JSON.parse(io.readFileSync(stateFile,'utf8'));
 if(!isRecord(state)||!isRecord(state.tools))throw Error('FULLMAP: cannot verify deploy state');
 if(hasRecord(state.tools,oldEngine)||hasRecord(state.tools,oldRenderer))
  throw legacyAppError('Store still records the legacy engine');
 if(!entry)return;

 var held=hasRecord(state,'held')?state.held:{};
 var pending=hasRecord(state,'pending_reboot')?state.pending_reboot:[];
 if(!isRecord(state.apps)||!isRecord(held)||!Array.isArray(pending)||
    pending.some(function(p){return !isRecord(p);}))
  throw legacyAppError('Cannot verify the legacy app in deploy state');
 if(hasRecord(state.apps,oldApp)||hasRecord(held,oldApp))
  throw legacyAppError('Store still records the legacy app');
 var legacyPending=pending.filter(function(p){return [oldApp,oldEngine,oldRenderer].indexOf(p.id)>=0;});
 if(legacyPending.length){
  var bootId=io.readFileSync('/proc/sys/kernel/random/boot_id','utf8').trim();
  var validId=/^[\da-f]{8}(?:-[\da-f]{4}){3}-[\da-f]{12}$/i;
  if(!validId.test(bootId)||legacyPending.some(function(p){
   return typeof p.boot!=='string'||!validId.test(p.boot)||p.boot.toLowerCase()===bootId.toLowerCase();
  }))
   throw legacyAppError('Store still records a pending change to the legacy maps');
 }
}

function verifyNoUnits(runner,entry){
 ['list-unit-files','list-units'].forEach(function(command){
  var flags=command==='list-units'?['--all','--no-legend']:['--no-legend'];
  var patterns=entry?[oldEngine+'*',oldRenderer+'*']:[oldEngine+'*'];
  var result=runner.spawnSync('systemctl',[command].concat(flags,patterns),{encoding:'utf8',timeout:6000,maxBuffer:65536});
  if(result.error||result.status!==0||/^\s*(?:●\s*)?(?:waze-on-cluster|fullmap-render)[^\s]*\.(?:service|socket|timer)\s/m.test(String(result.stdout||'')))
   throw Error('FULLMAP: a legacy service remains or systemd could not verify its absence');
 });
}

// MainApp's registry can retain an entry after its app and packages are gone.
// Leave the entry to MainApp, and only tolerate it when the UID has no home,
// no install is staged, and no package can be restored from preinstalled.
function verifyRegistration(io,entry){
 if(!entry.isFile()||[0,managerUid].indexOf(entry.uid)<0||(entry.mode&0o022)!==0||
    entry.size>65536||io.realpathSync(oldEntry)!==oldEntry)
  throw legacyAppError('Cannot verify the legacy app registration');
 var record=JSON.parse(io.readFileSync(oldEntry,'utf8'));
 if(!isRecord(record)||!Number.isSafeInteger(record.userId)||record.userId<=managerUid)
  throw legacyAppError('Cannot verify the legacy app user');
 var home=oap+'/oap_'+record.userId;
 if(stat(io,home)||stat(io,oldEntry+'.tmp'))throw legacyAppError('The legacy app has files on this MGU');

 var custom=managerData+'/custom_apps.json',customStat=stat(io,custom);
 if(customStat){
  if(!customStat.isFile()||customStat.size>2097152||io.realpathSync(custom)!==custom)
   throw legacyAppError('Cannot verify the MainApp registration list');
  var apps=JSON.parse(io.readFileSync(custom,'utf8'));
  if(!isRecord(apps)||hasRecord(apps,oldApp))throw legacyAppError('MainApp still lists the legacy app');
 }

 var packages='/usr/lib/oap-mainapp/preinstalled_apps',packageDir=stat(io,packages);
 if(packageDir&&(!packageDir.isDirectory()||io.readdirSync(packages).some(function(name){
  return name.indexOf(oldApp)===0&&/^[@-]\d+\.\d+\.\d+.*\.tgz$/.test(name.slice(oldApp.length));
 })))throw legacyAppError('A legacy app package is still present');
 return home;
}

// Activation already runs inside the deploy transaction. An installed legacy
// app has to be uninstalled in its own transaction through Store.
function activateMap(io, runner, activate){
 var current=stat(io,oldCurrent),entry=stat(io,oldEntry),home=null;
 if(current||entry){
  verifyDeployState(io,entry);
  verifyNoUnits(runner,entry);
  if(entry)home=verifyRegistration(io,entry);
 }
 check(io,false,!!current,home);
 if(!current)return activate();

 rootDir(io,oldRoot);
 if(!current.isSymbolicLink()||current.uid!==0)throw Error('FULLMAP: legacy current is not a deploy symlink');
 var target=io.readlinkSync(oldCurrent);
 if(!/^versions\/\d+\.\d+\.\d+$/.test(target))throw Error('FULLMAP: unknown legacy link target');
 if(stat(io,oldRoot+'/versions'))rootDir(io,oldRoot+'/versions');
 if(stat(io,oldRoot+'/'+target))throw Error('FULLMAP: legacy Maps/AuraMap is still installed; remove it through Store first');

 var verified=stat(io,oldCurrent);
 if(!verified||!verified.isSymbolicLink()||verified.uid!==0||verified.dev!==current.dev||verified.ino!==current.ino||
    io.readlinkSync(oldCurrent)!==target||stat(io,oldRoot+'/'+target))throw Error('FULLMAP: legacy link changed during verification');
 var backup=io.mkdtempSync(oldRoot+'/fullmap-legacy-link-')+'/current';
 io.renameSync(oldCurrent,backup);
 try{
  if(entry){
   entry=stat(io,oldEntry);
   home=entry?verifyRegistration(io,entry):null;
  }
  check(io,false,false,home);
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
