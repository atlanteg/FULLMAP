# FULLMAP

**Enhanced by Atlant.** Карты CarPlay и Android Auto на приборной панели BMW
iDrive 7. В FULLMAP доработаны полноэкранные виды и виджеты, добавлены классический режим
и обновления через Store. Основные режимы протестированы.

В Store откройте **Источники → Добавить источник**, введите
`atlanteg/FULLMAP` и выберите **Releases**. В источнике доступны FULLMAP
и Telebimmer 0.0.2 со своим значком и информационным экраном «В разработке».

## Что изменено в 3.1.4

- Каждый профиль iDrive, включая гостевой, сохраняет свой язык FULLMAP, вид и
  цвета карты, настройки виджетов, выбор кнопкой BC и параметры HUD.
- При обновлении сохранённые настройки водителей переносятся автоматически.
  При первом входе новый профиль получает копию общих настроек.
- Пункт **Свои настройки для этого водителя** позволяет переключаться между
  общими и личными настройками.

## Что изменено в 3.1.3

- В режиме **Полный экран · больше карты** смягчён нижний переход слева и справа от стрелки.
- Виджеты перерисовываются при изменении отображаемых данных. Размытый фон обложки переиспользуется.
- Восстановлено управление HUD, когда карта включена на обоих экранах. Исправлен выбор цветов карты и чтение настроек старых водительских профилей.
- У FULLMAP появился собственный значок в меню iDrive и Store.

## Что изменено в 3.1.2

- В полноэкранном режиме виджеты используют уже сохранённый кадр карты.
- В полном экране и классическом режиме небольшие колебания ширины пустой
  полосы справа не сдвигают карту.

## Что изменено в 3.1.1

- **Журналы → Логи на флешку** копирует сохранённые архивы FULLMAP в папку
  `FULLMAP-logs` на подключённом USB-накопителе и дописывает текущий журнал
  отдельным файлом, пока накопитель подключён. Опция выключена по умолчанию.
- Разделы меню называются **Виджеты** и **Вид и настройки**. Название
  **КЛАССИЧЕСКИЙ** переведено на языки меню.
- Классический режим быстрее подхватывает готовые кадры при выключенном HUD.
  Значки помощи водителю обрабатывают только занятые ими области.

Идеи по дальнейшей оптимизации и изменения отображения собраны в
[дорожной карте](ROADMAP.md).

## Что изменено в 3.1.0

В настройке **Язык FULLMAP** можно выбрать **Как в iDrive** или задать язык
вручную. Настройка применяется к меню и карточкам приборки. К русскому и
английскому добавлены македонский, сербский, немецкий, иврит, арабский,
французский, китайский (мандаринский), хинди, испанский, португальский,
японский и турецкий.

## Что изменено в 3.0.5

В разделе **Вид и диагностика** появился отдельный вид **Полный экран · больше карты**.
На совместимой приборке ID7 он продолжает цвет карты вдоль нижнего края
с плавным переходом справа и сохраняет место для красного знака и стрелки.
В настройках FULLMAP пункт **О программе** показывает версию и подпись
**Enhanced by Atlant**.

## Что изменено в 3.0.4

В разделе **Вид и диагностика** появился пункт **Полный экран · мягкий край**.
В нём карта видна немного ниже, а прозрачный переход слева сохраняет штатную
подсказку о предстоящем ограничении скорости. Выбранный вид сохраняется.

## Что изменено в 3.0.3

FULLMAP объявляет CarPlay область приборки 1920×720. На проверенной BMW
с iDrive 7 Яндекс Карты размещают стрелку по центру в полноэкранном режиме
и CLASSIC. После обновления перезапустите MGU, чтобы CarPlay передал iPhone
новый размер. Формат декодирования и защита от пустой полосы сохранены.

## Что изменено в 3.0.2

В меню FULLMAP появился **CLASSIC**. Он выводит карту в штатную область
1088×480. Переключение между CLASSIC и полноэкранным видом сохраняется.
В обоих режимах FULLMAP автоматически убирает однотонную полосу справа,
если она приходит в самом кадре телефона.

## Что изменено в 3.0.1

Красная пульсация при превышении скорости выключена по умолчанию.
Переключатель **Общее → Подсветка при превышении** меняет настройку сразу
и сохраняет выбор между запусками. Полноэкранный режим карты сохранён.

## Что изменено в 3.0.0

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

## Добавление в Store и обновления

В **Store → Источники → Добавить источник** укажите:

```
atlanteg/FULLMAP
```

Выберите **Releases**. Публичный источник использует `catalog.json` из релиза
`catalog`, вход в GitHub не требуется. Версионные архивы проверяются по размеру
и SHA-256. Приложение **FULLMAP (`atlanteg_fullmap`)** использует
**`fullmap-map`** той же версии. Внешняя зависимость —
официальный **`cluster-render` 0.11.0 или новее** из источника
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

## Переход с обычных карт, AuraMap и FULLMAP 2.2.0

