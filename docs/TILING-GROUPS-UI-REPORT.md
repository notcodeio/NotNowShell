# Группы: интерфейс вкладок и явное объединение

Продолжение этапа 5. Последующая приёмка chooser/DLL/watchdog описана в
`TILING-GROUPS-LIFECYCLE-REPORT.md`; её результаты уточняют исторические ограничения ниже.
Группы доступны как отдельный эксперимент, не становятся режимом
по умолчанию и не входят в обычный цикл раскладок. Рабочий профиль остался в Grid.
Этот отчёт не закрывает остальные ворота полного плана `TILING-PRODUCT-DESIGN.md`.

## Изменения

- `src/ui_tiling_groups.hpp`: собственная полоса вкладок в стиле общего UI-kit,
  Direct2D/DirectComposition с GDI fallback. Цвета/шрифт берутся из темы.
  Полоса занимает ранее зарезервированные 28 DIP, не закрывает заголовок или содержимое приложения.
  Выбранная вкладка видна даже при переполнении; есть предыдущая/следующая, полный список,
  контекстные отделение/роспуск/Undo. Длинные списки разбиты на ограниченные страницы.
  Узкая полоса оставляет доступ к полному списку вместо рисования поверх чужого окна.
- Мышь, колесо, стрелки, Tab и контекстное меню не требуют новых глобальных сочетаний.
  Hover-анимация заканчивается и снимает таймер; учитываются reduced motion/INI motion и
  системный high contrast. Нет постоянной перерисовки или отдельного resident-процесса.
- Core-owned MSAA exposes PAGETABLIST/PAGETAB и кнопки. Offscreen-вкладки остаются в дереве;
  стабильные child ID не переиспользуются после закрытия клиента. Уничтоженный strip
  отключает удержанный accessibility object. Alt+F4 на полосе возвращает приложение,
  не уничтожая живые controls группы. Родительские меню блокируют обновление strip до закрытия.
- `src/panel.cpp`: выбор режима с пояснением, «Объединить окна…» в общем/задачном меню,
  directed focus/swap и Undo. Для меню задачи уже выбран источник, затем выбирается назначение.
  В общем меню источник и назначение выбираются отдельно, на одном мониторе.
- `src/launcher.cpp`: локализованное действие «Объединить окна…» на вкладке «Система»/в поиске.
  Без панели лаунчер обслуживает полосы групп. Классы panel/fallback различаются и
  снимают регистрацию после уничтожения окон, чтобы не сохранять WndProc выгруженной DLL.
- `src/ui_settings_model.hpp`, `src/ui_settings_page.hpp`: отдельная опция Groups и
  предупреждение о сворачивании неактивных вкладок, без перенумерации старых accessibility ID.
  `src/ui_tiling_preview.hpp`: миниатюра реальной group BSP-доски, не условная сетка.
- `src/tiling_group_ui_types.hpp`: ограниченные versioned POD-снимок/запрос, до 128 групп,
  256 участников и 256 кандидатов; заголовки до 159 UTF-16 code units, только в памяти.
  `src/main.cpp`: core-owned query/command exports, только на UI-потоке, без удержания
  адреса функции windows.dll после вызова. Host ABI не изменён.
- `src/windows.cpp`: формирование снимка и проверка actual HWND + generation для обоих
  участников команды перед действием. UI не использует synthetic leaf key как HWND/поколение.
  Публикация strip сохраняется во время собственного pending restore: нет мигания и
  ненужного уничтожения provider между вкладками. Неактивный режим не создаёт UI-снимки постоянно.
- `config/aetherui.ini`: комментарий про явный режим; рабочий INI не заменялся.

Общие файлы: одно событие EV_GROUPS в `src/common.hpp`; 11 добавленных EN/RU идентификаторов
в `src/strings.hpp`; отдельный UI-тест в `build.ps1`/`CMakeLists.txt`.
Никаких новых build-папок, коммитов или изменений чужих файлов для этого продолжения нет.

## Проверки

