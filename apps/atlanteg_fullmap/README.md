# FULLMAP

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
- В разделе **Вид и настройки** режим **КЛАССИЧЕСКИЙ** использует центральную область.
- В разделе **Виджеты** настраиваются цифровая скорость и виджет поездки.
  Красная пульсация при превышении скорости по умолчанию выключена.
- **Язык FULLMAP** задаёт язык меню и виджетов. Выберите **Как в iDrive** или
  один из 14 языков вручную.
- **О программе** показывает версию и подпись **Enhanced by Atlant**.
- **Журналы → Логи на флешку** копирует сохранённые в `/var/opt/fullmap-map/saved`
  архивы FULLMAP в папку `FULLMAP-logs` на флешке и дописывает текущий журнал
  в отдельный файл. Опция выключена по умолчанию. FULLMAP проверяет наличие
  накопителя раз в 10 секунд и дописывает журнал примерно раз в 30 секунд.

При показе TurnView на приборке FULLMAP уступает ему вывод и возвращает выбранный
вид после закрытия TurnView. Названия улиц и голосовые подсказки задаёт приложение
на телефоне.

## English

**Enhanced by Atlant.** Fullscreen CarPlay and Android Auto maps for BMW iDrive 7
instrument clusters. FULLMAP improves map layouts, digital speed and cluster cards.
The main display modes have been tested.

In Store, open **Sources → Add source**, enter `atlanteg/FULLMAP`, and choose
**Releases**. Select **FULLMAP**. Store resolves the map engine and dependencies.
The shared `cluster-render` comes from
[`robertnisipeanu/idrive-apps`](https://github.com/robertnisipeanu/idrive-apps).
Update FULLMAP with **Update** or **Update all**.

Before switching from Waze on Cluster or AuraMap, remove the old map installation
through its installer. Keep the shared renderer if TurnView or another app uses it.
See the [migration instructions](../../README.md#переход-с-обычных-карт-auramap-и-fullmap-220).

**View & settings** includes three fullscreen styles and **Classic** for the
centre map area. **Widgets** controls digital speed and trip information.
**About** shows the installed version and credit.
Use **FULLMAP language** to follow iDrive or select one of 14 languages for
settings and cluster widgets. Enable **Logs → Logs to USB** to copy saved
FULLMAP archives and append a separate live journal in `FULLMAP-logs` on
the USB drive. This setting is off by default.
The speed warning glow is off by default. FULLMAP yields the display to TurnView
and restores the chosen map layout after it closes. Navigation text and spoken
directions are controlled by the phone app.

## Исходники и сборка / Source and build

- Приложение / App package: `atlanteg_fullmap`.
- Движок / Map engine: [`fullmap-map`](../../native/fullmap-map).
- [Сборка / Build](../../BUILD_FULLMAP.md) · [Проверки / Tests](../../TESTING_FULLMAP.md)
  · [История исходных проектов и лицензии / Upstream and licences](../../UPSTREAM.md).
