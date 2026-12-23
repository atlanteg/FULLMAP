// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

/* Build the independent Store asset and its catalog entry. */
const fs = require('fs');
const path = require('path');
const { createHash } = require('crypto');
const { packSource, readManifest } = require('./oap_link.js');
const { parse } = require('../release/catalog.js');

const app = path.join(__dirname, '..', 'apps', 'atlanteg_telebimmer');
const { id, version, tree } = readManifest(app);
const out = path.resolve(process.argv[2] || path.join(__dirname, '..', '..', 'outputs', `Telebimmer-${version}`));
const title = 'Telebimmer';
const artifact = `${id}@${version}.tgz`;
const icon = `${id}.png`;
const tag = `telebimmer-v${version}`;
const file = path.join(out, artifact);
const download = `https://github.com/atlanteg/FULLMAP/releases/download/${tag}`;
const rhmi = path.join(app, tree, 'rhmiData');
const { application } = JSON.parse(fs.readFileSync(path.join(rhmi, 'application.json'), 'utf8'));
const logo = fs.readFileSync(path.join(rhmi, application.variantGroups[0].resourcesPath,
    application.entryPoints[0].icon));
if (logo.length < 33 || logo.length > 128 * 1024 || logo.slice(0, 8).toString('hex') !== '89504e470d0a1a0a') {
    throw new Error('Telebimmer: the Store icon must be a PNG of at most 128 KiB');
}
const tileSize = 140;
if (logo.toString('ascii', 12, 16) !== 'IHDR' ||
    logo.readUInt32BE(16) !== tileSize || logo.readUInt32BE(20) !== tileSize || logo[25] !== 6) {
    throw new Error('Telebimmer: the iDrive tile must be a 140×140 RGBA PNG');
}
const iconSha256 = createHash('sha256').update(logo).digest('hex');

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
    icon: `${download}/${icon}`,
    iconSha256,
    artifact: {
        name: artifact,
        sha256,
        size: bytes.length,
        url: `${download}/${artifact}`
    }
};

parse(JSON.stringify({ schema: 2, components: [entry] }));
fs.writeFileSync(path.join(out, icon), logo);
fs.writeFileSync(path.join(out, 'telebimmer-entry.json'), JSON.stringify(entry, null, 2) + '\n');
fs.writeFileSync(path.join(out, 'SHA256SUMS.txt'), `${sha256}  ${artifact}\n${iconSha256}  ${icon}\n`);
console.log(JSON.stringify({ tag, file, sha256, size: bytes.length, members: members.length, icon, iconSha256 }));
