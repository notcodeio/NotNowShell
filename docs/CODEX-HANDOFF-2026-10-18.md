# Передача работы Codex → Claude

Дата сверки: 18 октября 2026, Europe/Moscow. Репозиторий: `C:\dev\AetherUI`.
Это сводка всей накопленной работы Files/тайлинга и её проверенного текущего состояния,
а не утверждение о завершении всех этапов продукта. При передаче исходники и логи важнее старых отчётов.

## 1. Изменения

### 1.1. Как принять эту работу

1. Прочитать `AGENTS.md`, этот файл, `docs/TILING-PRODUCT-DESIGN.md`, `docs/TILING-PROGRESS.md`.
2. Проверить актуальные `git status --short`, `git diff`, untracked-файлы и последние логи.
   `git diff --stat` не показывает новые untracked-заголовки, в которых находится значительная часть реализации.
3. Не откатывать и не присваивать весь общий diff одному агенту. Есть параллельные/чужие изменения.
   Не выполнять массовые add/commit/reset/checkout/cleanup. Историю интегрирует владелец/интегратор.
4. Единственная разрешённая папка сборки и запуска: `C:\dev\AetherUI\build-codex`.
   Не создавать другие build-* и не пересобирать чужие каталоги.
5. Применять изменения к исходникам в `src`, `tests`, `docs`, а не только копировать exe/DLL.
   Build-каталог не заменяет исходники или Git-историю.

На момент сверки HEAD: `8d8dabf` — `docs: update launcher preferences status and remaining checks`.
Ранние встроенные настройки уже присутствуют в истории, в частности `da8f9cb` —
`Embed validated live preferences inside launcher`. Они не отображаются целиком в текущем diff.
В последних продолжениях Codex коммитов, веток и изменений индекса не создавал.
Авторство всей истории нельзя выводить из наличия файлов или имени автора Git-коммита.

### 1.2. Files: переработка интерфейса и функциональности

- Вместо прежней панели стандартных кнопок и простой таблицы — собственный интерфейс в общем UI-kit:
  тёмная тема, акцент проекта, векторные значки, компактные действия, вкладки папок,
  навигация, поиск, боковая навигация по избранным расположениям и дискам, строка состояния.
- Работа с папками во вкладках: отдельные путь, история, поиск и выделение; переключение/закрытие
  вкладки не смешивает состояние соседних вкладок.
- Back/Forward/Up, ввод пути, фильтрация, inline rename, создание папки; сохранены файловые операции
  copy/cut/paste/delete и существующие проверки ошибок. Не заявляется переписывание всего backend операций.
- Сделан реальный режим сетки, а не только кнопка: раскладка карточек, прокрутка и выбор;
  режим списка также сохранён. Есть клавиатурное управление и EN/RU строки.
- Справа теперь не только сведения: реализованы текстовый и графический предпросмотр.
  Неподдерживаемое/пустое/недоступное содержимое имеет отдельное состояние.
- Предпросмотр вынесен в worker, результаты привязаны к поколению запроса;
  устаревший результат не заменяет уже выбранный файл. Чтение/декодирование имеют ограничения.
  Текст: UTF-8/BOM и UTF-16 LE/BE, проверка ошибок и обрезки, прокрутка текста.
  Изображения: WIC, проверка размеров, уменьшение preview; это не просмотрщик всех форматов.
- Добавлены регрессии настоящего UI, сетки, preview и программных переходов DPI.
  Физический mixed-DPI на двух мониторах этими проверками не подменяется.

Основные файлы: `src/files.cpp`, `src/ui_files.hpp`, `src/files_preview.hpp`,
`tests/files_ui.cpp`; интеграционные сценарии — `tests/integration.cpp`.
Локализация/сборка затрагивают общие `src/strings.hpp`, `build.ps1`, `CMakeLists.txt`.

### 1.3. Продуктовая основа нового тайлинга

- Зафиксирован план для обычного пользователя: предсказуемость, отсутствие самовольных
  групп/переходов пространств, минимальная обязательная настройка, объяснимый overflow и возврат.
  Omarchy/Hyprland — ориентир сценариев, не обещание Linux-compositor возможностей на Win32.
- Старые Master/Grid/Columns/Monocle сохранены. Smart — отдельный режим;
  Ribbon/Groups — отдельные явно включаемые эксперименты. Рабочая Grid не заменялась автоматически.
