# Отчёт Codex — Shellarchy, 24.10.2026

Работа выполнена самостоятельно в `C:\dev\AetherUI-codex`, ветка `codex/review-2026-10-24`, исходная база `2763ba3`. Основная папка/ветка владельца не менялись; оттуда только читались компилятор и четыре reference.cs. Push/merge/rebase/reset/stash/создание веток не выполнялись. Полный набор **не зелёный**: integration остановился на проверке повторного запуска работника лаунчера. Это ограничение приёмки, а не скрытый успешный результат.

## 1. Изменения

### Документы

- `docs/REVIEW-CODEX-2026-10-24.md`: 25 находок с функциями, серьёзностью, уверенностью, воспроизведением и способом исправления; отдельно гипотезы производительности, доступность, выпуск и критическая оценка `2763ba3`. В таблице результата отмечено, что исправлено и что осталось.
- `docs/PLAN-DEV-2026.md`: горизонты 3/6/12 месяцев, 18 пакетов работ на итерации 2–4 недели, оценки дней/рисков/зависимостей, измеримые критерии и тесты; быстрые победы, критический путь Steam, 42 идеи с ценностью/сложностью/решением; отдельные планы оптимизации и следующего слоя редактора панели. Новые продуктовые решения предложены владельцу, не внедрены.
- `docs/codex-review-shots/panel-pressed.png` и `panel-cancelled.png`: собственный маленький fixture панели с производственной Direct2D-отрисовкой, до/после отмены. Это не снимки полноценной оболочки владельца и не доказательство мультимонитора.

### Исправления

| Файл | Что исправлено | Проверка |
|---|---|---|
| `src/config_transaction.hpp` | BOM в staged copy нового/пустого INI; отказ при неудачной Unicode-подготовке; прямой fallback только для успешно подготовленного непустого live-файла | Отсутствующий/пустой INI, транзакционная/одиночная запись CJK+кириллицы, отмена, отказ конвертации и побайтовая сохранность исходника |
| `src/archive_read.hpp` | Source range без переполнения; продвижение TAR без возврата к предыдущему заголовку; правильный пропуск имени/комментария/extra GZIP | Граничные ranges, hostile GNU/PAX TAR с ограниченным callback, GZIP optional fields; нормальные архивы и список TAR из ограниченного начала GZIP |
| `src/archive_read.hpp` | Отдельный guard однобайтового NextHeader 7z | 33-байтовый файл под libc++ extensive hardening: до правки процесс завершался с `-1073741795` (trap), после — штатный отказ |
| `src/panel.cpp` | Mouse-up не читает tasks за новым размером; capture loss/cancel снимают нажатие и состояние перетаскивания | Отдельный handler fixture, stale rectangle, живой Direct2D fixture |

Новые/дополненные тесты: `tests/config_regression_tests.hpp`, `codex_regression_tests.hpp`, `codex_regressions.cpp`, `panel_regressions.cpp`, `seven_header_regressions.cpp`, `archive_tests.hpp`, `panel_live_check.ps1`.

**Общий файл:** `tests/unit.cpp` — только четыре добавленные строки: два include и два вызова новых наборов. Другие общие файлы, включая `panel_layout.hpp`, не менялись. Запрещённые исходники, сборка/упаковка, third_party, tools, настройки Windows и рабочий INI владельца не редактировались. Новых зависимостей, сбора данных, сетевых функций и внедрения кода в процессы нет.

## 2. Проверки

Все команды — из `C:\dev\AetherUI-codex`, результаты сборки только в `build-codex`. Компилятор: `C:\dev\AetherUI\tools\compiler\ziglang\zig.exe`. До системных запусков проверялись tasklist и процессы тестов; перед полной командой чужих `*tests.exe` не обнаружено. Оба экземпляра владельца PID 2212/18372 из `C:\dev\AetherUI\build` не завершались.

### Целевые воспроизведения

