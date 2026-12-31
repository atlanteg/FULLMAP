# Changelog

## Unreleased

## 3.1.29

- Отправка разработчику использует диагностический архив до 48 КиБ. Полная выгрузка доступна через «Сохранить журналы».
- Send a diagnostic archive of up to 48 KiB. Use Save logs to export the full archive.

## 3.1.28

- Send a fresh diagnostic archive and the vehicle VIN to the developer from the Logs page when a support server is configured.
- Возобновляемая отправка журналов короткими HTTPS-запросами с очередью на диске и резервным адресом.

## 3.1.27

- Добавлены подсказки для проверки полного экрана выбранным движком. Меню показывает, когда перейти в полноэкранный вид, когда перезапустить МГУ и чем закончилась попытка.
- Guide drivers through one fullscreen check for the selected renderer and show the result in FULLMAP.

## 3.1.26

- Поднята полноэкранная карточка БК «Поездка» вместе со строкой общего пробега (ODO).
- Move the fullscreen Trip computer card up, including the ODO row.

## 3.1.25

- Add an optional test setting for the soft edge of an offset map when using the ID7 renderer without a bitmap mask. It applies the next time FULLMAP starts.

## 3.1.24

- Zoom the map from 100% to 160% on a compact ID7 HUD while keeping its map area and guidance cards in place.
- Adjust the cluster turn card from 75% to 150% and preview its size in the Widgets menu. The driver profile remembers the size.
- Add an optional BMW F40 profile with its own map contour and a map-only 480×240 HUD.
- Reuse the media widget's background and artwork when its playback position changes.

## 3.1.23

- On compatible ID7 clusters, suggest either alternative renderer when fullscreen is selected, the Normal renderer is active and fullscreen protection has locked the panel.
- Remember observed fullscreen results for each ID7 renderer. Record stable verified rendering after 30 seconds or a guarded link loss after a verified presentation, and show the last result in the renderer menu.

## 3.1.22

- Add an ID7 fullscreen renderer setting with the current renderer by default, the 3.1.15 shaders, and a parametric contour without a bitmap mask. The choice applies the next time FULLMAP starts and preserves fullscreen protection.

## 3.1.21

- Require the official shared cluster-render 0.11.1 or later for the Dcsm2
  fix that matches replies to their original requests after a loss or delay.

## 3.1.20

- Pause CarPlay recovery requests while neither the cluster nor HUD needs the map.
- Show separate statuses for waiting for the phone and waiting for the display.
- Keep the shared renderer's protection in effect during a fullscreen retry and
  offer Standard view where the instrument cluster provides a standard map slot.
- Include renderer loader failures, scene timeouts and undecoded Dcsm2 events
  in the diagnostic summary. Retain renderer events from the saved file log
  when the current-boot journal has no matching entry.

## 3.1.19

- **Retry fullscreen** schedules one protected attempt for the next head-unit boot. A lost cluster link locks fullscreen again.

## 3.1.18

- A fresh install starts in Standard. View changes that need a different layer take effect after restart.
- Fullscreen waits for Dcsm2. If the link resets while FULLMAP is presenting the fullscreen map, it releases its layers and records a fullscreen lock for the next start.
- The map service has a three-start limit per minute. The fullscreen lock is included in the diagnostic archive.
- Corrected Celsius tyre temperature readings.

## 3.1.17

- «Больше карты» меняет контур существующего полноэкранного слоя. Если выбранному виду нужен другой слой, настройка применяется при следующем запуске карты на приборке.
- В полноэкранной карточке БК «Поездка» появился общий пробег автомобиля (ODO).
- More map updates the existing fullscreen layer. If the selected view needs a different layer, it takes effect the next time the cluster map starts.
- The fullscreen Trip card now shows the car's total mileage (ODO).

## 3.1.16

- Show a restart warning when the installed map engine takes effect at the next head-unit start.

## 3.1.15

- Retry the CarPlay map stream when the first frame does not arrive after the alternate display connects.

## 3.1.14

- Архив диагностики включает журнал службы скорости BMW и её состояние, чтобы можно было разобрать задержку показаний после запуска.
- Diagnostic archives include the BMW speed reader's journal and status to help diagnose delayed readings after startup.

## 3.1.13

