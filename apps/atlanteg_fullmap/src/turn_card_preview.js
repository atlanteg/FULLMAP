// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

const { rgbaPng } = require('./qr.js');

/* A fixed-size menu image with a scaled card inside. It is an illustration
 * only: it never supplies a manoeuvre or connects to the instrument cluster. */
function turnCardPreview(pct) {
    const width = 288, height = 92, stride = width * 4 + 1;
    const raw = Buffer.alloc(stride * height);
    const cardW = Math.round(176 * pct / 100), cardH = Math.round(56 * pct / 100);
    const left = Math.floor((width - cardW) / 2), top = Math.floor((height - cardH) / 2);
    for (let y = 0; y < cardH; y += 1) {
        const v = y * 56 / cardH;
        for (let x = 0; x < cardW; x += 1) {
            const u = x * 176 / cardW;
            const dx = Math.max(8 - u, u - 168, 0), dy = Math.max(8 - v, v - 48, 0);
            if (dx * dx + dy * dy > 64)
                continue;
            const arrow = (u >= 19 && u < 26 && v >= 21 && v < 43) ||
                (u >= 19 && u < 42 && v >= 17 && v < 24) ||
                (u >= 36 && u < 49 && Math.abs(v - 20.5) <= 49 - u);
            const distance = u >= 58 && u < 105 && v >= 14 && v < 20;
            const street = u >= 58 && u < 154 && v >= 31 && v < 35;
            const color = arrow || distance ? 0xf3f5f8ff : street ? 0x9ca9bbff : 0x1d2532ff;
            raw.writeUInt32BE(color, (top + y) * stride + 1 + (left + x) * 4);
        }
    }
    return rgbaPng(width, height, raw);
}

module.exports = { turnCardPreview };
