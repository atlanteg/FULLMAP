# Panel bench

Two host tools to see what FULLMAP puts on the 1920x720 cluster panel,
without a car and without CarPlay.

- `panel_live_bench.cpp` runs the shared renderer's service (`fullmap-render`) on
  the fake display backends (`FakeGpu`, `FakePort`) in one process with the
  map feed (`MapFeeds`) and a vehicle profile, the way
  `test/map_feed_test.cpp` does. The map is fed a synthetic frame. For each
  on-board computer (BC) page it prints the panel's layers and writes the
  panel as a PNG.
- `panel_live.js` requires `patch/bc_feed.js` as a module (no SOME/IP is
  touched) and drives its own state machine from a local web page: BC
  presses on either steering-column channel, pages and data. It writes the
  BC file with `formatSharedFile`, and `panel_live_bench --watch` redraws the
  panel from it.

`panel_bench.cpp` beside them is a different tool: the panel and HUD layout
test that `make test-panel-bench` and `make test` run (`panel_bench --check`).

## Build

`panel_live_bench` builds on Linux only, like the map feed's host test. On macOS
use Docker with the shared renderer's build image (Ubuntu 18.04, amd64).
With Colima on Apple silicon:

```sh
colima start --vm-type vz --vz-rosetta --cpu 4 --memory 6
docker build --platform linux/amd64 -t fullmap-build native/fullmap-render/docker
mkdir -p out
```

The commands below run from the repository root. `out/` is mounted as
`/out`, so the results land on the host. `BUILD=build-docker` keeps the
Linux objects apart from any left in `build/` by a host build.

## Snapshots of the BC pages

```sh
docker run --rm --platform linux/amd64 --user "$(id -u):$(id -g)" \
  -v "$PWD:/work" -v "$PWD/out:/out" -w /work/native/fullmap-map fullmap-build \
  sh -c 'make -j4 BUILD=build-docker panel-live-bench &&
         build-docker/host/panel_live_bench --profile vehicles/G20.conf \
           --pages trip,tpms,media,energy,off --out /out 2>/out/panel_live_bench.log'
```

This writes, per page, `out/panel-<page>.png` (the panel),
`out/panel-<page>-pods.png` (the image layers alone, RGBA over a transparent
panel: the BC widget and the glass pods as they reach the KOMBI) and
`out/panel-<page>-layers.json` (the drawn layers and their rects, a layer
named by its profile pod, `bc`, `speed`, `guidance` or `trip`, when its rect
is the profile's). It prints a table per page:

```
== page=trip  map=showing target=panel  bc_store_page=trip
   order id   kind   class    rect                 wanted  on_display drawn
   0     2    effect content  144,32 1632x608      yes     yes        yes
   4     4    image  overlay  330,296 320x156      yes     yes        yes
   -     6    effect overlay  752,112 416x132      no      yes        no
   -     9    effect overlay  720,584 480x68       no      yes        no
   16    11   image  overlay  1244,88 536x520      yes     yes        yes
```

- `wanted`: the client asks for the layer to be shown (`params.visible`).
- `drawn`: the layer has a visible quad in the fake graph, i.e. it is on
  the panel.
- On ID7 profiles the BC widget is the `image` layer at `1244,88 536x520`
  (`bc_pod_rect`, `bc_pod_plate = 0`).

### Options

| Option | Meaning |
|---|---|
| `--profile FILE` | vehicle profile, e.g. `vehicles/G20.conf` (required) |
| `--out DIR` | where the PNGs go (required) |
| `--bc FILE` | a BC file as `bc_feed.js` writes it, e.g. `/dev/shm/fullmap-map-bc` taken from a car; without `--pages` its own page is drawn into `panel.png` |
| `--pages a,b,...` | pages in turn: `trip`, `tpms`, `media`, `energy`, `off` |
| `--speed KMH`, `--limit KMH` | speed and limit for the speed card (default 75 and 0) |
| `--turn N` | a test maneuver for the turn card (`GuidanceStore::set_test`) |
| `--lang CODE` | card language, one of `kFullmapLanguages` |
| `--mode MODE` | FullView mode, default `panel-safe` |
| `--warmup MS`, `--settle MS` | simulated time before the first page and per page (default 1500 and 1000) |
| `--watch FILE` | keep running and redraw `DIR/panel.png`, `panel-pods.png` and `panel-layers.json` whenever FILE changes |

## Live bench

Two terminals. In the first, the bench watching the file `panel_live.js`
writes. `--init` lets Ctrl-C reach it (PID 1 in a container ignores SIGINT
without a handler of its own):

```sh
docker run --rm -it --init --platform linux/amd64 --user "$(id -u):$(id -g)" \
  -v "$PWD:/work" -v "$PWD/out:/out" -w /work/native/fullmap-map fullmap-build \
  sh -c 'make -j4 BUILD=build-docker panel-live-bench &&
         build-docker/host/panel_live_bench --profile vehicles/G20.conf \
           --watch /out/bc-live.txt --out /out 2>/out/panel_live_bench.log'
```

In the second, the page on the host (Node 10.12 or newer, for the global
`URL` and recursive `mkdirSync`):

```sh
node native/fullmap-map/tools/panel_live.js
```

Then open <http://127.0.0.1:8090>. The page has:

- **BC: channel A / channel B / both channels**: a short press on
  `IndicatorSteeringColumn`, on `IndicatorSteeringColumnComplete`, or on
  both, with the hold time and channel B's delay in ms (negative: B comes
  first). This is how the mirrored-press filter (`MIRRORED_PRESS_MS`) can be
  exercised;
