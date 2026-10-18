# Группы: chooser, fallback, DLL и аварийное восстановление

Продолжение этапа 5. Проверяются настоящие core/DLL/окна другого процесса на отдельном
desktop, не подмена backend моками. Рабочая Сетка и пользовательский INI не менялись.
Сборка и запуск — только `C:\dev\AetherUI\build-codex`.

## Изменения

- `tests/tiling_groups_integration.hpp`: группировка теперь начинается через настоящий
  пункт меню панели и оба popup-шагa выбора источника/назначения. Внешний MSAA-клиент
  выбирает конкретные foreign windows по уникальным fixture-названиям, не индексам списка.
  Затем тот же сценарий проходит через поиск лаунчера при действительно выгруженной панели.
- Этот helper проверяет переключение UI ownership panel → launcher → panel, отсутствие
  дублированных полос, фактическую выгрузку/загрузку launcher.dll и windows.dll,
  восстановление manager-owned minimize и отсутствие выдуманной persist-группы после
  нового экземпляра windows.dll. Удержанные MSAA-интерфейсы отключаются после unload
  и не управляют новым lifetime DLL.
- Добавлен отдельный crash core именно в режиме Groups: один неактивный tab нативно
  свёрнут менеджером, другое окно свёрнуто пользователем, затем все скрыты пространством.
  Независимый watchdog после TerminateProcess возвращает окна, очищает ownership,
  восстанавливает исходную геометрию и сохраняет genuine user minimize.
- `tests/integration.cpp`: вызов этого crash-сценария в обязательном полном прогоне.
- `src/ui_menu.hpp`: исправлен реальный дефект lifetime общего kit popup. Прежде
  `AetherUI.Menu` регистрировался с HINSTANCE core и WndProc из первой открывшей меню DLL;
  после её выгрузки оставалась регистрация со старым callback. Теперь HINSTANCE определяется
  по адресу самого menu proc, создание использует тот же instance, а popup освобождает
  регистрацию после закрытия. При вложенном submenu внешний живой HWND сохраняет класс
  до закрытия родителя; глобального `done`, переживающего валидность класса, больше нет.
- `src/launcher.cpp`: group chooser использует существующий `menuOpen` guard, как power menu,
  чтобы WM_ACTIVATE дочернего popup не закрывал окно лаунчера посреди выбора.
- `tests/tiling_groups_ui.cpp`: дополнительная проверка освобождения оконного класса
  после настоящего paged popup. Число UI-проверок увеличилось с 60 до 61.

Общие файлы из специального списка AGENTS.md в этом продолжении не менялись.
`ui_menu.hpp` — общий UI-kit; правка только в регистрации/создании/освобождении класса,
без изменения стиля меню, идентификаторов или Host ABI. Коммитов нет, чужие правки не откатывались.

## Проверки

Smoke: `build-codex/tiling-group-lifecycle-smoke-tests.log`, код 0,
**73 group integration smoke checks passed**. Включает настоящий chooser, launcher-only,
UI ownership и реальную выгрузку DLL; crash проверяется в полном прогоне.

Полный `.\build.ps1 -Tests -OutputDirectory build-codex`: код 0, итоговый Built,
FAIL — 0. Лог: `build-codex/tiling-group-lifecycle-full-tests.log`.

| Набор | Проверок |
|---|---:|
| Unit | 599327 |
| Smart model | 132846 |
| Scene/transactions | 216394 |
| Win32/workspace | 3127 |
| Saved layout memory | 69004 |
| Ribbon model/native | 373751 |
| Group model/BSP | 2476436 |
| Group native | 48 |
| Group UI/accessibility | 61 |
| Feedback/settings UI | 1172 |
| Integration | 465 |
| Files UI/preview/DPI | 144 |
| Hot swap / optimizer / shell | 4 / 10 / 8 |

Один SKIP clipboard: private window station требует повышения прав. Прежний отменённый UAC
не повторялся. Известные предупреждения autostart/unit к этой работе не относятся.

Промежуточный отказ после panel unload сохранён:
`build-codex/tiling-group-lifecycle-menu-class-interim-tests.log`.
Исправлены lifetime WndProc и guard самого popup, а не убрана проверка реального unload.
В итоговом логе отдельно есть подтверждения group watchdog и исходной foreign геометрии.

`git diff --check` проходит. Core и watcher снова запущены из `build-codex`.
SHA-256 рабочего INI до/после проверок:
`EE83844FBDECFA924F8E1170F5528AAED43A6472109EED0A0D4F76C18B613991`.

Внешний вид в этом продолжении не менялся, новых снимков нет. Ранее осмотренный настоящий
renderer: `docs/shots/codex-tiling-groups-strip-ru.png`, `docs/shots/codex-tiling-groups-menu-ru.png`.

## Ограничения

- Это fixtures на изолированном desktop, не полноценная приёмка Chromium/Electron/Store,
  реального Alt+Tab, повышенных окон, screen reader speech и всех native drag/resize жестов.
- Вручную свёрнутый tab пока открывается через обычную панель задач/Alt+Tab, а не кнопкой вкладки.
- Нет групповых сохранённых шаблонов и связанной межпространственной отмены.
  Длительные CPU/GPU/frame budgets, физические hotplug/mixed-DPI и пользовательская приёмка
  остаются открытыми воротами. У владельца один монитор.

## Вопросы интегратору

Дополнительных действий для этого подэтапа не требуется. Группы сохраняются opt-in экспериментом;
общая задача ещё не завершена и рабочая раскладка не переключается автоматически.
