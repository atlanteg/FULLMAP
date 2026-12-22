# Provenance

Base: daiyixiao/auramap-idrive, tag v2.1.1,
commit f20e6eee56568166008b3552d876b01c4c3c4c26.
Original implementation includes Robert Nisipeanu's idrive-apps and
FullView/AuraMap changes. Copyright and GPL notices are retained.

FULLMAP changes dated 2026-12-22: RU/EN native captions and Noto Sans glyphs,
TPMS units and wheel label removal, persistent card language and HMI picker,
FULLMAP display name, coherent fork versions and a public release catalog.
The base includes independent component IDs that are intentionally unchanged.
The fork version does not claim to be the upstream authors' release.

Noto Sans font source: google/fonts, ofl/notosans/NotoSans[wdth,wght].ttf.
SHA-256 bfb7bb691513f12e734dc346c03a03f784912432d7e3fa8e56efcf906fe86b3d.
The generated atlas is native/waze-on-cluster/src/recovery_cyrillic.h;
ASCII/Han glyphs and road-name rendering are otherwise preserved.

No BMW oap-sdk, vehicle provisioning, SSH keys or owner session logs are
included. Source apps link to the head unit's own SDK donor during installation.

AI assistance: OpenAI Codex. Human road testing of FULLMAP 2.2.0 is pending.
