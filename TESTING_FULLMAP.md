# FULLMAP 2.2.0 validation

Completed locally on 2026-12-22:

- Native bc_overlay_test: 28 checks, 0 failed, Ubuntu18.04 amd64/gcc7.5.
- Native target builds: map process and all three cluster-render executables.
  glibc/libstdc++ ABI, MFX/VA/IAS imports and RAMSES19/27 imports checked.
- fullmap_preview.cpp: mode persistence/reload, explicit language overriding
  HMI, auto following HMI, invalid input and symlink rejection, failed write
  rollback, renderer cache invalidation, all66 Cyrillic letters and the degree
  glyph. RU/EN pixels rendered for normal, negative, missing and hot TPMS data.
- tools/fullmap.test.js: HMI picker, XML/JSON row binding, language resend on
  socket reconnect, locale text and TPMS caption assertions.
- test_i18n.js: 32 locales, 118 words, 15327 checks passed. New picker text is
  Russian/English; other HMI languages use English for these new strings.
- Application source package built without a BMW SDK donor.

Reproduce the local locale test, from native/waze-on-cluster in the upstream
build container, with the repository mounted at /work and an output folder /out:

```
g++ -std=c++14 -O2 -Wall -Wextra -Werror -Isrc /work/tools/fullmap_preview.cpp src/bc_overlay.cpp src/speed_overlay.cpp -lpthread -o /out/fullmap_preview
/out/fullmap_preview /out
```

The native preview opens temporary files only; it opens no vehicle sockets.

## Inherited test limitations

`test_control.js` returns48/54 in both the unmodified pinned AuraMap source and
FULLMAP on this local fixture. The six failures are the same HUD size/position/
pop-up/disabled-state and page-close timeout scenarios. This is not a green
full-suite result and does not demonstrate that HUD behavior is correct.

The upstream `test_page.js` fails before starting its harness because its
expected old page layout does not match the compact shipped UI (`wocMapColours`
has no HeaderText in the JSON). The unmodified pinned source fails identically.
The new language row is separately checked by fullmap.test.js.

FULLMAP2.2.0 has not been installed or tested on a physical MGU. No live CarPlay
or Android Auto image/audio claim is made for this release. Earlier AuraMap
2.1.1 RU vehicle checks do not substitute for testing this changed build.

Additional completed checks: profile tests21/21 and speed feed tests6/6 passed.
Two independent package runs produced identical archive/catalog SHA-256 values.
fullmap_validate.py verified every archive, each tool file hash and mode, no
extra tool payload files, the source-only app, build marker and dependency set.


## Standard Store source and update workflow

On2026-12-22 the public catalog was checked with unmodified official Store
modules pinned to mgu-store commit5b367ff8b33caca82a00715eb9af537aa19e228d.
`tools/fullmap_store_compat.test.js` verified the anonymous GitHub Releases
reader, acceptance of all3entries with no skipped records, the app/tool
requirements, available/current statuses and detection of a hypothetical next
version for all3installed components. The hypothetical version was a local
planner fixture and was never published.

The test also executes the actual `update-all` switch handler from that
commit's Store UI with a mock installation queue. FULLMAP updates and another
source's update are queued together; the Store's own update is last. This is
a local contract test, not evidence of installation on a physical MGU.

Reproduce with a checkout of that official source and a downloaded catalog:

```
node tools/fullmap_store_compat.test.js /path/to/mgu-store/native/mgu-updater/js /path/to/catalog.json /path/to/mgu-store/apps/robertn_store/src/store.js
```