Новый `tests/tiling_groups_ui.cpp`: **60 group strip UI/accessibility checks passed**.
Лог: `build-codex/tiling-group-ui-targeted-tests.log`.
Проверены EN/RU, Unicode, MSAA-роли и команды, стабильность child ID, отключение provider,
узкая полоса, независимый fallback-класс, повторные неизменные обновления и реальные mouse hit bounds,
Alt+F4, переход по страницам и выбор последней из 20 вкладок через настоящий kit popup.

`tests/tiling_groups_integration.hpp` расширен: настоящий core/panel создаёт strip,
внешний MSAA-клиент переключает foreign windows через новый core bridge; native restore
не требует синтетических событий. Provider сохраняет lifetime между переключениями и
отключается после роспуска. Smoke: **46 group integration smoke checks passed**,
`build-codex/tiling-group-ui-smoke-tests.log`.
`tests/settings_accessibility.hpp` выбирает новую опцию и проверяет пояснение до выбора.
`tests/tiling_ui.cpp` проверяет миниатюру из реального решателя.

Полный `.\build.ps1 -Tests -OutputDirectory build-codex` завершился с кодом 0:
`build-codex/tiling-group-ui-full-tests.log`, итоговый Built, FAIL — 0.
Результаты: unit 599327; Smart model 132846; scene 216394; Win32 3127; memory 69004;
ribbon 373751; group model/BSP 2476436; native groups 48; group UI 60;
feedback/settings UI 1172; integration 423; Files UI/DPI 144; hot swap 4; optimizer 10; shell 8.
Один SKIP clipboard: private window station требует повышения прав; прежний отменённый UAC
не повторялся. `git diff --check` и PowerShell parser проходят.
Core и watcher снова запущены из `build-codex`. SHA-256 рабочего INI до/после проверок:
`EE83844FBDECFA924F8E1170F5528AAED43A6472109EED0A0D4F76C18B613991`.

Промежуточный настоящий отказ lifetime сохранён в `tiling-group-ui-lifetime-interim-tests.log`.
Причина: запрос скрывал всю полосу, пока выбранное окно ещё было iconic в собственном restore,
и следующий запрос создавал новый provider. Исправлена публикация pending-owned restore,
а не ослаблена проверка удержанного accessibility object.
`tiling-group-ui-relative-path-interim-tests.log` — ошибка запуска smoke с относительным
путём executable/config; итоговый smoke использует абсолютные пути.
`tiling-group-ui-width-fixture-interim-tests.log` — затенённая переменная ширины в fixture,
не ошибка backend; исправлена сама геометрия повторного fixture.

## Визуальный осмотр

Настоящий компонент осмотрен через Computer Use на собственном preview-стенде:

- `docs/shots/codex-tiling-groups-strip-ru.png`
- `docs/shots/codex-tiling-groups-menu-ru.png`

Это реальный renderer с демонстрационными названиями, а не скриншот сгруппированных
пользовательских приложений. Рабочий режим ради снимков не менялся.
Preview создан внутри `build-codex`; его временный exe и процесс после осмотра удалены.

## Ограничения

- Вручную свёрнутые вкладки пока помечены недоступными; восстановление — через обычную панель
  задач/Alt+Tab. Это явно объяснено в UI, но дальнейшая пользовательская приёмка ещё нужна.
- Полный chooser источника/назначения реализован; отдельная межпроцессная автоматическая
  приёмка обоих popup-шагов и launcher-only сценария ещё не выполнена.
- Групповые resize/drag, физические hotplug/mixed-DPI, screen reader speech, high contrast
  и реальные Chromium/Electron/Store/повышенные окна не считаются принятыми по mock-стенду.
- Crash/watchdog именно в режиме групп, group UI при настоящей DLL unload/reload,
  новые CPU/GPU/frame budgets и групповые сохранённые шаблоны требуют дальнейшей работы.
  Исторические Smart/ribbon проверки не подменяют эти ворота.

## Вопросы интегратору

Группы оставлять экспериментом с явным выбором. Автоматически переключать рабочую Сетку
или назначать новый режим по умолчанию нельзя. Общая задача ещё не завершена.