- Smart использует устойчивое бинарное дерево разделений, а не полное построение сетки на каждом событии.
  Сохраняются желаемые пропорции и место временно неактивного окна; соблюдаются текущие минимумы.
- HWND отделён от поколения/lifetime клиента. Закрытое или повторно использованное окно не считается
  прежним листом. Чистая модель не вызывает чужие окна и не хранит их заголовки.
- Native-минимумы опрашиваются ограниченно: максимум два запроса по 8 мс за refresh,
  с кешем и приоритетом ещё не измеренных окон. Проверено и исправлено применение бюджета к Ribbon.
- Native-позиционирование имеет подтверждение, cooldown и ограниченные повторы.
  Отказывающееся окно не загоняется в бесконечный цикл; доступен floating с объяснением и явный retry.
- Include/exclude, правила маршрутизации, fullscreen, скрытие пространств и пользовательское floating
  учитываются отдельно. Нельзя превращать fullscreen в старое оконное положение при штатном release/watchdog.

Файлы: `src/tiling_tree.hpp`, `src/smart_tiling.hpp`, `src/tiling_routing.hpp`, `src/windows.cpp`.

### 1.4. Мышь, транзакции, мониторы и Undo

- Общие типы зон и hit testing; preview рассчитывается тем же решателем на копии модели,
  что и commit. Есть подсветка зон и немодальное объяснение отказа.
- Перетаскивание, вставка относительно окна, обмен, изменение пропорций, отмена и закрытие во время drag.
  Неуспешный жест не оставляет наполовину изменённое дерево или маршрутизацию.
- Сцена объединяет деревья мониторов текущего пространства. Межмониторный перенос/обмен сначала
  валидирует обе стороны, их минимумы и итоговую геометрию; commit выполняется транзакционно.
- Идентичность мониторов основана на device-interface path, когда он доступен; есть кеш и GDI fallback.
  Порядок перечисления не используется как постоянный ключ. Предпочтение отключённого устройства сохраняется.
- Направленный фокус/обмен, Undo до 20 снимков на пространство; позднее открытые окна сохраняются,
  закрытые lifetime не воскрешаются. Неподходящий снимок не применяется насильно.
- Перенос Smart-окна между пространствами получил связанную историю источника/назначения.
  Undo доступен с обеих сторон, включая пустой источник; более поздние изменения второго пространства
  не затираются молча. Физическая смена топологии ещё требует приёмки.

Файлы: `src/tiling_types.hpp`, `src/tiling_interaction.hpp`, `src/tiling_scene.hpp`,
`src/monitor_identity.hpp`, `src/tiling_workspace.hpp`, `src/ui_tiling_feedback.hpp`,
`src/smart_tiling.hpp`, `src/windows.cpp`; подключение команд/событий — core/panel/launcher/common.

### 1.5. Настройки и доступность

- Поверх уже встроенных в лаунчер настроек добавлены Smart-пресеты, реальные solver-миниатюры,
  направление вставки, include/exclude и расширенные необязательные сочетания.
- Пресет меняет согласованные ключи одной INI-транзакцией. Сброс относится только к текущему разделу
  и требует подтверждения; неизвестные ключи и другие разделы сохраняются.
- Необязательные клавиши пусты по умолчанию. Проверяются опасные сочетания, дубликаты,
  конфликты с основными командами и аварийным выходом, в том числе при ручном INI.
- Feedback работает с панелью или через launcher fallback. Отключённые пользователем UI-модули
  не включаются автоматически только ради уведомления; при отсутствии обоих остаётся лог.
- Canvas-настройки и kit-меню получили MSAA/IAccessible: имена, роли, состояния, значения,
  ошибки, координаты, фокус и действия с устойчивыми ID/cookie жизненного цикла.
- COM-провайдер находится в core, а не в выгружаемой DLL. Старый внешний клиент после unload
  безопасно отключается и не управляет новым экземпляром страницы. Проверено межпроцессно.
- Исправлена регистрация `AetherUI.Menu`: WndProc принадлежит конкретной DLL, и класс не должен
  оставаться зарегистрированным через HINSTANCE core со ссылкой на уже выгруженный код.
  В launcher chooser добавлена защита от скрытия лаунчера на время открытого popup.

