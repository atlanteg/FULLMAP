# Panel bench

Two host tools to see what FULLMAP puts on the 1920x720 cluster panel,
without a car and without CarPlay.

- `panel_bench.cpp` runs the shared renderer's service (`fullmap-render`) on
  the fake display backends (`FakeGpu`, `FakePort`) in one process with the
  map feed (`MapFeeds`) and a vehicle profile, the way
  `test/map_feed_test.cpp` does. The map is fed a synthetic frame. For each
  on-board computer (BC) page it prints the panel's layers and writes the
  panel as a PNG.
- `panel_live.js` requires `patch/bc_feed.js` as a module (no SOME/IP is
  touched) and drives its own state machine from a local web page: BC
  presses on either steering-column channel, pages and data. It writes the
  BC file with `formatSharedFile`, and `panel_bench --watch` redraws the
  panel from it.

## Build

`panel_bench` builds on Linux only, like the map feed's host test. On macOS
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
  sh -c 'make -j4 BUILD=build-docker panel-bench &&
         build-docker/host/panel_bench --profile vehicles/G20.conf \
           --pages trip,tpms,media,energy,off --out /out 2>/out/panel_bench.log'
```

This writes `out/panel-<page>.png` and prints a table per page:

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
| `--watch FILE` | keep running and redraw `DIR/panel.png` whenever FILE changes |

## Live bench

Two terminals. In the first, the bench watching the file `panel_live.js`
writes. `--init` lets Ctrl-C reach it (PID 1 in a container ignores SIGINT
without a handler of its own):

```sh
docker run --rm -it --init --platform linux/amd64 --user "$(id -u):$(id -g)" \
  -v "$PWD:/work" -v "$PWD/out:/out" -w /work/native/fullmap-map fullmap-build \
  sh -c 'make -j4 BUILD=build-docker panel-bench &&
         build-docker/host/panel_bench --profile vehicles/G20.conf \
           --watch /out/bc-live.txt --out /out 2>/out/panel_bench.log'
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
- the panel, reloaded when `panel.png` changes.

`panel_live.js` options: `--out DIR` (default `out/` at the repository
root), `--port` (8090), `--page` (the starting page, `trip`). It listens on
127.0.0.1 only.

### How the parts talk

```
browser --POST JSON--> panel_live.js --writes--> out/bc-live.txt
   ^                                                   |
   |  GET /state every 300 ms              panel_bench --watch polls it
   |                                       (inode, size, mtime) every 100 ms
   +--GET /panel.png <-- out/panel.png <--writes-------+
```

- `POST /press {"mode","hold","delay"}`, `POST /page {"name"}` and
  `POST /data {...}` call `onStalk`, `selectPage` and `updateData`.
- Each emit writes `bc-live.txt` atomically (temporary file, then rename),
  as `bc_feed.js` writes `/dev/shm/fullmap-map-bc`.
- `panel_bench` reads it with `bc_read_shared`, runs the feed and the
  service for `--settle` ms and replaces `panel.png` whole.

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
