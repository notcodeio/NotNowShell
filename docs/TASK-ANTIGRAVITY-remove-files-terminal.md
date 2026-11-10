# Задание для Antigravity: убрать NotNow Files и NotNow Terminal из продукта

Дата: 10.11.2026. Решение владельца: Files и Terminal **полностью вырезаются** из проекта на время (код остаётся только
в истории git). Кнопка терминала в лаунчере и сочетание терминала **остаются**, но открывают обычный терминал Windows.

Перед началом прочитай `AGENTS.md` (правила совместной работы, формат отчёта) и `CLAUDE.md` (сборка, тесты, ловушки среды).
Работай в `C:\notnow\NotNowShell`, ветка `main`. Владелец общается по-русски.

## Важно: не трогать установленную копию владельца
`%LOCALAPPDATA%\Programs\NotNow Shell` — рабочая установка владельца (поставлена заново 10.11.2026 в 18:50 после того,
как предыдущая пропала около 18:34 по неустановленной причине). Не удаляй её, не запускай её `NotNowSetup.exe --uninstall`,
не останавливай её процессы. Тестируй только сборку из `build\` с временным ini (`--config`), на изолированном рабочем
столе (как это делают тесты). Установщик проверяй только в тестовом режиме: `--silent --dir <временная папка>
--reg-root Software\NotNowSetupTest --start-menu <временная папка>`.

## Что сделать

### 1. Удалить исходники и сборку
- Удалить: `src/files.cpp`, `src/files_actions.hpp`, `files_dnd.hpp`, `files_draw.hpp`, `files_input.hpp`, `files_list.hpp`,
  `files_menus.hpp`, `files_model.hpp`, `files_nav.hpp`, `files_ops.hpp`, `files_recycle.hpp`, `files_watch.hpp`, `ui_files.hpp`
  (проверь, что `ui_files.hpp` больше никто не включает), `src/terminal.cpp`, `src/terminal_vt.hpp`.
- **Не удалять** общие заголовки, которые нужны другим окнам:
  - `src/files_dialog.hpp` — модальные карточки настроек (выбор цвета), трея (переименование значка), `ui_notice.hpp`.
    Можно переименовать в `src/ui_dialog.hpp` и поправить четыре `#include`, но это необязательно.
  - `src/files_preview.hpp` — использует `src/peek.cpp`. Оставить (или переименовать в `peek_preview.hpp`).
- Тесты: удалить `tests/files_ui.cpp`, `tests/files_clipboard.cpp`, `tests/terminal.cpp`; из `build.ps1` убрать шаги их сборки
  и запуска (строки «Files UI…», «files-clipboard…», «Terminal test…») и сборку `NotNowFiles.exe`/`NotNowTerminal.exe`.
  В `build.ps1` строка `tiling-application-tests.exe … "$out\NotNowFiles.exe"` — убрать аргумент или передать пустой;
  посмотри, как `tests/tiling_applications.cpp` его использует, и поправь тест.
- `CMakeLists.txt` — убрать те же цели.
- `assets/icons/NotNowFiles.*`, `assets/icons/NotNowTerminal.*` — удалить.
- `package-setup.ps1`, `package-steam.ps1`, `package.ps1` — убрать `NotNowFiles.exe` и `NotNowTerminal.exe` из списков.

### 2. Терминал → обычный терминал Windows
- `src/launcher_input.hpp`, функция `terminalProgram()`: убрать ветку «NotNow Terminal рядом с ядром». Порядок:
  `[launcher] terminal=` (если задан) → Windows Terminal (`wt.exe`) → PowerShell. Кнопка в подвале лаунчера, Ctrl+Shift+T,
  контекстное меню «как администратор» и сочетание `[keys] terminal=Mod+Enter` остаются и открывают эту программу.
- Подсказка кнопки в `src/launcher_actions.hpp` («Терминал · Ctrl+Shift+T · правый щелчок: от администратора») — оставить.
- `src/main.cpp`, `--uninstall-cleanup`: строка `runAndWait(folder / L"NotNowTerminal.exe", L"--unset-default")` — exe больше
  нет. **Перенеси сброс в ядро**: если `HKCU\Console\%%Startup` `DelegationTerminal` равен CLSID NotNow Terminal
  `{7C1D5E24-3B6A-4F0E-9D7A-5E8B1C2A4F60}`, удалить значения `DelegationConsole` и `DelegationTerminal`
  (Windows вернётся к выбору по умолчанию). Делать это и в `--uninstall-cleanup`, и **один раз при обычном старте ядра** —
  иначе у пользователя, который сделал NotNow Terminal терминалом по умолчанию, после обновления перестанут открываться
  консоли. Покрыть тестом с тестовой веткой реестра (по образцу `tests/recovery.cpp`, параметр `--autostart-key`).
- Удалить секцию `[terminal]` из `config/notnow.ini` и `config/notnow.example.ini`.

### 3. Файловый менеджер → только Проводник
- Настройка `[applications] File Manager` (страница «Экспериментально» в настройках, `src/ui_settings_model.hpp:180`,
  подписи в `ui_settings_labels.hpp:245, 285`, сводка `ui_settings_page.hpp` около строки 1649) — убрать вариант
  `NotNowFiles.exe`. Если в странице «Экспериментально» больше ничего не останется — убрать саму страницу из списка.