- Исходный регрессионный harness: **17/39**, воспроизведены дефекты R01–R04. Это 22 красных утверждения, не 22 разных дефекта; в первоначальных проверках ranges два положительных результата также зависели от накопленного счётчика ошибочных callback. Их затем сделали независимыми. После исправлений — **39/39**. Окончательный набор сохраняет список TAR при ограниченном GZIP preview.
- После уточнения совместимости TAR: архивный corpus с регрессиями **51/51**. После нового guard 7z и нового corpus case, под extensive hardening: **52/52**. Повтор обусловлен изменениями в проверяемом коде, не попыткой повторить зелёный результат без причины.
- Панель до исправления: **1/3** в ветках capture/cancel; stale-click процесс завершился ненулевым кодом до success. После: **3/3** и **1/1**. Проверяется реальный `panel.cpp::proc`, подключённый к минимальному fixture; это не только проверка копии алгоритма.
- Однобайтовый 7z: исходный процесс `-1073741795`, после guard **1/1**. Усиленная проверка libc++ превращает выход за vector bounds в явный trap. Режим не подменяет полноценный ASan/fuzzing всего читателя.
- Последний `ShellarchyPeek.exe` повторно собран после последних изменений архивного читателя. Его UI-набор отдельно: **37 quick preview checks passed on isolated desktop**, exit 0.
- Отдельный набор панели: **20 panel auto-hide checks passed on isolated desktop**, exit 0; обычное/постоянное/максимизированное скрытие с реальным тестовым core, временным INI и fixture-окнами.

Оба последних набора, до которых полный скрипт не дошёл, собраны командами `zig c++` с теми же `testFlags`, `-municode` и Win32-библиотеками `user32/gdi32/shell32/ole32/dwmapi/advapi32/comctl32`: `tests/peek_ui.cpp → build-codex/peek-tests.exe`, `tests/panel_autohide.cpp → build-codex/panel-autohide-tests.exe`. Запущены последовательно:

```powershell
& .\build-codex\peek-tests.exe C:\dev\AetherUI-codex\build-codex\ShellarchyPeek.exe
& .\build-codex\panel-autohide-tests.exe C:\dev\AetherUI-codex\build-codex\Shellarchy.exe
```

Основные команды для повторения целевых проверок (подставлять абсолютный compiler из начала раздела):

```powershell
$compilerPath = 'C:\dev\AetherUI\tools\compiler\ziglang\zig.exe'
$testFlags = @('-std=c++17','-O2','-Wall','-Wextra','-Wno-missing-field-initializers','-Wno-cast-function-type-mismatch','-DUNICODE','-D_UNICODE','-target','x86_64-windows-gnu')
$hardening = @('-U_LIBCPP_HARDENING_MODE','-D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_EXTENSIVE')
& $compilerPath c++ @testFlags @hardening tests/codex_regressions.cpp -o build-codex/codex-regressions.exe -luser32 -ldwmapi
& .\build-codex\codex-regressions.exe
& .\build-codex\codex-regressions.exe archive
& $compilerPath c++ @testFlags @hardening tests/seven_header_regressions.cpp -o build-codex/seven-header-regressions.exe
& .\build-codex\seven-header-regressions.exe
$uiLibraries = @('-luser32','-lgdi32','-lshell32','-lole32','-ldwmapi','-ladvapi32','-lcomctl32','-luxtheme','-lwindowscodecs','-luuid','-loleaut32','-ld2d1','-ldwrite','-ld3d11','-ldxgi','-ldcomp')
& $compilerPath c++ @testFlags @hardening tests/panel_regressions.cpp -o build-codex/panel-regressions.exe @uiLibraries
& .\build-codex\panel-regressions.exe
& .\build-codex\panel-regressions.exe stale
# Явный живой fixture, 6.5 секунд; только своё окно, без запуска core/захвата Explorer:
& powershell -NoProfile -ExecutionPolicy Bypass -File tests/panel_live_check.ps1 -OutputDirectory build-codex
```

Это инструкция для будущего повтора, не утверждение о запуске каждого блока второй раз. Фактически live-скрипт исполнялся из `build-codex/live-panel.ps1`; сохранённый `tests/panel_live_check.ps1` имеет те же действия и параметризованный путь к выходной папке. Новый entrypoint проверен чтением, отдельно повторно не исполнялся.

### Живой рабочий стол

`panel-regressions.exe live`, временный INI через `GetTempFileName` и ConfigTransaction; настоящий Direct2D, адресные сообщения только своему HWND, без синтетических клавиш. Core, appbar, hooks, wallpaper service и takeover не запускались. Окно закрывается WM_CLOSE; временный INI удаляется.

Итог последней команды exit 0:

```text
live panel: direct=1 pressed=1 released=1 closed=1
desktop-before=0,48,3840,2160;1312570/2212/True;65770/5712/False
desktop-after=0,48,3840,2160;1312570/2212/True;65770/5712/False
desktop-restored=True
helper-exit=0
```

