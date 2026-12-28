# FULLMAP validation

## Official cluster-render socket test

The map-feed suite can also run against the official renderer's
`host_service`. It connects to a temporary Unix socket on fake display
backends and exercises ID7 Soft edge at 120% with all three renderers.
Turn View takes the cluster while the HUD stays on the same layer.
The map resumes when Turn View releases the panel. A Dcsm2 loss then
releases both FULLMAP layers and recovery keeps the panel locked.

Use the official `cluster-render@0.11.5` source at
`fde3b8c19a9be1e347c74876f7919c2b3504c736`. From the FULLMAP root, set
`renderer` to the absolute path to that checkout's `native/cluster-render`
directory and run in the Linux build environment:

```sh
make -C "$renderer" build/host/host_service
make -C native/fullmap-map build/host/map_feed_test
(
    test_dir=$(mktemp -d)
    mkfifo "$test_dir/commands"
    exec 3<>"$test_dir/commands"
    "$renderer/build/host/host_service" "$test_dir/render.sock" <&3 &
    renderer_pid=$!
    trap 'kill "$renderer_pid" 2>/dev/null; wait "$renderer_pid" 2>/dev/null; rm -rf "$test_dir"' EXIT
    cd native/fullmap-map
    ./build/host/map_feed_test --renderer-socket "$test_dir/render.sock"
)
```

These checks cover the wire protocol and slot transitions with the fake
display. Physical KOMBI recovery and actual shader timing require a vehicle
or an instrument-cluster bench.

## Compatibility checks for “More map”

- Check the actual renderer protocol, panel dimensions and map rectangle.
  With the extension active, toggling speed-limit sign shading updates the
  existing layer through protocol 1, including when the phone sends no frames.
  With different geometry, the toggle saves the preference and the extension
  stays inactive. Cover both paths in the map-feed test.
- For vehicle checks, record the installed MGU Distributed Rendering
  (`SWFL_000056EA`), MGU HMI Core (`SWFK_00005CCA`) and DKOMBI OS/App/HMI
  (`SWFL_00005C58`) versions from SVT Actual. Use the older and newer
  packages in the `mgu2_4.zip` reference archive for comparisons. Both DKOMBI
  packages contain the names `DCSM.Dcsm2` and `SEMFetch_Types`.
  Compare the service definitions and the MGU library exports from the
  installed builds to check the wire format and ABI. Verify switching and
  recovery on the actual installed combination. If the cluster display
  drops, correlate DKOMBI diagnostics with the renderer and
  FULLMAP journals using the boot ID and monotonic timestamps where available.

## Firmware references for the iDrive 7 renderer

`FULLMAP-MGU-vsomeip-RAMSES-001-036.zip` contains ELF libraries and
`vsomeip_gen.json` extracted from the supplied MGU framework and networking
packages (`SWFL_000056E5` and `SWFL_000056E7`). The archive passed CRC and
SHA-256 verification. `readelf -dW` gives these library names:

| MGU component version | RAMSES SONAME suffix | vsomeip SONAME in the extract |
| --- | --- | --- |
| `001_032_079` | `.so.18.1` | `libvsomeip.so.2` |
| `036_010_004` | `.so.19.0` | `libvsomeip3.so.3` |

The official `cluster-render-idrive7` binaries from `cluster-render` 0.11.0
and 0.11.1 require RAMSES `.so.19.0` and `libvsomeip3.so.3` directly.
`readelf --dyn-syms -W` found all 209 RAMSES imports and the direct vsomeip v3 import in the
`036_010_004` extract. The renderer's `dcsm/tools/abi.py vtable` matched all
52 checked `vsomeip::application` slots against `libvsomeip3.so.3.1.37`.
Through RAMSES, the renderer also requires `libvsomeip.so.2` and the
Distributed Rendering proxy and stub. A full loader check needs the
installed library set. The `001_032_079` extract lacks both direct dependencies.
Check the installed renderer and libraries before determining support for
a car with an older MGU component version.

Both supplied DKOMBI GSS binaries (`SWFL_00005C58` builds `020_007_005` and
`160_099_003`) contain the `DCSM.Dcsm2` and `SEMFetch_Types` identifiers. A
separate live MGU `someip-interfaces.json` matches the service `0xB05F`,
instance `1`, interface `1.0`, six method IDs, three event IDs in event group
`1`, reliable transport and the ordered request and event fields documented
in `dcsm/DCSM.md`. The extracted `vsomeip_gen.json` files have no `0xB05F`
entry. Wire compatibility for each DKOMBI build and the cause of the display
resets remain unverified. The supplied `SWFK_00005CCA` HMI packages were
identified by component version. The library checks above use the separate
framework and networking extracts.

The archive summary reports renderer loader failures for RAMSES and both
vsomeip library versions from the captured service journal. Compare those lines
with the Dcsm2 availability and heartbeat events in the same boot. Confirm
display recovery and mode switching on the actual MGU/DKOMBI combination
before claiming vehicle compatibility.

