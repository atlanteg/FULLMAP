# FULLMAP

Полноэкранные карты CarPlay / Android Auto на цифровой приборной панели BMW
MGU iDrive 7. Форк [AuraMap / FullView](https://github.com/daiyixiao/auramap-idrive)
с русскими и английскими карточками. Основа — AuraMap 2.1.1, commit
`f20e6eee56568166008b3552d876b01c4c3c4c26`.

## Что изменено в 2.2.0

- Название приложения и карточек Store — **FULLMAP**.
- Один двуязычный пакет. В приложении, в разделе «Общее» сразу под «Показывать
  на», есть **«Язык карточек FULLMAP» → Авто (iDrive) / Русский / English**.
- «Авто» получает язык при открытии приложения и при смене языка iDrive,
  пока приложение подключено. Для других языков используется английский.
  До первого получения языка действует сохранённый язык; первая установка — русский.
- Выбор хранится в `/var/opt/waze-on-cluster/state/fullmap-language`, вне
  каталога версии. Обновление пакета его не сбрасывает. Перезапуск MGU для
  смены языка не нужен.
- TPMS показывает `бар` по-русски и `bar` по-английски, температуру — с `°C`.
  Подписи ПЛ/ПП/ЗЛ/ЗП и FL/FR/RL/RR убраны. Давление и температура остаются
  рядом с соответствующими колёсами на схеме; предупреждения и подсветка колёс сохранены.
- Добавлены кириллические глифы Noto Sans и знак градуса.

Карты, названия улиц и язык голосовых подсказок задаются приложением телефона.
FULLMAP не переводит картографические данные.

## Добавление в Store и обновления

В **Store → Настройки → Добавить источник** укажите:

```
https://github.com/atlanteg/fullmap
```

Выберите **Releases**. Источник читает `catalog.json` из релиза `catalog`;
артефакты каждой версии неизменяемы и проверяются по размеру и SHA-256.
После публикации следующих версий источник даст их Store без пересборки
Windows-программы. FULLMAP участвует в общей проверке источников Store и в
**«Установленные → Обновить всё»** вместе с остальными приложениями и утилитами.
Вход в GitHub для этого публичного источника не требуется.

Ручная установка:

1. В Store откройте **Настройки → Добавить источник** и введите ссылку выше.
2. Выберите **Releases**, добавьте источник и дождитесь завершения его проверки.
3. Найдите приложение **FULLMAP** и нажмите **Установить**. Цепочка зависимостей
   указана в каталоге: FULLMAP → waze-on-cluster → cluster-render. Store включит
   недостающие совместимые утилиты в план установки.
4. Следующие версии появятся при обычной проверке Store. Устанавливайте их
   отдельной кнопкой **Обновить** или общей **Обновить всё**.

Для этого пути Store на MGU нужен доступ к GitHub. Скрытой отдельной службы
установки патчей нет: проверка, очередь и зависимости обслуживаются Store.
Установка из Windows Recovery через интернет компьютера — отдельный путь;
его прежняя встроенная AuraMap2.1.1 сама не становится FULLMAP от добавления
этого источника.

Комплект содержит приложение `robertn_waze_cluster`, `waze-on-cluster` и
`cluster-render` одной версии. Технические ID и сокеты сохранены для совместимости
с AuraMap. **Это альтернативный комплект, а не ещё один независимый рендерер.**

Если установлены обычные «Карты на приборке», AuraMap или наш прежний перевод,
не устанавливайте второй комплект поверх вслепую. Сначала сохраните настройки
и используйте корректное удаление прежнего варианта с контролем CarPlay.
В Recovery для старого комплекта есть отдельные кнопки удаления.
Не удаляйте общий `cluster-render`, если он требуется другим приложениям.
После удаления старого пакета добавьте этот источник и установите FULLMAP
со всеми зависимостями. Не добавляйте одновременно конфликтующие источники
`daiyixiao/auramap-idrive` и `robertnisipeanu/idrive-apps` ради обновления этих же ID.
Они могут предлагать другие реализации под теми же именами.

Совместимость зависит от прошивки CarPlay/Android Auto. Статус «эта версия
CarPlay не поддерживается» требует проверки конкретной прошивки, а не
принудительного применения патча. FULLMAP предназначен для iDrive 7; наличие
ID8-бинарника общего рендерера не означает поддержку FULLMAP на iDrive 8/8.5.

## English

FULLMAP is an AuraMap 2.1.1 fork for BMW MGU iDrive 7. It provides fullscreen
cluster maps and a single bilingual RU/EN native renderer. In the app's General
section choose **FULLMAP cards language → Auto (iDrive) / Русский / English**.
The choice survives package updates. TPMS units are localized, temperatures
include the degree sign and redundant wheel abbreviations have been removed.

Add `atlanteg/fullmap` in Store using the **Releases** channel. Its `catalog`
release is the update feed. Updates use the existing Store workflow and HTTPS
plus size/SHA-256 verification. Do not install competing AuraMap/stock map
implementations side by side: this fork deliberately keeps their technical IDs.
No unattended patch-installation service is included.

## Исходники, сборка и проверка

[BUILD_FULLMAP.md](BUILD_FULLMAP.md) · [TESTING_FULLMAP.md](TESTING_FULLMAP.md)
· [UPSTREAM.md](UPSTREAM.md) · [Исходное руководство](README_UPSTREAM.md).

FULLMAP 2.2.0 прошёл локальные тесты и ABI-проверки. На физической MGU эта
новая версия пока не проверена. Известные ограничения унаследованных тестов
перечислены отдельно в TESTING_FULLMAP.md.

## Авторы и лицензия

Исходные приложения и рендерер — Robert Nisipeanu и другие авторы исходного
проекта. FullView/AuraMap — daiyixiao и FullView contributors. Доработки
FULLMAP RU/EN — atlanteg и contributors. Уведомления исходных авторов сохранены.
Код распространяется под **GPL-3.0-or-later**, см. [LICENSE](LICENSE).
Noto Sans — **SIL OFL 1.1**, см. [NotoSans-OFL.txt](native/waze-on-cluster/NotoSans-OFL.txt).
Это общественный форк, не продукт BMW и не официальный релиз авторов AuraMap.

![FULLMAP RU/EN TPMS preview](FULLMAP-RU-EN-TPMS.png)
