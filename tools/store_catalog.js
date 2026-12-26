// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

const fs = require('fs');
const { compareVersions, parse } = require('../release/catalog.js');

const [, , publishedCatalog, fullmapCatalog, output] = process.argv;
if (!publishedCatalog || !fullmapCatalog || !output) {
    console.error('Usage: node tools/store_catalog.js PUBLISHED_CATALOG FULLMAP_CATALOG STORE_CATALOG');
    process.exit(2);
}
const catalog = parse(fs.readFileSync(publishedCatalog, 'utf8'));
const fresh = parse(fs.readFileSync(fullmapCatalog, 'utf8'));
const ids = ['fullmap-map', 'atlanteg_fullmap'];
const updates = new Map(fresh.components.map((component) => [component.id, component]));
if (updates.size !== ids.length || ids.some((id) => !updates.has(id))) {
    throw new Error('The update must contain both FULLMAP components and no other apps');
}
const app = updates.get('atlanteg_fullmap');
const tool = updates.get('fullmap-map');
if (app.version !== tool.version || !app.requires || app.requires[tool.id] !== tool.version) {
    throw new Error('The FULLMAP app, tool and dependency versions must agree');
}
for (const id of ids) {
    const previous = catalog.components.find((component) => component.id === id);
    if (!previous || compareVersions(updates.get(id).version, previous.version) <= 0) {
        throw new Error(`Expected an update to the published ${id} version`);
    }
}
catalog.components = catalog.components.map((component) => updates.get(component.id) || component);
const contents = JSON.stringify(catalog, null, 2) + '\n';
parse(contents);
fs.writeFileSync(output, contents);