## Renderer and package checks for 3.0.0

FULLMAP uses the official renderer's protocol 1 effect and texture APIs.
The map client sends its own shape shader and packed textures to the shared
renderer. The two packages install only the FULLMAP app and map engine.

- The target build passed the loader and glibc/libstdc++ checks, and all 22
  Intel Media SDK, VAAPI and BMW media-bus imports matched the target ABI.
- Mesa linked the exact GLSL ES 1.00 shader and drew a packed test texture.
  The centre decoded to opaque green and the four corners had zero alpha.
- The speed raster tests cover connected digits, stable height, bounds,
  missing readings and ADAS status. The BC overlay tests cover the TPMS cards.
- The language picker, namespace, application UUIDs and 32 HMI locales were
  checked locally.
- TurnView tests cover detection of active or waiting cluster layers, resuming
  the user's map setting, preserving HUD output and stale or invalid status.
- The official Store catalog and **Update all** handler accept the two IDs.
  The pinned native planner test checks dependency ordering, existing
  renderer reuse, conflict handling and error reporting with a fixture.
  This does not exercise a full updater or install on a vehicle.

The same renderer process serves both apps. FULLMAP yields the cluster when
TurnView requests it and resumes after two fresh clear status snapshots.
The map-feed fixture passed 203 checks, including packed assets, card placement,
HUD independence and shared upload pacing. Mesa verifies the shader pixels.
The installed ID7 renderer also accepted it in a hidden layer. On-car display,
CarPlay audio, TurnView operation and another Store update require their own
checks.

Reproduce the package and UI checks from the repository root:

```
node tools/fullmap_namespace.test.js
node tools/fullmap.test.js
node apps/atlanteg_fullmap/tools/test_i18n.js
node tools/fullmap_pack.js release/out
python3 tools/fullmap_validate.py release/out
```

## Historical 2.2.0 checks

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

Reproduce the local locale test, from native/fullmap-map in the upstream
build container, with the repository mounted at /work and an output folder /out:

```
g++ -std=c++14 -O2 -Wall -Wextra -Werror -Isrc /work/tools/fullmap_preview.cpp src/bc_overlay.cpp src/speed_overlay.cpp -lpthread -o /out/fullmap_preview
/out/fullmap_preview /out
```

The native preview opens temporary files only; it opens no vehicle sockets.

## Historical test results before 3.1.3

`test_control.js` returns48/54 in both the unmodified pinned AuraMap source and
FULLMAP on this local fixture. The six failures are the same HUD size/position/
pop-up/disabled-state and page-close timeout scenarios. This is not a green
full-suite result and does not demonstrate that HUD behavior is correct.

The upstream `test_page.js` fails before starting its harness because its
expected old page layout does not match the compact shipped UI (`wocMapColours`
has no HeaderText in the JSON). The unmodified pinned source fails identically.
The new language row is separately checked by fullmap.test.js.

In 3.1.3, the control fixture covers simultaneous display state and the page
fixture uses the shipped multipage ID7 interface. The original control failures
reproduced on 3.1.2. Both suites pass on Node 8.16.2 with 54 control checks and
24 page test groups. The published 3.1.2 map package is used as the baseline
for the current rollback and compatibility checks.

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
reader, acceptance of both FULLMAP entries with no skipped records, app/tool
requirements and the external shared-renderer minimum, available/current statuses
and detection of a hypothetical next version for both FULLMAP components.
The official backend keeps its independent version and origin in that fixture. The hypothetical version was a local
planner fixture and was never published.

The test also executes the actual `update-all` switch handler from that
commit's Store UI with a mock installation queue. FULLMAP updates and another
source's update are queued together; the Store's own update is last. This is
a local contract test, not evidence of installation on a physical MGU.

Reproduce with a checkout of that official source and a downloaded catalog:

```
node tools/fullmap_store_compat.test.js /path/to/mgu-store/native/mgu-updater/js /path/to/catalog.json /path/to/mgu-store/apps/robertn_store/src/store.js
```


## Bounded native queue/dependency contract (2026-12-23)

Six local tests execute the pinned native updater's `request`, `conflict`,
`enqueue`, `requirementMet`, `findRequirement` and `installPlan` functions
verbatim, with helper/state fixtures. They confirm unique-ID dependency order,
retaining an installed backend, minimum-version semantics, refusal of blocked
or removed-source rows, and a plan error returned through row state even when
`request` returns nil. This is not a full daemon build, socket/rid test,
installation or end-to-end origin test.

The source-only app built as59members without an SDK bundle. Its published
name is `atlanteg_fullmap@3.0.0.tgz`; `mgu-app.json` is at archive root and the
OAP tree is `package/`. The catalog must say `build: "unit"`, which the native
updater recognizes before giving the verified archive to the deploy tool.
Final native archives are not generated while `releaseReady` is false.