- **Select page**: `selectPage`, as a driver profile switch does;
- **Data**: trip, odometer, drive time, consumption, range and tyre
  pressures, through `updateData`;
- the log: every channel event (marked `counted as a press` when the state
  machine takes it) and the `[bc_feed] page=... reason=... source=...`
  lines in the unit's format;
- the panel, reloaded when its files change, as a stack of layers, each
  with a checkbox and an opacity slider (see below);
- under the panel, the pointer's position in panel pixels and inside the
  layer under it, e.g. `panel 1400,300   in bc 156,212`.

### Layers on the page

From the bottom up, each drawn when its file is in `out/`:

| Layer | File | Made by |
|---|---|---|
| Bench panel | `panel.png` | `panel_live_bench --watch` |
| BC card and pods | `panel-pods.png` | `panel_live_bench --watch` |
| Map contour | `panel-contour-<edge>.png` | `panel_mask_preview.py --edge <edge>` |
| Layer rects | `panel-layers.json` | `panel_live_bench --watch`; the BC layer yellow, the others green |

Turn the bench panel down to see the BC card and pods alone against the
contour. The contour buttons pick the panel edge: `fullscreen`
(panel-safe), `extended` ("More map"), `soft`, `aura` or `aura-soft`; the
page starts on `extended`.

The map contour, from the repository root (Python 3 with numpy and Pillow):

```sh
for e in fullscreen extended soft aura aura-soft; do
  python3 native/fullmap-map/tools/panel_mask_preview.py --out out --edge $e
done
```

Each picture has two lines: magenta where the map is half visible
(alpha 0.5), cyan where it is gone (alpha 0.03), so cyan is the map's outer
edge and the map fades out between the two. The page has a legend for the
lines and the layer rects. The edges differ at the
bottom: `extended` bends the contour deeper under the position marker
(depth 32 against 29) and carries the map down to the left of it, around
the factory speed-limit sign; `soft` has no bend and uses the profile's r8
mask instead. Pick the one the car runs, or the contour will not match
what the car shows.

`aura` and `aura-soft` are the ID7 fullscreen renderer setting that draws
the parametric contour without a bitmap mask (`PanelEdge::AuraContour`).
They keep the base contour and the M badge and speedometer clearances, have
no bend under the marker and no extension, and always keep the speed-limit
sign clear. `aura` is panel-safe and "More map" with that renderer;
`aura-soft` is panel-soft, which fades the map out from y 520 to 601. The
"soft edge for shifted map" test (`AuraContourAdjusted`) moves the contour
with a map that is offset or scaled; at the calibrated quad the preview
draws it as `aura` or `aura-soft`.

`panel_live.js` options: `--out DIR` (default `out/` at the repository
root), `--port` (8090), `--page` (the starting page, `trip`). It listens on
127.0.0.1 only.

### How the parts talk

```
browser --POST JSON--> panel_live.js --writes--> out/bc-live.txt
   ^                                                   |
   |  GET /state every 300 ms              panel_live_bench --watch polls it
   |                                       (inode, size, mtime) every 100 ms
   +--GET /file/NAME <-- out/panel*.png, panel-layers.json <--+
```

- `POST /press {"mode","hold","delay"}`, `POST /page {"name"}` and
  `POST /data {...}` call `onStalk`, `selectPage` and `updateData`.
- Each emit writes `bc-live.txt` atomically (temporary file, then rename),
  as `bc_feed.js` writes `/dev/shm/fullmap-map-bc`.
- `panel_live_bench` reads it with `bc_read_shared`, runs the feed and the
  service for `--settle` ms and replaces `panel-pods.png`,
  `panel-layers.json` and then `panel.png` whole.
- `GET /state` returns each page file's mtime; the page fetches a file
  again through `GET /file/NAME` when its mtime changes. Only the files in
  the table above are served.

## What the picture shows

- Image layers (the BC widget and, on ID7 profiles, the speed card) are drawn
  with their own pixels and alpha.
- Video and effect layers are not: their look is the renderer's GLSL. The
  map is drawn as the synthetic frame it was fed, cover-fitted into its
  rect, without the contour; the turn card and the arrival strip as yellow
  frames.
- The KOMBI's own dials and needles are not part of FULLMAP; the background
  is black.
- The channel timings are whatever the page is told. The car's real ones
  are in its `[bc_feed]` log lines.
