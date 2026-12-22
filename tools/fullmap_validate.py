#!/usr/bin/env python3
"""Validate published catalog bytes and every packaged tool file, without execution."""
import hashlib, json, sys, tarfile
from pathlib import Path, PurePosixPath

root = Path(sys.argv[1])
sha = lambda b: hashlib.sha256(b).hexdigest()
catalog = json.loads((root / 'catalog.json').read_text())
assert catalog['schema'] == 2
assert {c['id'] for c in catalog['components']} == {'cluster-render','waze-on-cluster','robertn_waze_cluster'}
versions = {c['version'] for c in catalog['components']}
assert len(versions) == 1
version = versions.pop()
for c in catalog['components']:
    a = c['artifact']; assert a['name'] == c['id']+'@'+version+'.tgz'
    data = (root / a['name']).read_bytes()
    assert len(data) == a['size'] and sha(data) == a['sha256']
    assert a['url'] == 'https://github.com/atlanteg/fullmap/releases/download/v'+version+'/'+a['name']
    with tarfile.open(root / a['name']) as tar:
        members = tar.getmembers(); names = [m.name for m in members]
        assert len(names) == len(set(names))
        for m in members:
            p = PurePosixPath(m.name)
            assert not p.is_absolute() and '..' not in p.parts and m.isfile()
            assert 'node_modules/oap-sdk' not in m.name
        if c['kind'] == 'tool':
            manifest = json.load(tar.extractfile('component.json'))
            assert manifest['id'] == c['id'] and manifest['version'] == version
            expected = {'component.json'}
            for f in manifest['files']:
                name = 'files/'+f['path']; expected.add(name)
                assert sha(tar.extractfile(name).read()) == f['sha256']
                assert tar.getmember(name).mode == int(f['mode'],8)
            expected.update('units/'+u['name'] for u in manifest['units'])
            expected.update('dropins/'+d['unit']+'.d/'+d['name'] for d in manifest.get('dropins',[]))
            assert expected == set(names)
            if c['id'] == 'waze-on-cluster':
                marker = json.load(tar.extractfile('files/fullmap-build.json'))
                assert marker['product'] == 'FULLMAP' and marker['repo'] == 'atlanteg/fullmap'
                assert marker['languages'] == ['ru','en'] and marker['version'] == version
                assert marker['nativeSHA256'] == sha(tar.extractfile('files/waze-on-cluster').read())
        else:
            source = json.load(tar.extractfile('mgu-app.json'))
            assert source['id'] == c['id'] and source['version'] == version and c['build'] == 'unit'
    for dependency, minimum in c['requires'].items():
        if dependency != 'mgu-deploy':
            assert minimum == version and any(r['id'] == dependency for r in catalog['components'])
print(json.dumps({'ok':True,'version':version,'components':len(catalog['components']),'verified':'archive bytes, tool payload SHA-256/modes, source app, build marker, dependencies'},indent=2))
