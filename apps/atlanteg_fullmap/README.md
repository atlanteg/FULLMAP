# FULLMAP

[Русский](#fullmap) · [English](#english)

**Enhanced by Atlant.** Полноэкранные карты CarPlay и Android Auto для приборной
панели BMW iDrive 7. В FULLMAP доработаны отображение карты, цифровая скорость и
виджеты приборки. Основные режимы протестированы.

## Установка и обновления

1. В Store откройте **Источники → Добавить источник**, введите
   `atlanteg/FULLMAP` и выберите **Releases**.
2. Выберите **FULLMAP**. Store предложит движок `fullmap-map` и необходимые
   зависимости. Общий рендерер `cluster-render` поставляется из
   [`robertnisipeanu/idrive-apps`](https://github.com/robertnisipeanu/idrive-apps).
3. Подключите телефон через CarPlay или Android Auto и откройте навигацию.
   FULLMAP выводит карту, если приложение телефона передаёт её на приборку.

Обновления приходят из `atlanteg/FULLMAP` через стандартную проверку Store.
Установите найденную версию кнопкой **Обновить** или **Обновить всё**.

При переходе со старых **Waze on Cluster** или **AuraMap** сначала удалите
старый комплект штатным способом. Сохраните общий рендерер, если он нужен
TurnView или другим приложениям. Порядок перехода и требования описаны в
[README проекта](../../README.md#переход-с-обычных-карт-auramap-и-fullmap-220).

## Настройки FULLMAP

- **Полный экран без рамок** показывает карту на почти всей площади между шкалами.
- **Полный экран · мягкий край** оставляет читаемой подсказку о предстоящем ограничении.
- **Полный экран · больше карты** плавно продолжает карту у нижнего края на совместимой
  приборке ID7.
- **Движок полного экрана** на совместимой ID7 предлагает три варианта. **Обычный**
  выбран по умолчанию. **Вариант2: прежние шейдеры** использует шейдеры FULLMAP 3.1.15.
  **Вариант3: без растровой маски** рисует параметрический контур в стиле AuraMap.
  В третьем варианте доступны обычный и мягкий края. Выбор сохраняется в настройках
  водителя и применяется при следующем запуске FULLMAP. После блокировки одноразовую
  попытку назначает отдельная команда **Повторить запуск полного экрана**.
- Рядом с каждым движком виден последний результат. **Работал** означает 30
  секунд подтверждённого показа при обновлении карты. **Потеря связи** означает
  срабатывание защиты из-за обрыва после подтверждённого показа. **Не проверен**
  означает, что данных для оценки пока нет.
- В разделе **Вид и настройки** режим **КЛАССИЧЕСКИЙ** использует центральную область.
  Выберите масштаб 100, 120, 140 или 160 %. Классический и полноэкранные
  виды сохраняют свой масштаб в профиле водителя.
- В меню **Показывать на** выберите **Приборная панель + HUD**, чтобы
  карта отображалась на обоих экранах.
- В разделе **Виджеты** настраиваются цифровая скорость и виджет поездки.
  Красная пульсация при превышении скорости по умолчанию выключена.
- **Язык FULLMAP** задаёт язык меню и виджетов. Выберите **Как в iDrive** или
  один из 14 языков вручную.
- **Свои настройки для этого водителя** сохраняет язык, вид и цвета карты,
  виджеты, выбор кнопкой BC и параметры HUD по профилям iDrive, включая
  гостевой. Новый профиль получает копию общих настроек.
- **О программе** показывает версию и подпись **Enhanced by Atlant**.
- **Журналы → Логи на флешку** копирует сохранённые в `/var/opt/fullmap-map/saved`
  архивы FULLMAP в папку `FULLMAP-logs` на флешке и дописывает текущий журнал
  в отдельный файл. Опция выключена по умолчанию. FULLMAP проверяет наличие
  накопителя раз в 10 секунд и дописывает журнал примерно раз в 30 секунд.
- **Журналы → Отправить журналы разработчику** собирает свежий отчёт до 48 КиБ
  и отправляет его вместе с VIN на указанный в меню сервер. Нужен интернет.
  После прерывания откройте «Журналы», чтобы продолжить отправку из очереди.
  Номер отчёта появляется после подтверждения сервера. Для полного архива
  выберите **Сохранить журналы** и заберите его с флешки или через QR-код. Кнопка
  появляется после настройки [приёмника](../../tools/FULLMAP_SUPPORT.md).

При показе TurnView на приборке FULLMAP уступает ему вывод и возвращает выбранный
вид после закрытия TurnView. Названия улиц и голосовые подсказки задаёт приложение
на телефоне.

## English

**Enhanced by Atlant.** Fullscreen CarPlay and Android Auto maps for iDrive 7
instrument clusters. FULLMAP improves map layouts, digital speed and cluster cards.
The main display modes have been tested.

### Installation and updates

1. In Store, open **Sources → Add source**, enter `atlanteg/FULLMAP`, and
   choose **Releases**.
2. Select **FULLMAP**. Store resolves the `fullmap-map` engine and its
   dependencies. The shared `cluster-render` comes from
   [`robertnisipeanu/idrive-apps`](https://github.com/robertnisipeanu/idrive-apps).
3. Connect your phone through CarPlay or Android Auto and open navigation.
   FULLMAP displays the map when the phone app sends it to the cluster.

Store checks `atlanteg/FULLMAP` for updates. Install a new version with
**Update** or **Update all**.

Before switching from Waze on Cluster or AuraMap, remove the old map installation
through its installer. Keep the shared renderer if TurnView or another app uses it.
See the [migration instructions](../../README.md#переход-с-обычных-карт-auramap-и-fullmap-220).

### FULLMAP settings

- **Immersive fullscreen** fills most of the area between the gauges.
- **Fullscreen with soft edge** keeps the upcoming speed-limit warning legible.
- **Fullscreen with map extension** smoothly extends the map along the bottom
  edge on compatible ID7 clusters.
- **Fullscreen renderer** offers three choices on supported ID7 clusters.
  **Normal** is the default. **Option 2: previous shaders** uses the FULLMAP 3.1.15 shaders.
  **Option 3: no bitmap mask** uses an AuraMap-style parametric contour with the
  normal and soft edges. The choice is saved with the driver's settings and takes
  effect the next time FULLMAP starts. After a fullscreen lock, the separate
  **Retry fullscreen** command schedules a single protected attempt.
- Each renderer shows its last observed result. **Worked** means 30 seconds
  of confirmed display with map updates. **Link lost** means protection
  intervened after confirmed display. **Not tested** means there is no result yet.
- **Classic** in **View & settings** uses the centre map area. Choose 100,
  120, 140 or 160% zoom. Classic and fullscreen keep separate zoom settings
  in the driver profile.
- Select **Map mode + HUD** under **Show on** to display the map on both
  the instrument cluster and the HUD.
- **Widgets** controls digital speed and trip information. The red overspeed
  glow is off by default.
- **Widgets → Turn card size** sets the cluster's turn card from 75 to 150%
  in 5-point steps. The driver profile saves the choice. The example on this
  page updates without a phone or an active route.
- **FULLMAP language** follows iDrive or uses one of 14 languages for the menu
  and widgets.
- **Own settings for this driver** saves the language, map layout and colours,
  widgets, last BC selection and HUD settings per iDrive profile, including
  Guest. A new profile starts with a copy of the shared settings.
- **About** shows the installed version and **Enhanced by Atlant** credit.
- **Logs → Logs to USB** copies saved archives from `/var/opt/fullmap-map/saved`
  into `FULLMAP-logs` on the USB drive and appends the live journal to a separate
  file. The option is off by default. FULLMAP checks for a drive every 10 seconds
  and appends the journal about every 30 seconds.
- **Logs → Send logs to developer** collects a report up to 48 KiB and sends it with the
  VIN to the server shown in the menu. Reopen Logs to resume a queued report
  after an interruption. A receipt appears when the server confirms the upload.
  Use **Save logs** for a full archive via USB or QR download. Sending needs internet
  access and a configured [receiver](../../tools/FULLMAP_SUPPORT.md).

FULLMAP yields the cluster to TurnView and restores the chosen map view when
TurnView closes. The phone app supplies street names and spoken directions.

## Исходники и сборка / Source and build

- Приложение / App package: `atlanteg_fullmap`.
- Движок / Map engine: [`fullmap-map`](../../native/fullmap-map).
- [Сборка / Build](../../BUILD_FULLMAP.md) · [Проверки / Tests](../../TESTING_FULLMAP.md)
  · [История исходных проектов и лицензии / Upstream and licences](../../UPSTREAM.md).