Формат после рабочей области: HWND/PID/видимость окон Shell_TrayWnd. Оба снимка просмотрены. Первые попытки live-обвязки требовали исправления: `$null` вместо `[NullString]::Value` мешал найти окно, затем не удерживался Process.Handle для чтения ExitCode. Это ошибки тестового скрипта; финальная проверка выполнена после их устранения. Продукт ради них не менялся.

### Полная команда — ровно один запуск

```powershell
& powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Tests -OutputDirectory build-codex -Compiler C:\dev\AetherUI\tools\compiler\ziglang\zig.exe *> .\build-codex\full-build.log
```

Сборка EXE/DLL завершилась; hard-coded colour check прошёл (18 файлов, 97 literals). Успешно завершились 16 наборов перед integration:

| Набор | Checks passed |
|---|---:|
| brand migration | 246 |
| real-core upgrade | 119 |
| onboarding | 672 |
| unit | 600701 |
| tiling model | 132846 |
| tiling scene/transaction | 216394 |
| tiling Win32 | 3170 |
| layout memory | 69012 |
| skin | 2239 |
| desktop icons | 10 |
| ribbon model/Win32 | 373754 |
| tiling group model | 2476436 |
| native group adapter | 59 |
| group strip UI/accessibility | 61 |
| popup menu | 17 |
| tiling feedback UI | 1442 |

Integration: **523 PASS, 1 FAIL**, затем остановка:

```text
FAIL reenabled launcher starts new stalled worker
Integration tests failed
```

Предыдущие проверки отмены зависшего helper и выключения/повторного включения launcher прошли; упало ожидание нового зависшего работника после включения. Wait-chain: cycle=0, один узел. То же имя нестабильной проверки уже есть в `docs/INVESTIGATIONS.md` за 21.10. Причина именно этого запуска не установлена; это не доказательство ни регрессии, ни её отсутствия. Исходники launcher/main не менялись. Тест не повторялся и его пороги не ослаблялись. Полный exit **1**.

Две окончательные доработки архивного читателя выполнены после его первоначальной сборки в полном запуске: сохранение неполного TAR preview и guard 7z. Поэтому число 600701 относится к промежуточному состоянию; окончательный архивный код отдельно проверен 52/52 и пересобран, затем прошёл Peek UI 37. Полный набор на окончательном HEAD второй раз не запускался по бюджету владельца.

Логи сохранены в `build-codex/full-build.log`, `peek-check.log`, `panel-autohide-check.log`, `live-desktop-check.log`, `live-panel.log`; эта папка игнорируется Git и при интеграции не переносится автоматически. Краткие точные итоги сохранены здесь. После целевых проверок процессов тестов и своей Shellarchy в списке не осталось; оба экземпляра владельца сохранились.

## 3. Ограничения

- Полная приёмка заблокирована красным integration. Не заявляю «всё проверено» и не помечаю задачу формально закрытой по CLAUDE.md.
- Полный скрипт не дошёл до ui-freeze, audio, files-clipboard, files-ui, hot-swap, recovery, resilience, crash, safe-mode, glass, panel-autohide, peek, actions, actions-explorer, game-idle, optimizer и shell. Peek и panel-autohide отдельно прошли 37 и 20 проверок; остальные здесь не сертифицированы. UAC и ElevateClipboardTests не запрашивались, буфер не менялся.
- Не проверены физический второй/третий монитор, смешанный DPI, primary/hotplug, Windows 10, чистая машина, RDP/HDR/сон/сеанс на оборудовании; живой полный takeover трея и клавиатурный маршрут нового редактора. Собственный небольшой fixture не заменяет эти проверки и визуальное принятие владельцем.
- R05 закрыт **частично**: однобайтовый NextHeader исправлен; арифметика других lengths и общие бюджеты 7z требуют отдельного задания. R08–R25, кроме явно отмеченных исправлений, остаются в ревью/плане. Нет широкого fuzzing, ASan, ETW/WPA и новых измерений CPU/памяти/FPS: пороги плана являются целями.
- Список/порядок задач и прямоугольники могут соответствовать разным кадрам; защита границ предотвращает чтение за размером, но не решает полностью семантику клика по переставившейся задаче. Это продолжение R06 для отдельной согласованной модели snapshot.
- Подпись, сборка Steam depot, права/лицензии и Steamworks кабинет не проверялись практически; публичные правила сверены, ссылки находятся в ревью/плане. Собственную лицензию и происхождение reference.cs не назначал по предположению.
- Ошибка среды при одном чтении: `rg ... src/recovery*.hpp ...` вернул `Синтаксическая ошибка в имени файла, имени папки или метке тома. (os error 123)`; затем нужные recovery.hpp/recovery_restore.hpp/recovery_journal.hpp прочитаны по явным именам. Результат не угадывался.
- Один `apply_patch` в archive_read.hpp во время компиляции unit вернул `Failed to write file C:\dev\AetherUI-codex\src\archive_read.hpp`. После проверки содержимого и завершения чтения компилятором правка успешно применена, целевые тесты повторены. Это не оставшийся запрет. Первая ссылка web на устаревший winbase URL CallNamedPipe была недоступна, затем найден и использован актуальный официальный namedpipeapi URL.

