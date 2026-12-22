// SPDX-License-Identifier: GPL-3.0-or-later
// Run after both native target builds. Does not download or run target binaries.
'use strict';
const fs=require('fs'),path=require('path'),crypto=require('crypto'),cp=require('child_process');
const root=path.resolve(__dirname,'..');process.chdir(root);
const out=path.resolve(process.argv[2]||'release/out');fs.mkdirSync(out,{recursive:true});
const sha=(b)=>crypto.createHash('sha256').update(b).digest('hex');
const binary=fs.readFileSync('native/waze-on-cluster/build/target/waze-on-cluster');
if(binary.slice(0,6).toString('hex')!=='7f454c460201'||binary.readUInt16LE(18)!==62)throw Error('Not an x86-64 ELF');
const version=JSON.parse(fs.readFileSync('native/waze-on-cluster/component.json')).version;
const marker={schema:1,product:'FULLMAP',repo:'atlanteg/fullmap',version,languages:['ru','en'],nativeSHA256:sha(binary)};
fs.writeFileSync('native/waze-on-cluster/build/target/fullmap-build.json',JSON.stringify(marker,null,2)+'\n');
const {buildArtifact}=require('../release/tool_artifact.js');
const rows=[];
for(const id of ['cluster-render','waze-on-cluster']) {
 const dir='native/'+id,c=JSON.parse(fs.readFileSync(dir+'/component.json'));
 if(c.version!==version)throw Error('Inconsistent component versions');
 const file=buildArtifact(dir,out,{prebuilt:true});rows.push({c,file});
}
cp.execFileSync(process.execPath,['apps/robertn_waze_cluster/tools/build.js'],{stdio:'inherit'});
const dir='apps/robertn_waze_cluster';
const a=JSON.parse(fs.readFileSync(dir+'/mgu-app.json')),release=JSON.parse(fs.readFileSync(dir+'/release.json'));
if(a.version!==version)throw Error('App version differs');
const file=path.join(out,a.id+'@'+version+'.tgz');fs.copyFileSync(dir+'/'+a.id+'@'+version+'.src.tgz',file);
rows.push({c:Object.assign({id:a.id,kind:'app',version,title:'FULLMAP',description:'Fullscreen CarPlay / Android Auto maps with Russian and English cluster cards.',build:'unit'},release),file});
const catalog={schema:2,components:rows.map(({c,file})=>{
 const b=fs.readFileSync(file),r={};
 for(const k of ['id','kind','version','title','description','requires','uninstallable','mguHmi','mguProvides'])if(c[k]!==undefined)r[k]=c[k];
 if(c.kind==='app')r.build='unit';
 r.texts={ru:{title:c.id==='cluster-render'?'FULLMAP — рендерер приборки':'FULLMAP',description:'Полноэкранные карты и карточки на приборке. Русский и английский языки.'}};
 r.artifact={name:path.basename(file),size:b.length,sha256:sha(b),url:'https://github.com/atlanteg/fullmap/releases/download/v'+version+'/'+path.basename(file)};return r;
})};
require('../release/catalog.js').parse(JSON.stringify(catalog));
fs.writeFileSync(path.join(out,'catalog.json'),JSON.stringify(catalog,null,2)+'\n');
fs.writeFileSync(path.join(out,'SHA256SUMS.txt'),rows.map(({file})=>sha(fs.readFileSync(file))+'  '+path.basename(file)).concat(sha(fs.readFileSync(path.join(out,'catalog.json')))+'  catalog.json').join('\n')+'\n');
console.log(JSON.stringify(catalog,null,2));