- В режиме «Больше карты» затемнение под знаком ограничения переключается на существующем слое карты.
- In More map, speed limit sign dimming updates the existing map layer.
- После расходомера кнопка BC показывает пустой экран. Следующее нажатие возвращает поездку.
- After the consumption widget, BC hides the right-hand card. The next press returns to Trip.
- Обработка BC отсекает запоздавший дубль короткого нажатия. Архив показывает, какой виджет восстановился при запуске и почему он переключился.
- BC ignores a late duplicate of a short press. Diagnostic archives show which widget was restored and why it changed.

## 3.1.12

- В диагностическом архиве появились события смены вида карты с состоянием слоя, первым кадром и доступностью Dcsm2.
- Diagnostic archives now trace map view changes, including layer status, first frame submission and Dcsm2 availability.

## 3.1.11

- Add a per-driver switch for map dimming behind the speed limit sign in Soft edge and More map.
- Keep average consumption inside the widget, lighten its border, and show the unit on one line.
- Ease the fuel consumption arc between readings, follow the live value with a red marker, and show `30+` above the scale limit.

## 3.1.10

- Keep L/100 km on mild hybrids when the vehicle reports only power, charge, or regeneration data.
- Preserve the saved right widget at startup and switch it only on a fresh BC press.

## 3.1.9

- Keep fresh vehicle-speed readings ahead of fallback values and ignore late replies after a stop.
- Add a small feathered cutout around the M emblem in all three ID7 fullscreen views.

## 3.1.8

- Continue installing through Store when only a stale Maps on Cluster registry entry remains.
- Report which legacy map components must be removed when the previous installation is still active.
- Bring the map closer to the speedometer's 40 mark and soften its edge near 60 and 100.

## 3.1.7

- Make the HUD slider resize the compact map while keeping guidance cards anchored.
- Smooth the lower ID7 fullscreen map edge around the vehicle marker and clear the 40 speedometer marking.

## 3.1.6

- Save separate 100, 120, 140 and 160% zoom settings for Classic and fullscreen in each driver profile.
- Add a display option for the instrument cluster and HUD together.
- Smooth the lower fullscreen edge around the vehicle marker and improve clearance at the lower left speedometer markings.
- Adjust the speed widget digit proportions to match the stock readout more closely.

## 3.1.5

- Update the FULLMAP icon with transparency and smooth edges.
- Add per-driver zoom to Classic and keep the HUD map and guidance together after changing their position or rebuilding the layer.
- Let Store updates set aside a confirmed stale link from the old map engine.

## 3.1.4

- Save language, map layout and colours, widgets, the last BC selection and HUD settings per iDrive profile, including Guest.
- Keep existing settings on upgrade and restore each driver's choices when their profile becomes active.
- Keep personal choices when a driver temporarily uses shared settings.

## 3.1.3

- Soften the lower map edge on both sides of the vehicle marker in Fullscreen with map extension.
- Redraw widgets when their visible data changes and reuse the blurred album cover.
- Restore HUD controls for simultaneous displays and fix the cluster map colour picker.
- Preserve saved settings in older driver profiles.
- Add a new FULLMAP icon to the iDrive menu and Store.

## 3.1.2

- Reuse the retained fullscreen frame for widget updates.
- Stabilize right-edge padding detection across consecutive frames in fullscreen and Classic.

## 3.1.1

- Add opt-in USB export for saved FULLMAP log archives and a rolling live journal.
- Localize the Classic display mode and use Widgets and View & settings in the menu.
- Honor the Classic map frame deadline with HUD disabled.
- Bound driver-assistance icon rasterization to the polygon extents.
- Clean up the temporary archive when a log save is interrupted.

## 3.1.0

- Choose the language of FULLMAP settings and cards manually or inherit the iDrive language.
- Add Macedonian, Serbian, German, Hebrew, Arabic, French, Mandarin Chinese, Hindi, Spanish, Portuguese, Japanese and Turkish.
- Prepare the translated card text at build time, including connected Arabic and Devanagari letters and right-to-left text.

## 3.0.5

- Add an optional fullscreen map extension for the matching ID7 layout, with a tapered right edge and clearance for the speed-limit sign and vehicle marker.
- Add an About page to settings with the FULLMAP version and the Enhanced by Atlant credit.

## 3.0.4

