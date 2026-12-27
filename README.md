# FULLMAP

[English](#english) · [Русский](#русский) · [العربية](docs/LANGUAGES.md#fullmap-ar) · [Čeština](docs/LANGUAGES.md#fullmap-cs) · [Dansk](docs/LANGUAGES.md#fullmap-da) · [Deutsch](docs/LANGUAGES.md#fullmap-de) · [Ελληνικά](docs/LANGUAGES.md#fullmap-el) · [Español (España)](docs/LANGUAGES.md#fullmap-es) · [Español (EE. UU.)](docs/LANGUAGES.md#fullmap-es-us)

[Suomi](docs/LANGUAGES.md#fullmap-fi) · [Français (France)](docs/LANGUAGES.md#fullmap-fr) · [Français (Canada)](docs/LANGUAGES.md#fullmap-fr-ca) · [עברית](docs/LANGUAGES.md#fullmap-he) · [हिन्दी](docs/LANGUAGES.md#fullmap-hi) · [Magyar](docs/LANGUAGES.md#fullmap-hu) · [Bahasa Indonesia](docs/LANGUAGES.md#fullmap-id) · [Italiano](docs/LANGUAGES.md#fullmap-it) · [日本語](docs/LANGUAGES.md#fullmap-ja)

[한국어](docs/LANGUAGES.md#fullmap-ko) · [Македонски](docs/LANGUAGES.md#fullmap-mk) · [Norsk bokmål](docs/LANGUAGES.md#fullmap-nb) · [Nederlands](docs/LANGUAGES.md#fullmap-nl) · [Polski](docs/LANGUAGES.md#fullmap-pl) · [Português (Portugal)](docs/LANGUAGES.md#fullmap-pt) · [Português (Brasil)](docs/LANGUAGES.md#fullmap-pt-br) · [Română](docs/LANGUAGES.md#fullmap-ro) · [Slovenčina](docs/LANGUAGES.md#fullmap-sk)

[Slovenščina](docs/LANGUAGES.md#fullmap-sl) · [Српски](docs/LANGUAGES.md#fullmap-sr) · [Svenska](docs/LANGUAGES.md#fullmap-sv) · [ไทย](docs/LANGUAGES.md#fullmap-th) · [Türkçe](docs/LANGUAGES.md#fullmap-tr) · [Українська](docs/LANGUAGES.md#fullmap-uk) · [Tiếng Việt](docs/LANGUAGES.md#fullmap-vi) · [简体中文](docs/LANGUAGES.md#fullmap-zh-cn) · [繁體中文](docs/LANGUAGES.md#fullmap-zh-tw)

## English

**Enhanced by Atlant.** CarPlay and Android Auto maps for iDrive 7 instrument
clusters. FULLMAP adds fullscreen styles, Classic, configurable widgets and Store
updates. The main display modes have been tested.

In Store, open **Sources → Add source**, enter `atlanteg/FULLMAP`, and select
**Releases**. The source also lists Telebimmer, a separate service with its own
licence: [telebimmer.com](https://telebimmer.com).

### What's new in 3.1.23

- **Fullscreen renderer** shows the last observed result for each ID7 renderer.
  FULLMAP records sustained, confirmed fullscreen display or a link loss
  that triggered protection after the map was shown. The driver chooses the
  renderer and **Normal** remains the default.

### What's new in 3.1.22

- On compatible ID7 clusters, **View & settings → Fullscreen renderer** offers
  **Normal** (default), **Option 2: previous shaders**, and **Option 3: no bitmap mask**.
  The choice takes effect the next time the FULLMAP service starts. Fullscreen
  protection still controls retry attempts.

### What's new in 3.1.21

- Store requires the shared `cluster-render` 0.11.1 or later for FULLMAP.
  This release of the renderer matches Dcsm2 replies to their own requests
  even when a reply is lost or delayed.

### What's new in 3.1.20

- FULLMAP pauses CarPlay recovery requests when neither display needs the map.
- The menu distinguishes waiting for a map frame from waiting for the display
  to show it. Saved logs identify renderer startup, scene and Dcsm2 failures.
- Fullscreen recovery honours the shared renderer's protection. Standard view
  is available after a fullscreen lock when the car has a standard map slot.

### What's new in 3.1.19

- If fullscreen was blocked, select a fullscreen view and use **Retry fullscreen**
  under **View & settings**. Restart the head unit to allow one attempt. A
  renewed loss of the cluster connection locks fullscreen again.

### What's new in 3.1.18

- Fresh installations start in Standard view. A change such as Classic to
  fullscreen that needs another layer takes effect after restarting the head unit.
- Fullscreen waits for a stable instrument cluster connection. If the link
  resets while FULLMAP is showing the fullscreen map, protection releases
  its layers and keeps fullscreen disabled across restarts. Standard and
  Classic remain available.
- Corrected tyre temperature readings in Celsius.

### What's new in 3.1.17

- More map changes the edge of the existing fullscreen layer. A view that
  needs a different layer takes effect the next time the cluster map starts.
- The fullscreen Trip card shows the car's total mileage (ODO) when available.

### What's new in 3.1.16

- FULLMAP shows a restart warning when the installed map engine is waiting
  for the next head-unit start after an update.

### What's new in 3.1.15

- FULLMAP retries the CarPlay map stream if the alternate display connects
  and the first map frame does not arrive.

### What's new in 3.1.14

- Diagnostic archives include the BMW speed reader's boot journal and status.
  These help trace delays before the first speed reading after startup.

### What's new in 3.1.13

- In More map, speed limit sign dimming updates the existing map layer.
- After the consumption widget, BC hides the right-hand card. The next press
  returns to Trip.
- BC ignores a late duplicate of a short press. Logs show which widget was
  restored and why it changed.

### What's new in 3.1.12

- Diagnostic archives trace map view changes, linking each request to the
  first frame submission, layer status, and Dcsm2 availability. Monotonic
  timestamps match renderer logs even when the MGU clock is wrong.

### What's new in 3.1.11

- Turn off map dimming behind the speed limit sign under View & settings.
  The choice is saved per driver and applies to Soft edge and More map.
- The consumption widget keeps the average inside the card, shows the unit on
  one line, and eases the arc between readings. A red marker follows live fuel
  consumption on the silver-grey arc. The readout shows `30+` above the scale limit.

### What's new in 3.1.10

- The consumption widget keeps the L/100 km scale on mild hybrids that
  report only drive power, battery charge, or regeneration data.
- FULLMAP restores the right widget from the driver profile. The initial BC
  button state no longer switches Media to the consumption widget.

### What's new in 3.1.9

- The speed widget uses fresh vehicle readings and ignores late replies
  that would bring back the previous speed after stopping.
- A small feathered cutout clears the M emblem at the top of the cluster
  in all three ID7 fullscreen views.

### What's new in 3.1.8

- Store installation can proceed when only a stale Maps on Cluster registry
  entry remains. If the previous installation is still active, Store
  explains which components to remove before migrating.
- The map sits closer to the 40 mark and fades slightly near 60 and 100.

### What's new in 3.1.7

- The size slider resizes the compact HUD map while the guidance cards
  stay in place.
- On compatible ID7 clusters, the bottom map edge blends more smoothly on
  both sides of the vehicle marker and clears the 40 mark on the speedometer.

### What's new in 3.1.6

- Classic and fullscreen offer 100, 120, 140 and 160% zoom. Each view keeps
  its own zoom in the driver profile.
- Select **Map mode + HUD** under **Show on** to display the map on both.
- The fullscreen map blends more smoothly below the vehicle marker and
  fades near the lower speedometer markings on the left.
- The speed widget digits more closely match the proportions of the stock
  digital speed readout.

### What's new in 3.1.5

- A new FULLMAP icon with a transparent background and smooth edges for iDrive and Store.
- Classic can zoom to 110, 120 or 130%. Each driver profile keeps its zoom.
- HUD map and guidance positions persist when the renderer rebuilds the layer.
- A regular Store update sets aside a confirmed stale link from the old map engine.
  The shared renderer for TurnView stays in place.

### What's new in 3.1.4

- Each iDrive profile, including Guest, saves its own FULLMAP language, map
  layout and colours, widgets, last BC selection and HUD settings.
- The update carries over existing driver settings automatically. A new
  profile starts with a copy of the shared settings.
- Use **Own settings for this driver** to switch between shared and personal
  settings.

### What's new in 3.1.3

- **Fullscreen with map extension** softens the lower map edge on both sides
  of the vehicle marker.
- Widgets redraw when their visible data changes and reuse blurred album artwork.
- HUD controls work with the map on both displays. The map colour picker and
  loading settings from older driver profiles were fixed.
- FULLMAP has its own icon in the iDrive menu and Store.

### What's new in 3.1.2

- Fullscreen widgets reuse the retained map frame.
- Small changes in the width of empty padding at the right edge no longer
  shift the map in fullscreen or Classic.

### What's new in 3.1.1

- **Logs → Logs to USB** copies saved FULLMAP archives into the
  `FULLMAP-logs` folder on a connected USB drive and appends the live journal
  to a separate file. The option is off by default.
- The menu uses **Widgets** and **View & settings**. **Classic** is localized.
- Classic picks up ready frames faster when HUD is off. Driver-assistance
  icons are rendered only in the areas they occupy.

See the [roadmap](ROADMAP.md) for further performance and display work.

### What's new in 3.1.0

Use **FULLMAP language** to follow iDrive or select the language of the menu
and cluster widgets. Macedonian, Serbian, German, Hebrew, Arabic, French,
Mandarin Chinese, Hindi, Spanish, Portuguese, Japanese and Turkish join
Russian and English.

### What's new in 3.0.5

**View & diagnostics** adds **Fullscreen with map extension**. On compatible
ID7 layouts, it extends the map colours along the bottom edge, blends them
smoothly on the right, and leaves room for the red sign and vehicle marker.
The **About** page shows the installed version and **Enhanced by Atlant** credit.

### What's new in 3.0.4

**View & diagnostics** adds **Fullscreen with soft edge**. It extends the
map slightly farther down while a transparent blend on the left keeps the
factory upcoming speed-limit warning visible. The chosen view is saved.

### What's new in 3.0.3

FULLMAP reports a 1920×720 cluster area to CarPlay. On the tested iDrive 7
vehicle, Yandex Maps centres the vehicle marker horizontally in fullscreen
and Classic. After updating, restart the MGU so CarPlay can send the new
dimensions to the iPhone. The decoding format and protection against empty
padding remain in place.

### What's new in 3.0.2

**Classic** displays the map in the factory 1088×480 area. FULLMAP remembers
the choice between Classic and fullscreen. Both modes automatically crop
solid right-edge padding when it comes from the phone's frame.

### What's new in 3.0.1

The red overspeed glow is off by default. **General → Overspeed glow**
changes the setting immediately and remembers the choice across restarts.
Fullscreen maps remain available.

### What's new in 3.0.0

- FULLMAP uses its own app and engine IDs, `atlanteg_fullmap` and
  `fullmap-map`, along with separate services, state paths and OAP UUIDs.
  Updates to older map packages can no longer replace FULLMAP. It uses the
  official shared `cluster-render`.
- The digital speed widget uses wide, upright white digits, a white unit
  label and a thin underline. Digits stay the same size from 0 to 999.
  A stale or missing reading displays as `--`.
- One bilingual package offers **General → FULLMAP card language → Auto
  (iDrive) / Russian / English**, just below **Show on**.
- Auto follows iDrive when the app opens and while it remains connected.
  Other iDrive languages fall back to English. Until the language is read,
  FULLMAP uses the saved choice. A fresh installation starts in Russian.
- The language choice is stored in
  `/var/opt/fullmap-map/state/fullmap-language`, outside the versioned package.
  Switching languages takes effect without restarting the MGU.
- TPMS displays `бар` / `bar` and temperatures in `°C`. The four
  wheel-position abbreviations were removed. Warnings and wheel highlights
  remain visible.

The phone app supplies the map, street names and spoken directions.

### Store source and updates

Add `atlanteg/FULLMAP` through **Store → Sources → Add source** and select
**Releases**. The public source reads `catalog.json` from the `catalog`
release without a GitHub login. Store verifies each archive's size and SHA-256.
**FULLMAP (`atlanteg_fullmap`)** uses **`fullmap-map`** at the same version.
Add the [official `robertnisipeanu/idrive-apps` source](https://github.com/robertnisipeanu/idrive-apps)
on the **Releases** channel so Store can resolve **`cluster-render` 0.11.1 or
later**. The official source supplies the shared renderer.

New 3.x versions appear during Store's regular source checks. Select
**Update** or **Installed → Update all** alongside apps from other sources.
Store installs updates after you select them.

Installing through Store on the MGU requires access to GitHub. Installation
from a PC is a separate option. An older Windows Recovery build keeps its
bundled AuraMap version when you add the Store source.

### Migrating from older cluster maps, AuraMap or FULLMAP 2.2.0

FULLMAP 2.2.0 used `robertn_waze_cluster`, `waze-on-cluster` and
`cluster-render`. Moving to 3.0.0 requires a one-time migration. Back up the
settings, check dependencies and remove the previous map app through its
installer. FULLMAP requires the official `cluster-render`. TurnView is optional
and can use the same renderer. If an AuraMap or FULLMAP 2.2 renderer fork is
installed, check its dependencies before switching to the official renderer.

One official renderer serves the cluster. Clients use
`/dev/shm/cluster-render/render.sock` and share the existing RAMSES scene IDs.
The installer blocks a conflicting older map engine. Complete the migration
once, then use Store for later 3.x updates.

The installer can back up a dangling `waze-on-cluster/current` link. If only
the old MainApp registry entry remains, installation continues after checking
the app files, package records and services. If the legacy maps are still
installed, remove **Maps on Cluster** and, if present, its `waze-on-cluster`
engine through Store. Keep `cluster-render` and retry installing FULLMAP.

FULLMAP yields the cluster when TurnView requests it and restores the
selected map view when TurnView closes. HUD output is controlled separately.
FULLMAP supplies a custom mask shader through the shared renderer's layer
and texture API.

Compatibility depends on the CarPlay or Android Auto firmware version. If
CarPlay reports an unsupported version, check the specific firmware.
FULLMAP supports iDrive 7.

### Source, build and testing

[Build instructions](BUILD_FULLMAP.md) · [Testing](TESTING_FULLMAP.md)
· [Upstream history](UPSTREAM.md) · [Original guide](README_UPSTREAM.md).

The testing guide describes local checks and their coverage. Display,
audio and behaviour can also be checked after installation.

### Credits and licence

Robert Nisipeanu and other upstream contributors wrote the original apps
and renderer. FullView/AuraMap is by daiyixiao and the FullView contributors.
atlanteg and contributors enhanced FULLMAP. Original notices are retained.
The code is [GPL-3.0-or-later](LICENSE). Noto Sans and Russo One use
[SIL OFL 1.1](native/fullmap-map/NotoSans-OFL.txt) and
[SIL OFL 1.1](native/fullmap-map/RussoOne-OFL.txt), respectively.
FULLMAP is an independent community fork.

Telebimmer (app 0.1.1 and later) is not part of FULLMAP, and this licence does
not apply to it. © Davidovski GmbH, Switzerland. All rights reserved.

## Русский

**Enhanced by Atlant.** Карты CarPlay и Android Auto на приборной панели BMW
iDrive 7. В FULLMAP доработаны полноэкранные виды и виджеты, добавлены классический режим
и обновления через Store. Основные режимы протестированы.

В Store откройте **Источники → Добавить источник**, введите
`atlanteg/FULLMAP` и выберите **Releases**. В источнике есть и Telebimmer —
отдельный сервис со своей лицензией: [telebimmer.com](https://telebimmer.com).

### Что изменено в 3.1.23

- В разделе **Движок полного экрана** виден последний результат каждого
  варианта ID7. FULLMAP запоминает подтверждённый стабильный показ или обрыв
  связи, после которого сработала защита. Движок выбирает водитель.
  По умолчанию используется **Обычный**.

### Что изменено в 3.1.22

- На совместимых приборках ID7 в разделе **Вид и настройки → Движок полного экрана**
  доступны **Обычный** (по умолчанию), **Вариант2: прежние шейдеры** и
  **Вариант3: без растровой маски**. Выбор применяется при следующем запуске службы
  FULLMAP. Повторную попытку полного экрана по-прежнему контролирует защита.

### Что изменено в 3.1.21

- Для FULLMAP в Store требуется общий `cluster-render` 0.11.1 или новее.
  В этой версии рендерер сопоставляет ответы Dcsm2 с их запросами при потере
  или задержке ответа.

### Что изменено в 3.1.20

- FULLMAP приостанавливает запросы восстановления CarPlay, когда карта не
  нужна ни приборке, ни HUD.
- Меню различает ожидание кадра от телефона и ожидание показа на дисплее.
  В журналах видны сбои запуска рендерера, показа сцены и разбора событий Dcsm2.
- Повторный запуск полного экрана учитывает защиту общего рендерера. После
  блокировки доступен «Стандартный вид», если у приборки есть штатный слот карты.

### Что изменено в 3.1.19

- Если защита заблокировала полный экран, выберите полноэкранный вид и нажмите
  **«Повторить запуск полного экрана»** в разделе **«Вид и настройки»**.
  Перезапустите МГУ для одной попытки. Если связь с приборкой снова пропадёт,
  защита повторно заблокирует полный экран.

### Что изменено в 3.1.18

- При первой установке включается «Стандартный вид». Если для перехода,
  например из «Классического» в полный экран, нужен другой слой, выбранный
  вид применяется после перезапуска МГУ.
- Полноэкранная карта ждёт устойчивой связи с приборкой. При сбросе связи
  FULLMAP освобождает свои слои и блокирует повторное включение полного
  экрана после перезапуска. «Стандартный» и «Классический» виды доступны.
- Исправлены показания температуры шин в градусах Цельсия.

### Что изменено в 3.1.17

- «Больше карты» меняет контур существующего полноэкранного слоя. Если для
  выбранного вида нужен другой слой, он включится при следующем запуске
  карты на приборке.
- В полноэкранной карточке БК «Поездка» отображается общий пробег (ODO),
  если машина передаёт его значение.

### Что изменено в 3.1.16

- FULLMAP показывает предупреждение о перезапуске МГУ, если после обновления
  установленный движок карты ещё не запустился.

### Что изменено в 3.1.15

- FULLMAP повторно запрашивает поток карты, если CarPlay подключил
  дополнительный экран, а первый кадр так и не поступил.

### Что изменено в 3.1.14

- В архив диагностики добавлены журнал и состояние службы скорости BMW.
  По ним можно отследить задержку перед первым показанием после запуска.

### Что изменено в 3.1.13

- В режиме «Больше карты» затемнение под знаком ограничения переключается на
  существующем слое карты.
- После расходомера кнопка BC скрывает правый виджет. Следующее нажатие
  возвращает «Поездку».
- Запоздавший дубль короткого нажатия BC отсекается. В журнале видны
  восстановленный виджет и причина его переключения.

### Что изменено в 3.1.12

- В диагностическом архиве появился журнал переключений вида карты. Он связывает
  запрос, первый кадр, состояние слоя и доступность Dcsm2. Монотонные метки времени
  помогают сверить события с журналом рендерера при сбитых часах MGU.

### Что изменено в 3.1.11

- В разделе «Вид и настройки» можно отключить затемнение под знаком ограничения.
  Настройка сохраняется отдельно для каждого водителя и применяется в режимах
  «Мягкий край» и «Больше карты».
- В виджете расхода среднее значение перенесено внутрь карточки, единицы
  помещаются в одну строку, а дуга плавнее реагирует на изменение расхода.
  Мгновенный расход топлива отмечает красный штрих на серо-серебристой дуге.
  При превышении верхней границы шкалы виджет показывает `30+`.

### Что изменено в 3.1.10

- Виджет расхода сохраняет шкалу в л/100 км на мягком гибриде, когда машина
  передаёт только данные о тяге, заряде или рекуперации.
- При запуске FULLMAP восстанавливает правый виджет из профиля. Начальное
  состояние кнопки BC больше не переключает «Медиа» на расход.

### Что изменено в 3.1.9

- Виджет скорости принимает свежие показания автомобиля. Запоздавший ответ
  больше не возвращает прежнюю скорость после остановки.
- Под значком M вверху приборки появилась небольшая плавная выемка во всех
  трёх полноэкранных видах ID7.

### Что изменено в 3.1.8

- Установка через Store продолжается, если от старых «Карт на приборах»
  осталась только запись. При действующей установке Store подсказывает, какие
  компоненты нужно удалить перед переходом.
- Карта ближе подходит к отметке 40 на спидометре и чуть отступает у 60 и 100.

### Что изменено в 3.1.7

- В компактном режиме HUD ползунок меняет размер карты. Навигационные
  подсказки сохраняют своё место.
- На совместимой приборке ID7 переход внизу стал плавнее по обе стороны
  от стрелки, а край карты отступает от отметки 40 на спидометре.

### Что изменено в 3.1.6

- В классическом и полноэкранных видах доступны 100, 120, 140 и 160 %. Каждый
  режим сохраняет свой масштаб в профиле водителя.
- В меню **Показывать на** можно выбрать **Приборная панель + HUD**.
- В полном экране нижний край плавнее огибает стрелку, а карта мягче
  уходит в фон у нижних делений спидометра слева.
- Пропорции цифр виджета скорости ближе к штатной цифровой скорости.

### Что изменено в 3.1.5

- Новый значок FULLMAP с прозрачным фоном и сглаженным контуром для iDrive и Store.
- В классическом режиме можно приблизить карту до 110, 120 или 130 %. Масштаб
  сохраняется в профиле водителя.
- Положение карты и навигационных подсказок HUD сохраняется при перестроении слоя.
- Обычное обновление через Store убирает подтверждённую битую ссылку старого
  движка карт. Общий рендерер для TurnView сохраняется.

### Что изменено в 3.1.4

- Каждый профиль iDrive, включая гостевой, сохраняет свой язык FULLMAP, вид и
  цвета карты, настройки виджетов, выбор кнопкой BC и параметры HUD.
- При обновлении сохранённые настройки водителей переносятся автоматически.
  При первом входе новый профиль получает копию общих настроек.
- Пункт **Свои настройки для этого водителя** позволяет переключаться между
  общими и личными настройками.

### Что изменено в 3.1.3

- В режиме **Полный экран · больше карты** смягчён нижний переход слева и справа от стрелки.
- Виджеты перерисовываются при изменении отображаемых данных. Размытый фон обложки переиспользуется.
- Восстановлено управление HUD, когда карта включена на обоих экранах. Исправлен выбор цветов карты и чтение настроек старых водительских профилей.
- У FULLMAP появился собственный значок в меню iDrive и Store.

### Что изменено в 3.1.2

- В полноэкранном режиме виджеты используют уже сохранённый кадр карты.
- В полном экране и классическом режиме небольшие колебания ширины пустой
  полосы справа не сдвигают карту.

### Что изменено в 3.1.1

- **Журналы → Логи на флешку** копирует сохранённые архивы FULLMAP в папку
  `FULLMAP-logs` на подключённом USB-накопителе и дописывает текущий журнал
  отдельным файлом, пока накопитель подключён. Опция выключена по умолчанию.
- Разделы меню называются **Виджеты** и **Вид и настройки**. Название
  **КЛАССИЧЕСКИЙ** переведено на языки меню.
- Классический режим быстрее подхватывает готовые кадры при выключенном HUD.
  Значки помощи водителю обрабатывают только занятые ими области.

Идеи по дальнейшей оптимизации и изменения отображения собраны в
[дорожной карте](ROADMAP.md).

### Что изменено в 3.1.0

В настройке **Язык FULLMAP** можно выбрать **Как в iDrive** или задать язык
вручную. Настройка применяется к меню и карточкам приборки. К русскому и
английскому добавлены македонский, сербский, немецкий, иврит, арабский,
французский, китайский (мандаринский), хинди, испанский, португальский,
японский и турецкий.

### Что изменено в 3.0.5

В разделе **Вид и диагностика** появился отдельный вид **Полный экран · больше карты**.
На совместимой приборке ID7 он продолжает цвет карты вдоль нижнего края
с плавным переходом справа и сохраняет место для красного знака и стрелки.
В настройках FULLMAP пункт **О программе** показывает версию и подпись
**Enhanced by Atlant**.

### Что изменено в 3.0.4

В разделе **Вид и диагностика** появился пункт **Полный экран · мягкий край**.
В нём карта видна немного ниже, а прозрачный переход слева сохраняет штатную
подсказку о предстоящем ограничении скорости. Выбранный вид сохраняется.

### Что изменено в 3.0.3

FULLMAP объявляет CarPlay область приборки 1920×720. На проверенной BMW
с iDrive 7 Яндекс Карты размещают стрелку по центру в полноэкранном режиме
и CLASSIC. После обновления перезапустите MGU, чтобы CarPlay передал iPhone
новый размер. Формат декодирования и защита от пустой полосы сохранены.

### Что изменено в 3.0.2

В меню FULLMAP появился **CLASSIC**. Он выводит карту в штатную область
1088×480. Переключение между CLASSIC и полноэкранным видом сохраняется.
В обоих режимах FULLMAP автоматически убирает однотонную полосу справа,
если она приходит в самом кадре телефона.

### Что изменено в 3.0.1

Красная пульсация при превышении скорости выключена по умолчанию.
Переключатель **Общее → Подсветка при превышении** меняет настройку сразу
и сохраняет выбор между запусками. Полноэкранный режим карты сохранён.

### Что изменено в 3.0.0

- Собственные ID: приложение `atlanteg_fullmap`, движок `fullmap-map`. Чужие обновления
  одноимённых старых карт больше не подменяют FULLMAP. Службы и пути состояния
  карт и OAP UUID отделены. Рендерер — общий официальный `cluster-render`.
- Новая цифровая скорость: прямые широкие белые цифры, белая единица измерения
  и тонкая линия снизу. Размер цифр постоянный для 0–999; при отсутствии свежих
  данных показывается `--`. Это собственный виджет, не штатный виджет BMW.
- Один двуязычный комплект. В приложении: **Общее → Язык карточек FULLMAP →
  Авто (iDrive) / Русский / English**, сразу под «Показывать на».
- «Авто» следует языку iDrive при открытии приложения и смене языка, пока оно
  подключено. Для остальных языков используется английский. До получения языка
  действует сохранённый выбор; первая установка — русский.
- Выбор сохраняется в `/var/opt/fullmap-map/state/fullmap-language`, вне версии.
  Смена языка не требует перезапуска MGU.
- TPMS: `бар` / `bar`, температура с `°C`, без лишних подписей ПЛ/ПП/ЗЛ/ЗП
  и FL/FR/RL/RR. Предупреждения и подсветка колёс сохранены.

Карты, названия улиц и голосовые подсказки задаются приложением телефона.
FULLMAP не переводит картографические данные.

### Добавление в Store и обновления

В **Store → Источники → Добавить источник** укажите:

```
atlanteg/FULLMAP
```

Выберите **Releases**. Публичный источник использует `catalog.json` из релиза
`catalog`, вход в GitHub не требуется. Версионные архивы проверяются по размеру
и SHA-256. Приложение **FULLMAP (`atlanteg_fullmap`)** использует
**`fullmap-map`** той же версии. Внешняя зависимость —
официальный **`cluster-render` 0.11.1 или новее** из источника
[`robertnisipeanu/idrive-apps`](https://github.com/robertnisipeanu/idrive-apps)
(**Releases**). Добавьте и этот источник: Store включает недостающие совместимые
зависимости в план установки. FULLMAP не публикует собственный пакет под ID
`cluster-render` и не заменяет этот общий backend.

Следующие версии 3.x появляются при обычной проверке источников Store.
Установка — кнопкой **Обновить** либо **Установленные → Обновить всё**,
вместе с приложениями других источников. Установки без нажатия кнопки нет;
отдельная служба обновления FULLMAP не создаётся.

Для установки непосредственно из Store MGU нужен доступ к GitHub.
Установка через ПК — отдельный путь. Добавление источника не меняет старую
AuraMap, встроенную в прежнюю Windows Recovery; доработка EXE выполняется отдельно.

### Переход с обычных карт, AuraMap и FULLMAP 2.2.0

Версия 2.2.0 использовала старые ID `robertn_waze_cluster`, `waze-on-cluster`,
`cluster-render`. Переход на 3.0.0 — однократная миграция, а не обычное
обновление этих пакетов. Сохраните настройки и резервные копии, проверьте
зависимости старых компонентов и корректно удалите прежнее приложение карт.
Официальный `cluster-render` нужен самому FULLMAP. TurnView устанавливается
по желанию и может использовать тот же рендерер. Если ранее установлен форк
рендерера AuraMap/FULLMAP 2.2, проверьте зависимости перед переходом на
официальный рендерер.

Аппаратный канал приборки общий: **работает один официальный физический
рендерер**, клиенты используют `/dev/shm/cluster-render/render.sock`. FULLMAP
не запускает второй backend и не придумывает новые RAMSES/сценовые ID. Старые
карты/AuraMap нужно удалить корректно: guard не допускает параллельного старого
движка карт. Обычный Store не выполняет всю межпакетную миграцию автоматически.
После корректной миграции дальнейшие обновления 3.x идут стандартно из этой репы.

Установщик может перенести битую ссылку `waze-on-cluster/current` в резервную
папку. Если от прежнего приложения осталась только запись в MainApp,
установка продолжается после проверки файлов приложения, учёта пакетов и
служб. Если старые карты ещё установлены, удалите через Store **Карты на
приборах** и, если он установлен, движок `waze-on-cluster`. Оставьте
`cluster-render` и повторите установку FULLMAP.

Когда TurnView запрашивает вывод на приборку, FULLMAP освобождает экран.
После закрытия TurnView возвращается выбранный режим карты. Вывод на HUD
управляется отдельно. FULLMAP использует API слоёв и текстур общего рендерера
и передаёт ему собственный шейдер для фигурной маски.

Совместимость зависит от прошивки CarPlay/Android Auto. «Эта версия CarPlay
не поддерживается» требует проверки конкретной прошивки. Наличие ID8-бинарника
рендерера не означает поддержку приложения FULLMAP на iDrive 8/8.5.

### Исходники, сборка и проверка

[BUILD_FULLMAP.md](BUILD_FULLMAP.md) · [TESTING_FULLMAP.md](TESTING_FULLMAP.md)
· [UPSTREAM.md](UPSTREAM.md) · [Исходное руководство](README_UPSTREAM.md).

Локальные проверки и ограничения описаны в TESTING_FULLMAP.md. Они не заменяют
проверку изображения, звука и поведения конкретной машины после установки.

### Авторы и лицензия

Исходные приложения и рендерер — Robert Nisipeanu и другие авторы исходного
проекта. FullView/AuraMap — daiyixiao и FullView contributors. Доработки
FULLMAP RU/EN — atlanteg и contributors. Уведомления исходных авторов сохранены.
Код — **GPL-3.0-or-later**, см. [LICENSE](LICENSE).
Noto Sans — [SIL OFL 1.1](native/fullmap-map/NotoSans-OFL.txt);
Russo One — [SIL OFL 1.1](native/fullmap-map/RussoOne-OFL.txt).
Это общественный форк, не продукт BMW и не официальный релиз авторов AuraMap.

Telebimmer (приложение с версии 0.1.1) не входит в FULLMAP, и эта лицензия на
него не распространяется. © Davidovski GmbH, Швейцария. Все права защищены.

![FULLMAP RU/EN TPMS preview](FULLMAP-RU-EN-TPMS.png)