- `src/main.cpp` `OpenFiles` (около строки 718): всегда Проводник. В режиме без Explorer (`--shell`/`--hot-swap`, экспериментальный)
  сейчас подставляется `NotNowFiles.exe` — заменить на `explorer.exe` (он откроет окно папки и без оболочки) и оставить
  комментарий, что режим без Explorer экспериментальный.
- `src/launcher_apps.hpp:206–210`, `launcher_actions.hpp:29, 63`, `launcher_filter.hpp:288` — убрать запуск `NotNowFiles.exe`,
  открывать папки через Проводник (`ShellExecute` с `open`).
- Кнопка папки в трее (`tray_window.hpp:115`, `tray_indicator_ui.hpp:236`) — продолжает слать `OpenFiles`, менять не нужно.
- Сочетание `[keys] files=Mod+E` — оставить: открывает Проводник.
- `src/peek.cpp:25` — убрать упоминание «клавиша пробела в NotNowFiles» из комментария; режим `--path` можно оставить, если
  им пользуется что-то ещё (проверь), иначе убрать.

### 4. Тексты, обучение, документы
- `src/onboarding_model.hpp`: разделы `files` (строка ~136) и `terminal` (~165) и их картинки (`Art::Files`, `Art::Terminal`,
  `onboarding_art.hpp`) — убрать. Тест обучения (`tests/onboarding.cpp`) может считать число разделов — поправь.
- `src/strings.hpp`: строки, которые нужны только Files/Terminal, можно оставить (таблица позиционная — **удалять из середины
  нельзя**, сломаются индексы). Разовые `tr::pick` в удалённых файлах уйдут сами.
- `CLAUDE.md` (раздел Owner decisions): добавить строку «Removed for Steam v1 (10.11.2026, owner): NotNow Files and NotNow
  Terminal; Explorer is the only file manager, the terminal button opens Windows Terminal / PowerShell». Убрать упоминание
  «without Explorer as shell, NotNow Files is always used».
- `docs/ARCHITECTURE.md`, `docs/UI-SYSTEM.md` (таблица поверхностей: строки Files), `docs/LOCAL-DATA.md`, `docs/STEAM.md`,
  `README.md`, `docs/DESIGN-SYSTEM.md` (упоминания Files в плотности строк) — привести в соответствие.
- `docs/AUDIT-STEAM-2026-11-10.md` и `docs/PLAN-WORK-2026-11.md` — дописать строку «10.11.2026: Files и Terminal удалены
  (задача Antigravity)» в пункты про «Лабораторию».

### 5. Проверка
- `./build.ps1` без ошибок и предупреждений о неиспользуемом.
- Поиск по репозиторию: `NotNowFiles`, `NotNowTerminal`, `files_ui`, `terminal-tests` — ничего, кроме истории в `docs/`
  с датами до 10.11.2026.
- Тесты затронутых частей: `unit`, `onboarding`, `integration`, `tiling-ui` (страница настроек), `recovery` (сброс терминала
  по умолчанию), `tiling-applications` если трогал. Полный `build.ps1 -Tests -ContinueOnFailure` — **один раз в конце**.
  Известная нестабильность: integration «real native restore event reveals ribbon window without synthetic refresh» и
  ui-freeze `glide`/`launch` — назвать в отчёте и не перезапускать ради доказательства.
- Живая проверка на копии из `build\` с временным ini: кнопка терминала в лаунчере открывает Windows Terminal,
  Ctrl+Shift+T тоже; Mod+E и кнопка папки в трее открывают Проводник; в настройках нет варианта NotNow Files.
  Снимки экрана — владельцу.
- Установщик в тестовом режиме (см. выше): в списке файлов нет `NotNowFiles.exe`/`NotNowTerminal.exe`.

### 6. Коммит
Один коммит, когда всё проверено (владелец разрешает коммит сам, без push). Сообщение по-английски, например
`remove NotNow Files and NotNow Terminal for v1; terminal button opens Windows Terminal`. В `src/panel_edit.hpp` может лежать
чужая незакоммиченная правка (убран `MessageBeep` в `chooseLogoIcon`) — если она твоя, закоммить отдельно; если нет — не трогай.

## Какие файлы можно править
Всё перечисленное выше. Общие файлы (`AGENTS.md`, раздел 2): `src/common.hpp` (если понадобится убрать `OpenTerminal`-подобные
константы), `src/strings.hpp`, `build.ps1`, `CMakeLists.txt` — правка точечная, отметить в отчёте.
**Параллельно может работать другая сессия** (дизайн-система и защита конфига): она не трогает `launcher*`, `main.cpp`,
`ui_settings_*`, `onboarding*`, `build.ps1`, `package*.ps1`. Если увидишь чужие незакоммиченные изменения в других файлах —
не откатывай.

## Отчёт
По `AGENTS.md`, раздел 6: Изменения / Проверки / Ограничения / Вопросы интегратору. Коротко и по-русски.
