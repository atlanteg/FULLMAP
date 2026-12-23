// SPDX-License-Identifier: GPL-3.0-or-later
// Run after the native map target build. Does not download or run target binaries.
'use strict';
const fs=require('fs'),path=require('path'),crypto=require('crypto'),cp=require('child_process');
const root=path.resolve(__dirname,'..');process.chdir(root);
const out=path.resolve(process.argv[2]||'release/out');fs.mkdirSync(out,{recursive:true});
const sha=(b)=>crypto.createHash('sha256').update(b).digest('hex');
const elf=(file)=>{const b=fs.readFileSync(file);if(b.length<64||b.slice(0,6).toString('hex')!=='7f454c460201'||b.readUInt16LE(18)!==62)throw Error('Not an x86-64 ELF: '+file);return b;};
const binary=elf('native/fullmap-map/build/target/fullmap-map');
elf('native/fullmap-map/build/target/libwocpatch.so');
const version=JSON.parse(fs.readFileSync('native/fullmap-map/component.json')).version;
const {NATIVE_LANGUAGES}=require('../apps/atlanteg_fullmap/src/i18n.js');
const marker={schema:1,product:'FULLMAP',repo:'atlanteg/fullmap',version,languages:[...NATIVE_LANGUAGES],nativeSHA256:sha(binary)};
fs.writeFileSync('native/fullmap-map/build/target/fullmap-build.json',JSON.stringify(marker,null,2)+'\n');
const {buildArtifact}=require('../release/tool_artifact.js');
const rows=[];
for(const id of ['fullmap-map']) {
 const dir='native/'+id,c=JSON.parse(fs.readFileSync(dir+'/component.json'));
 if(c.id!==id||c.kind!=='tool'||c.version!==version)throw Error('Inconsistent tool identity/version: '+id);
 if(c.requires['cluster-render']!=='0.11.0')throw Error('Renderer dependency differs');
 if(!c.activate||c.activate.indexOf('namespace_guard.js')<0)throw Error('Missing namespace guard: '+id);
 const file=buildArtifact(dir,out,{prebuilt:true});rows.push({c,file});
}
cp.execFileSync(process.execPath,['apps/atlanteg_fullmap/tools/build.js'],{stdio:'inherit'});
const dir='apps/atlanteg_fullmap';
const a=JSON.parse(fs.readFileSync(dir+'/mgu-app.json')),release=JSON.parse(fs.readFileSync(dir+'/release.json'));
if(a.id!=='atlanteg_fullmap'||a.version!==version||release.requires['fullmap-map']!==version)throw Error('App identity/version/dependency differs');
const file=path.join(out,a.id+'@'+version+'.tgz');fs.copyFileSync(dir+'/'+a.id+'@'+version+'.src.tgz',file);
const iconName='atlanteg_fullmap.png';
const iconPath=path.join(dir,'package/rhmiData/variantGroups/Common/images/fullmap-eyes.png');
const iconBytes=fs.readFileSync(iconPath);
fs.writeFileSync(path.join(out,iconName),iconBytes);
rows.push({c:Object.assign({id:a.id,kind:'app',version,title:'FULLMAP',description:'Fullscreen CarPlay / Android Auto maps with multilingual cluster widgets.',build:'unit'},release),file});
const catalog={schema:2,components:rows.map(({c,file})=>{
 const b=fs.readFileSync(file),r={};
 for(const k of ['id','kind','version','title','description','requires','uninstallable','mguHmi','mguProvides'])if(c[k]!==undefined)r[k]=c[k];
 if(c.kind==='app') {
  r.build='unit';
  r.icon='https://github.com/atlanteg/fullmap/releases/download/v'+version+'/'+iconName;
  r.iconSha256=sha(iconBytes);
 }
 r.texts={ru:{title:'FULLMAP',description:'Полноэкранные карты и виджеты на приборке с выбором языка.'}};
 r.artifact={name:path.basename(file),size:b.length,sha256:sha(b),url:'https://github.com/atlanteg/fullmap/releases/download/v'+version+'/'+path.basename(file)};return r;
})};
require('../release/catalog.js').parse(JSON.stringify(catalog));
fs.writeFileSync(path.join(out,'catalog.json'),JSON.stringify(catalog,null,2)+'\n');
fs.writeFileSync(path.join(out,'SHA256SUMS.txt'),rows.map(({file})=>sha(fs.readFileSync(file))+'  '+path.basename(file)).concat(sha(iconBytes)+'  '+iconName,sha(fs.readFileSync(path.join(out,'catalog.json')))+'  catalog.json').join('\n')+'\n');
console.log(JSON.stringify(catalog,null,2));
