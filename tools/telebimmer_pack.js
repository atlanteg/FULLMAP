// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

/* Build the independent Store asset and its catalog entry. */
const fs = require('fs');
const path = require('path');
const { createHash } = require('crypto');
const { packSource, readManifest } = require('./oap_link.js');
const { parse } = require('../release/catalog.js');

const app = path.join(__dirname, '..', 'apps', 'atlanteg_telebimmer');
const { id, version } = readManifest(app);
const out = path.resolve(process.argv[2] || path.join(__dirname, '..', '..', 'outputs', `Telebimmer-${version}`));
const title = 'Telebimmer';
const artifact = `${id}@${version}.tgz`;
const tag = `telebimmer-v${version}`;
const file = path.join(out, artifact);

fs.mkdirSync(out, { recursive: true });
const members = packSource(app, file);
const bytes = fs.readFileSync(file);
const sha256 = createHash('sha256').update(bytes).digest('hex');
const entry = {
    id,
    version,
    kind: 'app',
    title,
    description: 'In development. Opens an information screen.',
    build: 'unit',
    mguHmi: ['ID7'],
    uninstallable: true,
    texts: { ru: { title, description: 'В разработке. Открывает информационный экран.' } },
    artifact: {
        name: artifact,
        sha256,
        size: bytes.length,
        url: `https://github.com/atlanteg/FULLMAP/releases/download/${tag}/${artifact}`
    }
};

parse(JSON.stringify({ schema: 2, components: [entry] }));
fs.writeFileSync(path.join(out, 'telebimmer-entry.json'), JSON.stringify(entry, null, 2) + '\n');
fs.writeFileSync(path.join(out, 'SHA256SUMS.txt'), `${sha256}  ${artifact}\n`);
console.log(JSON.stringify({ tag, file, sha256, size: bytes.length, members: members.length }));