Версия 2.2.0 использовала старые ID `robertn_waze_cluster`, `waze-on-cluster`,
`cluster-render`. Переход на 3.0.0 — однократная миграция, а не обычное
обновление этих пакетов. Сохраните настройки и резервные копии, проверьте
зависимости старых компонентов и корректно удалите прежнее приложение карт.
Официальный `cluster-render` сохраняется: он также используется TurnView
и другими приложениями. Если ранее установлен форк рендерера AuraMap/FULLMAP2.2,
переход на официальный backend требует проверки зависимостей; принудительное
удаление общего инструмента недопустимо.

Аппаратный канал приборки общий: **работает один официальный физический
рендерер**, клиенты используют `/dev/shm/cluster-render/render.sock`. FULLMAP
не запускает второй backend и не придумывает новые RAMSES/сценовые ID. Старые
карты/AuraMap нужно удалить корректно: guard не допускает параллельного старого
движка карт. Обычный Store не выполняет всю межпакетную миграцию автоматически.
После корректной миграции дальнейшие обновления 3.x идут стандартно из этой репы.

Когда TurnView запрашивает вывод на приборку, FULLMAP освобождает экран.
После закрытия TurnView возвращается выбранный режим карты. Вывод на HUD
управляется отдельно. FULLMAP использует API слоёв и текстур общего рендерера
и передаёт ему собственный шейдер для фигурной маски.

Совместимость зависит от прошивки CarPlay/Android Auto. «Эта версия CarPlay
не поддерживается» требует проверки конкретной прошивки. Наличие ID8-бинарника
рендерера не означает поддержку приложения FULLMAP на iDrive 8/8.5.

## English

**Enhanced by Atlant.** CarPlay and Android Auto maps on BMW iDrive 7 instrument
clusters. FULLMAP adds fullscreen styles, CLASSIC, configurable cards and Store
updates. The main display modes have been tested.

Version 3.1.4 saves language, map layout and colours, widgets, the last BC
selection and HUD settings per iDrive profile, including Guest. The update
preserves existing driver settings. A new profile starts with a copy of the
shared settings. Use **Own settings for this driver** to switch between them.

Version 3.1.3 softens the lower map edge on both sides of the vehicle marker
in **Fullscreen with map extension**. Widgets redraw when their visible data
changes and reuse blurred album artwork. The update restores HUD controls when
both displays are active and fixes the map colour picker and older driver settings.
FULLMAP has its own icon in the iDrive menu and Store.

In 3.1.2, widgets reuse the retained fullscreen frame. Small changes in
right-edge source padding keep the map steady in fullscreen and Classic.

Use **Logs → Logs to USB** to export saved FULLMAP archives and
append the current journal to a separate file in `FULLMAP-logs` on a mounted
USB drive. The setting is off by default. The menu uses **Widgets** and
**View & settings**, and **Classic** is localized. The update also reduces
frame wait time in Classic when HUD is off and limits driver-assistance
icon rendering to the areas the icons occupy.

Use **FULLMAP language** to follow iDrive or select the language
for settings and cluster cards. Twelve languages join Russian and English.

Add `atlanteg/FULLMAP` using Store's **Releases** channel. The same source also
lists Telebimmer 0.0.2 with its own icon and an information screen while in development.
The public `catalog` release supplies standard checks and **Update all**;
packages use HTTPS and size/SHA-256 verification. No unattended installer is
included. The two independent package IDs are `atlanteg_fullmap` and `fullmap-map`.
The external dependency is the official `cluster-render` ≥0.11.0 from
`robertnisipeanu/idrive-apps` (Releases); add that source too. Migrating from stock maps, AuraMap or FULLMAP 2.2.0 requires
removal of the old map installation with dependency checks. Never blindly remove
shared `cluster-render` if another app needs it. Map package IDs are independent; a single official physical renderer is shared.
Do not run fullscreen maps and TurnView in the same cluster region simultaneously.

## Исходники, сборка и проверка

[BUILD_FULLMAP.md](BUILD_FULLMAP.md) · [TESTING_FULLMAP.md](TESTING_FULLMAP.md)
· [UPSTREAM.md](UPSTREAM.md) · [Исходное руководство](README_UPSTREAM.md).

Локальные проверки и ограничения описаны в TESTING_FULLMAP.md. Они не заменяют
проверку изображения, звука и поведения конкретной машины после установки.

## Авторы и лицензия

Исходные приложения и рендерер — Robert Nisipeanu и другие авторы исходного
проекта. FullView/AuraMap — daiyixiao и FullView contributors. Доработки
FULLMAP RU/EN — atlanteg и contributors. Уведомления исходных авторов сохранены.
Код — **GPL-3.0-or-later**, см. [LICENSE](LICENSE).
Noto Sans — [SIL OFL 1.1](native/fullmap-map/NotoSans-OFL.txt);
Russo One — [SIL OFL 1.1](native/fullmap-map/RussoOne-OFL.txt).
Это общественный форк, не продукт BMW и не официальный релиз авторов AuraMap.

![FULLMAP RU/EN TPMS preview](FULLMAP-RU-EN-TPMS.png)