Файлы: `src/accessibility_types.hpp`, `src/accessibility_provider.hpp`, `src/main.cpp`,
`src/ui_settings_model.hpp`, `src/ui_settings_page.hpp`, `src/ui_tiling_preview.hpp`,
`src/ui_menu.hpp`, `src/launcher.cpp`, `src/panel.cpp`, `src/strings.hpp`, `src/common.hpp`.
Не следует приписывать текущему diff всю историческую реализацию настроек или микшера:
часть ранней работы уже в HEAD; `src/mixer.cpp` в текущем status не изменён.

### 1.6. Оформление и измеренная оптимизация

- Активная рамка рисуется собственным прозрачным click-through/noactivate слоем.
  Чужому приложению не переписываются оконные стили, DWM-цвета или содержимое.
- Цвет из темы, системный Highlight для high contrast; толщина 1–4 DIP, ограниченный fade.
  Учитываются reduced motion/системные настройки анимаций; неподвижный слой не имеет вечного render-таймера.
- Рамка убирается при неподходящем foreground, fullscreen, сворачивании, native меню/MOVESIZE и unload.
- Refresh coalescing сокращён с 80 до 16 мс; первая проверка native-позиции — со 100 до 16 мс.
  Это не сокращение защитного cooldown отказов 250 мс и не увеличение лимита трёх попыток.
- Добавлен opt-in межпроцессный performance-стенд с Master/Grid/Smart и 1/2/3/5/7/10/20 native-окнами,
  профилями windows-only/full-ui и отдельными логами. Он не запускается автоматически обычным -Tests.
- Исторический Smart/20 windows-only p95 снизился с 96.017 до 33.031 мс по методике отчёта.
  Это не GPU/input-to-photon и не обещание аналогичных процентов ускорения всех приложений.

Файлы: `src/ui_tiling_frame.hpp`, `src/render.hpp`, `src/main.cpp`, `src/smart_tiling.hpp`,
`tests/tiling_performance.cpp`; UI-опции и тесты в соответствующих settings/UI/integration файлах.

### 1.7. Сохранённые Smart-шаблоны

- Явный opt-in `windows/layoutMemory=1`, по умолчанию выключен.
  Сохраняется дерево текущего пространства; приложения/файлы не запускаются.
- Селекторы используют image path/class, не HWND/PID/названия документов.
  Неоднозначные одинаковые окна не сопоставляются наугад; интерактивного выбора соответствий пока нет.
- Версионированный ограниченный формат AUILAY01, CRC32, проверка структуры и размеров.
  Запись через собственный temporary/Flush/ReplaceFile/backup, обработка частичного отказа замены.
- Перед восстановлением проверяются текущие окна, минимумы и доступные мониторы; есть Undo.
  Save/Restore доступны из панели/лаунчера. Выгрузка/перезагрузка windows.dll покрыта тестами.
- Нет фонового автосохранения при каждом движении и автоматического восстановления всей сессии.

Файлы: `src/tiling_memory.hpp`, `src/tiling_memory_file.hpp`, `src/tiling_memory_options.hpp`,
`src/smart_tiling_memory.hpp`, расширения дерева/команд/UI; `.gitignore` исключает layout-файлы.

### 1.8. Ribbon: экспериментальная лента

- Отдельный `layout=ribbon`: дискретная область просмотра целых столбцов с порядком и выбранным окном.
  Это не плавная compositor-прокрутка Hyprland и не clipping чужих HWND.
- Невидимые столбцы нативно сворачиваются; окна остаются обычными задачами, не уходят за экран
  и не получают WS_EX_TOOLWINDOW ради сокрытия. Перед выбором есть понятное предупреждение.
- Width/reorder/navigation/Undo, защита popup-владельцев, native restore и ограниченные попытки.
- Ownership `AetherUI.RibbonParked` содержит PID менеджера. Пауза/выход/watchdog освобождают
  только собственное сворачивание, а не пользовательское.

Файлы: `src/tiling_ribbon.hpp`, `src/ribbon_tiling.hpp`, интеграция windows/settings/panel/launcher.

### 1.9. Groups: модель, геометрия, UI и последние исправления

- Отдельный `layout=groups`, только явное создание; одно окно — одна группа, без вложенности.
  Чистая модель membership и BSP-доска разделяют ID группы, синтетический leaf и поколение реального HWND.