- Add a separate fullscreen style that softens the lower edge around the stock speed-limit preview.

## 3.0.3

- Advertise a 1920×720 CarPlay cluster view. On the tested ID7, Yandex Maps centres the vehicle marker in fullscreen and CLASSIC.

## 3.0.2

- Added CLASSIC, which shows the phone map in the original instrument-cluster map slot.
- In fullscreen and CLASSIC, remove a solid dark right-hand margin from the source map when it matches the recorded padding.

## 3.0.1

The red overspeed glow is off by default. The switch under General takes
effect immediately and saves the choice across restarts. Fullscreen map
placement and the standard BMW speed-limit warnings are unchanged.

## 2.0.1

FullView works straight after a store install, with no car to pick. The
tool now ships `fullview_profile` pointing at `ID7.conf` — the universal
iDrive 7 profile carrying the real-car calibrated G08 geometry — and
`fullview_mode = auto`. Before, the pointer shipped empty and the mode
`off`, and only `fullview-profile.sh install` ever wrote it, which the
store flow does not run: a fresh install fell back to the built-in
rectangle and the app reported the car as not recognised. The default is
a path into the component's own `current/vehicles/`, because
`fullview_dir` is the persistent directory only that script populates;
it therefore also follows the installed version instead of keeping an old
copy. The profile reports the platform (`ID7`), not a guessed chassis.
The per-car profiles stay as optional overrides. `fullview-profile.sh
remove` now writes `fullview_profile = none`, and an empty or `none`
pointer forces the stock map even when the app remembers a panel mode, so
the rollback is reliable. The factory speed readout's window moved up
10 px to clear the digits in both Normal and Sport.

## 2.0.0

Start of the 2.0 line. The app, fullmap-map and fullmap-render all
carry 2.0.0, so a self-hosted store release is never pulled back to a 0.x
build from the default source. Every iDrive 7 profile (G05, G08, G20, G28,
G30, G38) now shares the real-car calibrated G08 panel geometry: the
1504x520 quad at 217,87, the feathered alpha silhouette and centre-crop
fit. The silhouette mask ships with the tool, so a fresh install gets the
shape without a manual copy. Profiles other than G08 still need a real-car
check before the fleet marks them verified.
## 0.6.8

A plainer description in the Store: on supported cars the map turns on by
itself after you install the app and restart the head unit.

## 0.6.7

Keep HUD map over BMW's pop-ups, a checkbox in HUD. Unticked, the default,
the HUD map steps aside while BMW's HUD media and list pop-ups show, such
as the media source list, and comes back after they go; it
never steps aside for route guidance. Ticked, it stays shown over them.
Kept for the next start, and per driver profile with Own settings for this
driver.

## 0.6.6

Show on gets **Off**: the map leaves the cluster
and the HUD at once and BMW's own content comes back, with no CarPlay or
Android Auto reconnect and no restart, for a phone that keeps sending its
map after the route ends. Cluster, HUD or both again shows the map with
the phone's next frame. Kept for the next start, and per driver profile
with Own settings for this driver. While Off, the HUD's size and position
and Hide BMW's turn box are greyed.

## 0.6.5

The Store shows the app's icon while it is not installed.

## 0.6.4

Map settings per driver profile, after eroobeeroo's #41. Show on, the HUD
map's size and its position stay shared by every driver profile; Own
settings for this driver, a checkbox under Show on, gives the profile in
use its own copy, which the head unit switches to with the profile.
Unticked, the profile uses the shared settings again. Greyed while no
driver profile is detected.

## 0.6.3

The same app, built by the release that sets its version. Nothing changes
on the car.

## 0.6.2

The app's tile keeps its name in the Apps menu after the app manager stops
the app: the tile shows the name and icon the app manager gives it.

## 0.6.1

Android Auto's Patch is offered on an `Untested version` too, and patches
it; an install leaves such a version as it is. While Android Auto reports
any other conflict, Zoom out, Zoom in and Hide phone's turn card are greyed
and its Status names the conflict (`Changed by another tool`, `Not
supported on this car`, `Unavailable`), also while it is patched.