## 4. Вопросы владельцу и интегратору

Рекомендация в каждом пункте первая; решения не применены автоматически.

1. **Сначала воспроизвести/стабилизировать проверку повторного включения launcher**, затем принимать ветку; альтернатива — принять отдельные подтверждённые исправления с явно записанным красным integration. Это известное имя flake, но текущая причина не доказана.
2. **Отдельное приоритетное задание на оставшиеся границы/бюджеты 7z и PDF**, затем общий corpus; альтернатива — временно ограничить эти сценарии в выпуске после согласования владельцем. Не считать один guard полным аудитом форматов.
3. **Overflow задач и минимальные hit areas**, затем Cancel/Undo редактора; альтернатива — прокрутка. Нужен выбор видимого поведения маленькой панели, включая GDI fallback и доступность.
4. **Win11 overlay как заявленная первая платформа**, Win10 после самостоятельной приёмки; альтернатива — расширить матрицу сейчас и сдвинуть выпуск. Hot-swap/logon остаются экспериментом.
5. **Подпись всех EXE/DLL, notices libzueci и доказанное происхождение reference.cs до продажи**; сравнить законно доступные варианты и стоимость подписи. Альтернатива — только закрытая техническая бета. Цену, собственную лицензию/EULA и платежи выбирает владелец.
6. **Показывать ошибку сохранения и оставлять черновик**, альтернатива — возвращать старый вид. Прямой fallback INI оставлен только там, где он безопасен для кодировки; отказ от него целиком меняет поведение и требует решения.
7. **Локальные проверяемые пакеты тем/правил до Workshop**, альтернатива — отложить экосистему. Новые зависимости/сеть не добавлять без отдельного разрешения.

Интегратор получает малые коммиты и документы; конфликтов с чужими незакоммиченными файлами в этой копии не было. Изменения запрещённых файлов не сделаны; предложения по ним вынесены в ревью.

## 5. Как принять

Коммиты исправлений, старые → новые:

| Коммит | Назначение |
|---|---|
| `605ec5f` | Unicode при первой записи INI и отказ lossy fallback |
| `67f2a93` | Capture/cancel и граница задач панели |
| `74f7794` | Диапазоны архивов, TAR, optional GZIP и подключение регрессий |
| `1411431` | Однобайтовый NextHeader 7z |

Последний отдельный коммит `Document Shellarchy review and staged development plan` содержит ревью, план, этот отчёт, живую тестовую обвязку и снимки. Его hash смотреть в журнале, чтобы отчёт не содержал собственную рекурсивную ссылку. Все коммиты имеют строку `Co-Authored-By: Codex <noreply@openai.com>`.

Команды чтения для интегратора:

```powershell
git log --oneline main..codex/review-2026-10-24
git diff --stat main..codex/review-2026-10-24
git diff main..codex/review-2026-10-24 -- src tests
```

Сначала объяснить владельцу результаты и красный тест, затем объединять только принятое. Агент ветку не объединяет и ничего не публикует.

Откат выполняет **интегратор**, не этот отчёт: `git revert <hash>` создаёт обратный коммит и сохраняет историю. Панельный `67f2a93` и отдельный `1411431` можно рассматривать независимо; `74f7794` добавляет ссылки на config-тесты из `605ec5f`, поэтому перед полным откатом `605ec5f` нужно откатить зависимый `74f7794` либо согласованно удалить эти вызовы тестов. Простой откат всех исправлений — в обратном порядке `1411431`, `74f7794`, `67f2a93`, `605ec5f`. Документальный коммит откатывается отдельно. Перед откатом сохранить сторонние изменения, посмотреть diff; после — затронутые проверки, полный прогон по принятому бюджету. Возврат старого дефекта означает также возврат его риска; не маскировать это зелёным результатом от новой версии.