- Группа занимает тайл с учтённой 28-DIP полосой вкладок; есть select, previous/next, detach,
  dissolve, Undo, перестановки слотов, фокус и native resize.
- Полоса в стиле проекта: мышь/клавиатура/MSAA, доступные вкладки, переполнение и постраничное меню.
  Есть явный chooser источника/назначения в панели и поисковые действия лаунчера.
  При отключённой панели UI обслуживается launcher fallback, без дублирования полос.
- Неактивные окна нативно сворачиваются тем же проверенным механизмом Ribbon.
  Метка `AetherUI.RibbonParked` намеренно общая: recovery/user-minimize уже умеют отличать владение.
- Проверены реальная выгрузка/загрузка panel/launcher/windows DLL, отключение старого MSAA-провайдера,
  работа chooser после unload и независимый watchdog при crash с parked/user-minimized/hidden окнами.
- На настоящих Brave + Files обнаружена и исправлена гонка restore acknowledgment:
  старое подтверждение не переводит новое сворачивание в floating; новый MINIMIZESTART завершает
  устаревшее ожидание, когда не выполняется обратный restore. Отказные логи сохранены.
- Последнее улучшение: вручную свёрнутая вкладка теперь actionable. Явный выбор, MSAA и previous/next
  восстанавливают её через bounded ownership-переход. Обычный refresh ручное сворачивание не отменяет.

Файлы: `src/tiling_groups.hpp`, `src/tiling_group_layout.hpp`, `src/group_tiling.hpp`,
`src/tiling_group_ui_types.hpp`, `src/ui_tiling_groups.hpp`, `src/ribbon_tiling.hpp`,
`src/windows.cpp`, `src/ui_menu.hpp`, panel/launcher/core и соответствующие тесты.

### 1.10. Реальные приложения и безопасность тестов

- Новый opt-in `tests/tiling_applications.cpp` запускает установленный Brave `155.1.97.59`
  и настоящий AetherUIFiles, а не поддельные Chromium-class fixtures.
- Приватный desktop не переключается на экран пользователя. Профиль браузера новый и пустой,
  под `build-codex/application-test-PID`; при политике UserDataDir стенд отказывается запускаться.
- Процесс запускается suspended и возобновляется только после назначения собственному kill-on-close Job.
  Нет отключения sandbox, remote debugging, входа в аккаунт или использования обычного профиля.
  Открывается about:blank; ограничение фоновой сети не означает гарантированно офлайн-режим.
- Проверяются native-геометрия, disjoint/границы монитора, смена режимов, floating, пространства,
  Ribbon/Groups, user minimize, восстановление исходной геометрии, завершение watcher и пустой Job.
- Для быстрого смещения/возврата используется root location WinEvent: опрос мог пропускать
  уже завершившееся восстановление между двумя измерениями.

### 1.11. Карта новых исходников и тестов для интеграции

Кроме перечисленных выше новых исходников, новые тестовые файлы текущего продолжения:

```text
tests/files_ui.cpp
tests/settings_accessibility.hpp
tests/tiling_applications.cpp
tests/tiling_compatibility.hpp
tests/tiling_groups.cpp
tests/tiling_groups_integration.hpp
tests/tiling_groups_native.cpp
tests/tiling_groups_ui.cpp
tests/tiling_memory.cpp
tests/tiling_memory_integration.hpp
tests/tiling_memory_model.hpp
tests/tiling_model.hpp
tests/tiling_performance.cpp
tests/tiling_ribbon.cpp
tests/tiling_ribbon_integration.hpp
tests/tiling_scene.hpp
tests/tiling_smart.hpp
tests/tiling_ui.cpp
tests/tiling_workspace.hpp
```

Накопленные изменения существующих файлов, относящиеся к этой работе:

```text
.gitignore
CMakeLists.txt
build.ps1
config/aetherui.ini
shell.ps1
src/common.hpp
src/files.cpp
src/launcher.cpp
src/main.cpp
src/panel.cpp
src/recovery.hpp
src/render.hpp
src/strings.hpp
src/ui_menu.hpp
src/ui_settings_model.hpp
src/ui_settings_page.hpp
src/windows.cpp
tests/integration.cpp
tests/optimizer.ps1
tests/shell.ps1
tests/tiling.cpp
```

