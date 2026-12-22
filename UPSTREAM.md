# Provenance

Base: [daiyixiao/auramap-idrive](https://github.com/daiyixiao/auramap-idrive),
tag v2.1.1, commit `f20e6eee56568166008b3552d876b01c4c3c4c26`.
Original implementation includes Robert Nisipeanu's idrive-apps and
FullView/AuraMap changes. Copyright and GPL notices are retained.

FULLMAP changes dated 2026-12-22: RU/EN native captions, localized TPMS units,
wheel label removal, persistent card language/HMI picker, public release
catalog, independent map app/tool IDs and OAP UUIDs, namespace conflict guards,
and upright fixed-size digital speed using an OFL font.

FULLMAP2.2.0 kept the legacy package IDs. FULLMAP3.0.0 uses `atlanteg_fullmap`,
`fullmap-map`; mapping is recorded in FULLMAP_NAMESPACE.json. The public catalog
contains only these two FULLMAP packages. The external official `cluster-render`
≥0.11.0 from `robertnisipeanu/idrive-apps` is shared with other clients. The
inherited `native/fullmap-render` source is retained for reference/build input,
not published as an installed FULLMAP backend. Hardware scene identities are
retained and a single renderer owns the physical channel. The fork version
does not claim to be the upstream authors' release.

## Fonts

Noto Sans source: [google/fonts](https://github.com/google/fonts),
`ofl/notosans/NotoSans[wdth,wght].ttf`.
SHA-256 `bfb7bb691513f12e734dc346c03a03f784912432d7e3fa8e56efcf906fe86b3d`.
Generated atlas: `native/fullmap-map/src/recovery_cyrillic.h`.
License: `native/fullmap-map/NotoSans-OFL.txt` (SIL OFL1.1).
ASCII/Han and road-name glyphs otherwise retain their upstream implementation.

Russo One source: [google/fonts](https://github.com/google/fonts),
`ofl/russoone/RussoOne-Regular.ttf`.
Pinned input: `tools/fonts/RussoOne-Regular.ttf`.
SHA-256 `bc0abcc660bd8b7ad3000ecb2898a27c58a29a50f7ec81652fa12e75148d09df`.
Generated digit atlas: `native/fullmap-map/src/fullmap_speed_font.h`.
Generator: `tools/fullmap_speed_font.py`.
License: `native/fullmap-map/RussoOne-OFL.txt` (SIL OFL1.1).
The digit styling is an independent approximation, not an extracted BMW font.

No BMW oap-sdk, vehicle provisioning, SSH keys or owner session logs are included.
Source apps link to the head unit's own SDK donor during installation.

AI assistance: OpenAI Codex. Hardware verification is tracked separately from
local build/package tests in TESTING_FULLMAP.md.
