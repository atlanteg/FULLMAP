// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

const fs = require('fs');
const { parse } = require('../release/catalog.js');
const telebimmer = require('../release/telebimmer-entry.json');

const [, , fullmapCatalog, output] = process.argv;
if (!fullmapCatalog || !output) {
    console.error('Usage: node tools/store_catalog.js FULLMAP_CATALOG STORE_CATALOG');
    process.exit(2);
}
const catalog = parse(fs.readFileSync(fullmapCatalog, 'utf8'));
catalog.components = catalog.components.filter((component) => component.id !== telebimmer.id);
catalog.components.push(telebimmer);
const contents = JSON.stringify(catalog, null, 2) + '\n';
parse(contents);
fs.writeFileSync(output, contents);