Это перечень файлов с нашими изменениями, не разрешение принять каждый из них целиком без review:
файл мог содержать и чужие изменения. Общие файлы особенно важно интегрировать по фрагментам.
`build.ps1`/CMake добавляют тестовые цели и opt-in Performance/Applications;
`shell.ps1` больше не требует удалённую архитектурой settings.dll;
optimizer/shell тесты используют выбранную сборку и изолированные состояния.
В `config/aetherui.ini` дополнения экспериментов не включают их в рабочем профиле.

НЕ включать автоматически как работу Codex: текущие изменения `CLAUDE.md`, `AGENTS.md`,
`docs/shots/modules-full.png`, `docs/shots/launcher-check.png`, `docs/shots/modules-vertical.png`.
`.zig-cache-codex` — технический кеш, не исходники для коммита.

### 1.12. Документы и скриншоты

Актуальная последовательность подробных отчётов:

```text
docs/TILING-PRODUCT-DESIGN.md
docs/TILING-PROGRESS.md
docs/TILING-STAGE1-REPORT.md
docs/TILING-STAGE3-REPORT.md
docs/TILING-TRANSACTIONS-REPORT.md
docs/TILING-SETTINGS-REPORT.md
docs/TILING-FRAME-REPORT.md
docs/TILING-WORKSPACE-REPORT.md
docs/TILING-ACCESSIBILITY-REPORT.md
docs/TILING-PERFORMANCE-REPORT.md
docs/TILING-MEMORY-REPORT.md
docs/TILING-RIBBON-REPORT.md
docs/TILING-GROUPS-REPORT.md
docs/TILING-GROUPS-NATIVE-REPORT.md
docs/TILING-GROUPS-UI-REPORT.md
docs/TILING-GROUPS-LIFECYCLE-REPORT.md
docs/TILING-APPLICATIONS-REPORT.md
docs/TILING-GROUPS-RESTORE-REPORT.md
```

Старые отчёты описывают промежуточные состояния. Например, отсутствие UI в первом отчёте модели
не означает его отсутствия сейчас; последний прогон и новый progress имеют приоритет.

Новые/относящиеся к текущему продолжению снимки, каталог `C:\dev\AetherUI\docs\shots`:

```text
codex-files-kit-en.png
codex-files-kit-ru.png
codex-files-grid-image.png
codex-files-grid-text.png
codex-preferences-accessible-root-ru.png
codex-preferences-accessible-windows-ru.png
codex-tiling-settings-ru.png
codex-tiling-settings-advanced-ru.png
codex-tiling-drop-ru.png
codex-tiling-notice-ru.png
codex-tiling-frame-ru.png
codex-tiling-frame-settings-ru.png
codex-tiling-workspace-undo-ru.png
codex-tiling-memory-settings-ru.png
codex-tiling-ribbon-choice-ru.png
codex-tiling-groups-strip-ru.png
codex-tiling-groups-menu-ru.png
```

Ранние снимки уже присутствуют в истории: `codex-preferences-root-{en,ru}.png`,
`codex-preferences-appearance-{en,ru}.png`, `codex-preferences-panel-{en,ru}.png`,
`codex-preferences-validation-{en,ru}.png`, `codex-settings-kit-{en,ru}.png`, `codex-mixer-kit-ru.png`.
Их наличие не подтверждает новое визуальное тестирование каждого старого сценария в текущем продолжении.
Групповые strip/menu снимки — настоящий renderer на fixtures, НЕ скриншоты скрытого Brave-теста.
Последние исправления поведения оформление не меняли, новых снимков для них нет.

## 2. Проверки

### 2.1. Последняя подтверждённая сборка

Полный прогон: `build-codex/tiling-group-user-minimize-full-tests.log`.
Результат: **код 0, Built, 0 FAIL, 1 SKIP**. Не писать «без пропусков».

| Набор | Итоговые checks passed |
|---|---:|
| Unit всего | 599327 |
| Tiling model | 132846 |
| Scene/transactions | 216394 |
| Win32/workspace | 3127 |
| Layout memory | 69004 |
| Ribbon model/native | 373754 |
| Group model/BSP | 2476436 |
| Group native | 59 |
| Group strip UI/accessibility | 61 |
| Feedback/settings UI | 1172 |
| Integration | 468 |
| Files UI/preview/DPI | 144 |
| Hot swap preconditions | 4 |
| Optimizer / shell | 10 / 8 |
| Настоящие 3 Brave + Files | 216 |

