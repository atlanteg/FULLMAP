// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';
// The MGU hardware identity is shared with stock cluster-render. Keep it
// verified and require an explicit migration, never two concurrent engines.
var fs=require('fs'),path=require('path'),cp=require('child_process');
var legacyPaths=[
 '/var/opt/waze-on-cluster/current','/var/opt/cluster-render/current',
 '/var/opt/public/oap/oap_12201/data/apps/robertn_waze_cluster.json',
 '/etc/systemd/system/waze-on-cluster.service','/etc/systemd/system/cluster-render.service'
];
function check(io,runtime){
 io=io||fs;
 legacyPaths.forEach(function(p){if(runtime&&p.indexOf('/var/opt/public/oap/')===0)return;try{io.lstatSync(p);}catch(e){if(e.code==='ENOENT')return;throw Error('FULLMAP cannot inspect legacy component '+p+': '+e.code);}throw Error('FULLMAP: remove legacy Maps/AuraMap through its installer before migration ('+p+')');});
 io.readdirSync('/proc').filter(function(n){return /^\d+$/.test(n);}).forEach(function(n){
  var args;try{args=io.readFileSync('/proc/'+n+'/cmdline','utf8').split('\0');}catch(e){if(['ENOENT','ESRCH','EACCES'].indexOf(e.code)>=0)return;throw e;}
  var name=path.basename(args[0]||'');
  if(['waze-on-cluster','cluster-render','cluster-render-idrive7','cluster-render-idrive8'].indexOf(name)>=0||args.some(function(a){return /^\/var\/opt\/(?:waze-on-cluster|cluster-render)\//.test(a);}))throw Error('FULLMAP: legacy engine is still running (PID '+n+'); finish its removal first');
 });
 return {ok:true,product:'FULLMAP',legacyEngineAbsent:true};
}
module.exports={check:check,legacyPaths:legacyPaths};
if(require.main===module){
 try{
  var mode=process.argv[2];if(['activate-map','activate-renderer','runtime-map','runtime-renderer'].indexOf(mode)<0)throw Error('Unknown FULLMAP guard mode');
  check(null,mode.indexOf('runtime-')===0);
  if(mode==='activate-map'){
   var r=cp.spawnSync(process.execPath,[path.join(__dirname,'patchd.js'),'activate'],{stdio:'inherit'});
   if(r.error)throw r.error;process.exitCode=r.status===null?1:r.status;
  }else console.log(JSON.stringify({status:'FULLMAP namespace and exclusive renderer verified'}));
 }catch(e){console.error(e.message);process.exitCode=1;}
}