Remove patch, for CarPlay and Android Auto, is offered whenever something
of the patch is on disk, also while it waits for a restart (`Patched after
restart`). A patch waiting over the original is removed at once and the
Status reads `Not patched`; one waiting over a running patch leaves a
removal that waits too (`Removed after restart`). Requires
fullmap-map 0.9.1, which finds Android Auto's edit sites in any aapd
build, undoes the proven builds without their backups, and refuses a
removal of the tool while an edit of its own is left.

## 0.6.0

The map on the HUD, contributed by eroobeeroo and wesleyredhat. Show on, a
drop-down in General, chooses where the map shows: Cluster (the default),
HUD (experimental) or Cluster and HUD (experimental); with both the HUD uses
up to half the upload bandwidth, only what it needs. With the map not on
the cluster, `Cluster map: Off` and the Hide BMW's turn box checkbox is
greyed. A HUD section: `HUD map: …`, the Size slider (5 %
a step from 30 % to 85 %) and `Position: …` with Move left, Move right, Move
up, Move down and Centre, greyed while the HUD is off, and while the
cluster renderer keeps it off after errors (`HUD map: Disabled after
errors`). The settings take effect at once and are kept for the next
start, in a file of their own that fullmap-map 0.8 does not read, so
going back to it keeps working. These rows are in the head unit's display language, as is the rest
of the page. Requires fullmap-map 0.9.0.

The page's sections: General first, then HUD, CarPlay, Android Auto.
Restart head unit and its Restart row are the page's last rows, so nothing
above them moves when they show.

CarPlay's section shows `CarPlay Wi-Fi: 5 GHz` or `CarPlay Wi-Fi: 2.4 GHz`
while CarPlay runs over Wi-Fi and fullmap-map knows the band. On 2.4
GHz a line under it says `Audio may cut out. On your iPhone, turn Wi-Fi off
and on.` Saved logs include CarPlay's Wi-Fi band, the Wi-Fi interfaces'
counters and the kernel's Wi-Fi connection lines.

## 0.5.7

The map's capture starts at boot after the head unit's media bus is up,
ordered after BMW's own media services and never holding any of them up.
Requires fullmap-map 0.8.6.

## 0.5.6

When boot recovery removed a patch because the head unit kept restarting
with it, its Status row reads `Removed — head unit kept restarting`, in the
display language, also with part of the patch left, until its Patch button
applies the patch again. On a head unit that refuses the tool, `Not
supported on this car` comes first. Requires fullmap-map 0.8.5.

## 0.5.5

On a HIGH F car where fullmap-map 0.8.2 removed the patch at boot, the
update puts it back by itself: the app shows `Status: Patched after
restart`, and the map returns at the next head-unit start or drive.
Requires fullmap-map 0.8.4.

## 0.5.4

HIGH F head units are supported again, as every variant is; only a head
unit whose variant cannot be read shows `Not supported on this car`.
Requires fullmap-map 0.8.3.

## 0.5.3

Every word on both pages, and the tile's name, in the head unit's display
language: each language the iDrive 7 HMI offers, English where a language
has no translation. A change of the display language shows at once. Values
from the tools (reasons, addresses, numbers) are shown as they are.

## 0.5.2

On a head unit that refuses the tool (HIGH F, or a variant it cannot
read), CarPlay and Android Auto both read `Status: Not supported on this
car`, also while a patch from before is on disk or an apply of it waits
for the next start, which boot recovery turns into a restore; Restart head
unit stays offered while one is needed. Neither Patch button, Zoom out,
Zoom in nor the turn card checkbox is offered there; Remove patch stays.
`Cluster map: Unavailable` while the tool reports itself unsupported, and
the Hide BMW's turn box row is greyed. Requires fullmap-map 0.8.2.

## 0.5.1

The main page in three sections under header rows. CarPlay and Android Auto
have the same rows with the same words: `Status: …`, Patch and Remove
patch; Android Auto adds Zoom (`Zoom: 170 dpi`), Zoom out, Zoom in and the
Hide phone's turn card checkbox. General: `Cluster map: …` (the map the
shared render draws for either phone), the Hide BMW's turn box checkbox,
Logs, and Restart head unit with its `Restart: …` row. Info rows read
`Name: Value`; on/off settings are `Hide …` checkboxes; `(after restart)`
marks a value that waits for the next head-unit start. Both Status rows
use one set of words (`Patched`, `Not patched`, `Patching…`, `Patched after
restart`, `Failed`, `Not supported on this car`, …). Rows stay in place and
are greyed when they cannot act; while any change runs, every change in
both sections is greyed. Restart head unit, the last row, shows only while
a change waits for a restart; its row says when it failed, why, and when
the 10-minute limit allows the next. The log lines and the setup line are
off the main page; Start capture is on the Logs page. Restart head unit
asks the Node State Manager for a normal restart. Requires
fullmap-map 0.8.1.