Повтор на той же сборке с 7 Brave + Files:
`build-codex/tiling-group-user-minimize-repeat-7-tests.log` — **232 проверки, код 0, 0 FAIL, 0 SKIP**.
Это отдельный application-стенд, не повтор всего общего набора без clipboard-пропуска.
Standalone native-регрессии: `build-codex/tiling-group-user-minimize-native-tests.log` — 59.
При подготовке этой передачи повторно прочитаны логи и проверен diff; весь suite заново не запускался.

Последний смешанный прогон: 40 native roundtrip отсчётов, p50 30.887 мс, p95 32.540 мс;
idle 30002.211 мс, CPU только core 31.250 мс (0.104% одного логического CPU), наблюдаемых сдвигов 0.
Замер включает native-приложение/очередь/опрос, НЕ браузерный контент, DWM/GPU, watcher и input-to-photon.
Это короткий idle, не длительный стресс-тест. Нулевые CPU в других логах — точность счётчика, не доказательство нулевой работы.

Исторические промежуточные FAIL-логи сохранены, не удалялись ради зелёного отчёта:
`tiling-applications-mixed-smoke-tests.log`, `tiling-applications-ack-interim-full-tests.log`,
`tiling-applications-displacement-observer-interim-tests.log`,
`tiling-group-lifecycle-menu-class-interim-tests.log`; подробности исправлений — в этапных отчётах.

### 2.2. Воспроизведение

Из `C:\dev\AetherUI`, отдельный кеш Zig, только build-codex:

```powershell
$env:ZIG_GLOBAL_CACHE_DIR="$PWD\.zig-cache-codex"
$env:ZIG_LOCAL_CACHE_DIR="$PWD\.zig-cache-codex\local"
./build.ps1 -Tests -OutputDirectory build-codex
```

С настоящими приложениями, явно выбранный установленный браузер:

```powershell
./build.ps1 -Tests -Applications -Browser 'C:\Program Files\BraveSoftware\Brave-Browser\Application\brave.exe' -ApplicationWindows 3 -ApplicationIdleSeconds 30 -OutputDirectory build-codex
```

Повтор без пересборки:

```powershell
./build-codex/tiling-application-tests.exe 'C:\dev\AetherUI\build-codex\AetherUI.exe' 'C:\Program Files\BraveSoftware\Brave-Browser\Application\brave.exe' 7 2 'C:\dev\AetherUI\build-codex\AetherUIFiles.exe'
```

Перед пересборкой остановить только core/watcher с точным executable path этой сборки:
штатный `AetherUI.exe --quit`, ожидание выхода обоих процессов; после — запуск этой же сборки скрыто.
Не завершать все одноимённые процессы системным wildcard. Перед/после проверить хеш рабочего INI.
В стендах не использовать пользовательский desktop/config/profile. CMake-цели добавлены,
но отдельный CMake build в этой работе не подтверждён; проверен Zig/build.ps1.

### 2.3. Рабочее состояние при передаче

- Core и независимый watcher запущены из `C:\dev\AetherUI\build-codex\AetherUI.exe`.
- Рабочий конфиг `C:\dev\AetherUI\build-codex\aetherui.ini`: Grid, не Ribbon/Groups.
- SHA-256, совпадающий до/после последних тестов:
  `EE83844FBDECFA924F8E1170F5528AAED43A6472109EED0A0D4F76C18B613991`.
- В этом конфиге `indicators=layout,network,sound,battery,files`, `aetherui.ini.bak` существует.
- `%APPDATA%\AetherUI\aetherui.ini` при текущей сверке НЕ найден. Нельзя заявлять, что первоначальное
  задание про именно этот APPDATA-путь сейчас подтверждено. Не создавать его только ради отчёта:
  сначала выяснить, какой профиль пользователь хочет применять.
- `git diff --check` проходит. Все исходные изменения находятся в общем working tree;
  исходники/документы не исчезают от удаления build-папок, но профили/логи/backup внутри них уникальны.

## 3. Ограничения и оставшаяся работа

1. Общая задача «доделать все этапы» НЕ завершена. Наличие миллионов модельных проверок
   не означает готовность всех пользовательских сценариев и аппаратных конфигураций.