## 0.5.0

Android Auto next to CarPlay: a line with its state (patched and its
density, off, pending, not supported on this car, untested aapd build),
Enable Android Auto, Disable Android Auto, Zoom out and Zoom in for the
density, and Hide turn card / Show turn card. Restart head unit also
activates a pending Android Auto change. Requires fullmap-map 0.8.0.

## 0.4.4

Hide BMW turn box: a checkbox on the main page. Ticked (the default), BMW's
own CarPlay turn-by-turn box on the cluster stays hidden while the Waze map
shows; unticked, it shows. The choice takes effect at once and is kept
across restarts and updates. While the cluster renderer keeps the box shown
(its mapping guard), the checkbox is greyed and labelled unavailable.
Requires fullmap-map 0.7.13.

## 0.4.3

A Logs page: Save logs saves an archive of the tools' logs, the journal
lines they keep and their status, and a phone on the car's Wi-Fi hotspot
downloads the saved archives from the address the page shows, as text and as
a QR code. Requires fullmap-map 0.7.11.

## 0.4.1

While CarPlay's stream is live but shows no map, the status says why, from
fullmap-map 0.7.2 on: "Stream lost — reconnect CarPlay", or "Stream
lost — restarting CarPlay" where the tool restarts CarPlay itself.

## 0.4.0

The page says to set Instrument cluster > Central display area to Map view:
the Waze map replaces the stock map while CarPlay streams it, and the stock
map is back when the stream ends or freezes. A frozen stream shows "Map
frozen — reconnect CarPlay". Requires fullmap-map 0.6.0.

## 0.3.1

The page says to set Instrument cluster > Central display area to Off: with
Map view, Route preview or Assisted Driving View there, the cluster shows its
own content in the centre instead of the map.

## 0.3.0

Installing the app from the Store installs the Waze tool and the cluster
renderer too. The tool writes the CarPlay patch as it installs, without
restarting CarPlay; until the next head-unit start the app shows "Patch
pending — reboot to activate". Enable map appears only when the patch is
off, unknown or out of date, Disable map only when it is on. When the install
leaves CarPlay unpatched (an unknown CarPlay build, or another tool starting
CarPlay), the app says why and offers Enable map. The Store can remove the
app and then the Waze tool, which restores CarPlay.

## 0.2.11

When a patch change waits for the next head-unit start, the app says so and
offers a Restart head unit button. A boot recovery service restores the
original CarPlay binary after repeated failed starts with the patch.

## 0.2.10

The map appears on the cluster by itself when CarPlay streams it and goes
away when the stream stops; there is no Show or Stop button. Disable map
turns the feature off.

## 0.2.9

Enable map sets the area where the phone places its guidance, so Waze's
next-turn banner stays visible between the gauges. Units patched with a
full-frame area are prompted to update.

## 0.2.8

The map is drawn in the cluster's native map area (1088x480), under the
gauges. Units patched at another size are prompted to Enable map again.

## 0.2.7

Enable map applies a single patch configuration, including the size the
phone renders the map at. Units on another panel setting are prompted to
update.

## 0.2.6

Enable map uses a single capture path; the capture mode row is removed.
Capture logs has its own button.

## 0.2.5

The status line reads "Patch state unknown — enable the map" until the patch
daemon reports, so the page opens cleanly.

## 0.2.4

After Enable map, the cluster stream starts with the CarPlay session. A patch
waiting for the next head-unit start reads "Patch pending — …".

## 0.2.3

The diagnostic capture window is up to 5 minutes.

## 0.2.2

Capture mode offers a UDP stream sink.

## 0.2.1

Capture logs: a bounded DLT capture, with its status and an early stop.

## 0.2.0

A capture mode choice for Enable map.

## 0.1.0

First release: a page to apply and revert the CarPlay patch, show and stop
the map on the cluster, and read both tools' logs.