2. Clipboard: `SKIP clipboard tests: private window station requires an elevated run`.
   UAC раньше отменён; пользователь ответил «Повторить UAC-тест позже». В последних шагах повышение
   не повторялось. Для будущего отдельного прогона предусмотрен `-ElevateClipboardTests`.
3. Один физический монитор. Реальные mixed-DPI, отключение/подключение устройств, док-станции
   и смена портов не проверены. Геометрические/синтетические DPI-тесты их не заменяют.
4. Реальные Brave/Files проверены на приватном desktop. Нужна active-desktop приёмка мышью,
   Alt+Tab, полного набора native drag/resize/cancel, общих границ и внешнего системного перемещения.
5. Нужны Electron/Store, повышенные окна и расширенная совместимость настоящих приложений;
   Brave не является доказательством совместимости всего Chromium/Electron-стека.
6. Нужны длительный idle/стресс, GPU/DWM/frame budgets, RAM-профиль в долгой сессии.
   Текущие тайминги нельзя рекламировать как input-to-photon или универсальный FPS/CPU результат.
7. Нужна ручная приёмка настроек/пресетов, high contrast/reduced motion и озвучивания screen reader.
   Межпроцессный MSAA реализован и проверен, но это не проверка качества речи NVDA/Narrator.
8. Для Smart-шаблонов нет интерактивного сопоставления одинаковых окон/полного UX миграции app/device path.
   Отказ при неоднозначности безопасный, но не завершённый пользовательский сценарий.
9. Для Groups нет сохранённых групповых шаблонов и связанной межпространственной отмены групп.
   Ribbon остаётся дискретным viewport; не называть его плавным Hyprland scrolling.
10. Есть старые предупреждения в autostart/unit, не относящиеся к текущим изменениям;
    unrelated исправления не включались в работу тайлинга.

### Очистка build-данных

Пользователь просил не плодить сборки и удалять только свои старые папки.
Новые сборки не создаются: всё компилируется в build-codex. Но нельзя обещать, что все старые
каталоги уже удалены. Ранее очистка некоторых служебных папок была отклонена средой;
попытка удалить собственные `application-test-*` составной PowerShell-командой с
`Remove-Item -LiteralPath $path -Recurse -Force` отклонена до выполнения: `rejected: blocked by policy`.
Удаление другим инструментом/языком не повторялось. Профили/логи остаются внутри build-codex.
Это не дополнительные версии сборки, но и не удалённые данные. Чужие каталоги не удалять.
Исторические отказы и служебные каталоги также описаны в STAGE1/FRAME/APPLICATIONS отчётах.

## 4. Вопросы интегратору / следующий шаг

- Принять работу через review исходников и untracked-файлов, а не копированием одной build-папки
  или массовым коммитом всего status. Общие файлы согласовать по фрагментам с параллельными правками.
- Использовать последний отчёт `TILING-GROUPS-RESTORE-REPORT.md` и свежие логи как текущее состояние;
  не считать старые промежуточные ограничения исчезнувшими без соответствующего нового доказательства.
- Не переключать рабочую Grid в эксперимент без явного действия пользователя.
- Продолжать по незакрытым воротам `TILING-PROGRESS.md`: приоритет — реальный пользовательский
  drag/focus/Alt+Tab и долговременная производительность, затем неоднозначное восстановление/дальнейший UX.
- Физические два монитора сейчас недоступны, UAC запрошен на потом. Не блокировать ими всю
  доступную разработку, но и не объявлять соответствующие пункты проверенными.

Короткий текст для передачи Claude:

> Прими текущую работу Codex в C:\dev\AetherUI. Сначала прочитай AGENTS.md,
> docs/CODEX-HANDOFF-2026-10-18.md и docs/TILING-PROGRESS.md, затем проверь status/diff/untracked
> и последние логи. Собирай только в build-codex, сохраняй рабочий INI и чужие правки.
> Последний full: 0 FAIL, 1 отложенный clipboard SKIP, integration 468, реальные приложения 216;
> повтор 7 Brave + Files — 232. Выполнено много этапов, но весь продуктовый план ещё не закрыт.
> Не коммить и не удаляй ничего массово; сначала отдели изменения и перечисли оставшиеся ворота.
