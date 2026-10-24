# Партия 2 — отчёт Codex, 24.10.2026

Копия: `C:\dev\AetherUI-codex2`. Ветка: `codex/batch2-2026-10-24`, база `e371279`. Правки и документы подготовлены, ветка **не объединена и не отправлена**. Готовность коммерческого выпуска не подтверждена: полный прогон вернул 1, остаются два неразобранных отказа и визуальная/аппаратная приёмка владельцем.

## 1. Изменения

| Часть | Файлы | Что изменилось и зачем |
|---|---|---|
| A1 | src/tray.cpp | Трей выбирает одну панель своего процесса на нужном мониторе для координат, скрытия и порядка поверх окон. |
| A2 | src/panel.cpp | Новая панель наследует редактирование; свойства явно снимаются при уничтожении, указатель очищается в WM_NCDESTROY. |
| A3 | src/file_index_client.hpp, новый src/file_index_pipe.hpp, src/index.cpp, src/launcher.cpp | Один срок connect/write/read до 2 с, отмена overlapped I/O (обмен без блокировки UI), четыре постоянных клиента сервера вместо неограниченных потоков. Старые ответы/запросы отменяются при reload/остановке. Запасная запись INI сохранена. |
| A4 | src/panel.cpp | Значки получаются вне UI одним callback, удерживающим DLL. До 4 запросов за проход; планирование 2 мс/до 64 записей, рабочий бюджет 100 мс между API. PID/TID и уникальная метка окна отклоняют запоздалые ответы при повторном использовании HWND. Только собственные копии значков, отмена и очистка при уничтожении. |
| A5a | src/pdf_render.hpp | Размер страницы и память проверяются до raster API, заданы render options; поток/картинка проверяются после. Учтено наблюдавшееся увеличение DIPs в пиксели WinRT. |
| A5b | src/actions_tar.hpp | Предварительный список до создания результата; глубина 64, записи/неявные папки 100 000, имена 64 МиБ, проверка+извлечение 30 с. Итеративный ограниченный обход, финальные bytes/free-space checks. Один read-only handle не даёт заменить архив между проверкой и извлечением. |
| A5c | src/archive_read.hpp, src/lzma_decode.hpp | Проверяемый курсор 7z, безопасные остатки/суммы, строгие имена/counts, общие бюджеты памяти/имён/streams/операций/времени. LZMA проверяет выделения заранее. Отказ не меняет исходник и не выдаёт частичный список. |
| A6 | src/panel.cpp | Выбран простой вариант: «Редактировать панель» скрыто при недоступном Direct2D, обработчик тоже проверяет доступность. |
| B1 | src/panel_layout.hpp, src/panel.cpp, src/tray.cpp, новый src/ui_menu_pages.hpp | Сжатие задач → пространств до 24 dp → логотипа; неуместившиеся задачи/блоки в «Ещё» по подтверждению владельца. Меню разбито на вложенные страницы до 12 пунктов, все 1000 задач достижимы. Скрытый трей предлагает открытие приложения/контекстное меню. Done/Cancel/Reset внутри 320 dp. Пригодная старая геометрия не меняется. |
| B2 | src/panel.cpp, src/ui_tooltip.hpp | Отказ записи: неподвижная тематическая RU/EN метка «Не удалось сохранить» рядом с панелью на 5 с и строка в журнале. Видимый вариант остаётся в памяти, повтор возможен. ConfigTransaction и атомарность/fallback не менялись. |
| B3 | src/panel.cpp | Черновик порядка/высоты/временного порядка задач; Done пишет одной ConfigTransaction, Cancel восстанавливает входное состояние без записи. Undo до 20 шагов, включая сброс/задачи. Capture loss/config/display/Stop/уничтожение отменяют сеанс. Нормальное отпускание оставляет черновик. Tab/Shift+Tab, стрелки вдоль панели, Ctrl+Z, Enter/Esc; временно снимается NOACTIVATE, прежний фокус возвращается только пока он ещё у панели. Глобальных hooks/синтетических клавиш/анимаций редактора нет. |
| B4 | docs/ARCHITECTURE.md, docs/PLAN-panel-customize.md | Описано текущее поведение; старая запись редактора помечена историей. |
| C1 | build.ps1 | ContinueOnFailure: TESTFAIL, остальные независимые тестовые шаги, итоговый список/exit 1. Неудачно собранный тест не заменяется старым exe. Сборка продукта остаётся fail-fast. Необязательная elevated-ветка также обёрнута, но не запускалась. |
| C2 | новый dev/measure-batch2.ps1, docs/INVESTIGATIONS.md | 30+60 с, CPU мс/с, core/helpers отдельно/сумма, cycles, память/handles/threads, SHA и raw CSV. Cold/warm/launcher — импорт проверяемых событий из трасс. Непроверяемые GPU/FPS/first-paint не подменяются WaitForInputIdle. |
| C3 | package-steam.ps1, docs/THIRD-PARTY.md, docs/licenses/libzueci-NOTICE.txt, docs/REFERENCE-CS-PROVENANCE.md | Пять компонентов с версиями/источниками/лицензиями/локальными tree SHA256. Notice libzueci входит в пакет; пропажа/пустой файл останавливают упаковку до удаления прежнего результата. Четыре reference.cs описаны по фактам/хешам/ссылкам; исходный commit не установлен. |
| C4 | docs/RELEASE-CHECKLIST.md, docs/LOCAL-DATA.md | Один список допуска Win11 overlay и фактические хранилища, пути, выключение/удаление. Defaults и данные владельца не менялись. |

Новые проверки: `tests/batch2_{tray,panel,index,index_server,icons,pdf,tar,seven,gdi,layout,save,edit,menu_pages,panel_shots}.cpp`, `batch2_deadline.hpp`, `batch2_build.ps1`, `batch2_package.ps1`. Шесть PNG и описание — `docs/codex-batch2-shots/`.

**Общие файлы отдельно:** `src/panel_layout.hpp` — геометрия сжатия/overflow и новые прямоугольники; `tests/unit.cpp` — физически невозможное требование показать все 60 окон на боковой панели заменено пропуском такого старого all-visible случая (новая матрица проверяет скрытые задачи и минимум); `build.ps1` — только C1. `common.hpp`, `strings.hpp`, CMakeLists.txt не менялись. Файлы запретного списка не правились. `dev/` использован по прямому назначению C2.

## 2. Проверки

Все команды — из `C:\dev\AetherUI-codex2`, выход только `build-codex`. Компилятор `C:\dev\AetherUI\tools\compiler\ziglang\zig.exe`; C++17/O2/UNICODE, x86_64-windows-gnu. Целевые exe собраны непосредственно из соответствующего tests/batch2_*.cpp с Win32/Direct2D библиотеками; для wmain — -municode, для process budgets — -lpsapi. 7z дополнительно с extensive libc++ hardening. Исходники fixtures сохранены для воспроизведения.

| Проверка / команда | До → после, фактический результат |
|---|---|
| batch2-tray-tests.exe; финальный batch2-tray-final.exe | 4/7 → **7/7**; два процесса и подставленная идентичность второго монитора, отдельный desktop. Финальный **7/7** после меню. |
| batch2-panel-tests.exe; финальный batch2-panel-final.exe | 1/3 → **3/3**; createPanel и очистка свойств ещё при живом HWND. Финальный **3/3** после редактора. |
| batch2-index-tests.exe | 2/3 → **6/6**. Молчащий канал **2266 → 1500 мс**, UI heartbeat максимум **31 мс**. 100 подключений/отмен, handles **89→89**, потоки **5→5**. |
| batch2-index-server-tests.exe | 1/2 → **3/3**; до 12 удерживаемых клиентов/16 потоков, после 4 клиента/потоки **8→8**, штатный ответ и quit. Найденная гонка передачи pipe устранена повтором подключения в том же сроке. launcher DLL компилировалась отдельно. |
| batch2-icon-tests.exe | 0/1 → **6/6**. 12 настоящих окон без обработки сообщений: syncIcons **1125 мс → ниже разрешения GetTickCount64 (0 мс)**. Это не утверждение нулевой стоимости. Проверены устаревшая идентичность/ответ, cancel и очистка. |
| batch2-pdf-tests.exe | До huge page вызывал raster API, child exit 1. После **7/7** искусственных проверок; реальный обычный PDF **234 мс / 67 903 488 байт job peak**, huge **32 мс / 3 497 984 байт**, оба исходника неизменны. |
| batch2-tar-tests.exe | Глубокий TAR до принимался (1/2). После **24/24**: normal/depth/count/time/names/bytes/disk, отказ без результата, originals unchanged; **16–47 мс**, максимум **4 120 576 байт job peak**, включая tar.exe. Финальный free-space тест до отдельной правки был 1/3. |
| batch2-seven-tests.exe | Несовпадение числа имён до принималось (1/2). После **69/69**, **16 мс / 1 818 624 байт job peak**, UINT64_MAX, truncation, искусственные бюджеты и 4096 мутаций. Настоящий LZMA заголовок в корпусе. codex-regressions.exe archive: **52/52**. |
| batch2-gdi.exe | 0/1 → **1/1**, скрыто редактирование при недоступной графике. |
| batch2-layout.exe | FAIL → **PASS 414 720 сочетаний + 1 регрессия пустого compact-блока**. 720 порядков × 320/480/720/960/1280/1920 dp × 96/144/192 DPI × 0/1/60/1000 задач × tray 0/150 × edit × обе ориентации. Пригодные старые прямоугольники сравнены по каждому пикселю. |
| batch2-save.exe | FAIL → **PASS**; настоящий эксклюзивно занятый INI, память/ошибка/следующая успешная запись. |
| batch2-edit.exe | Нет черновика → **19/19**; побайтовый Cancel, Undo20, task order, клавиатурная логика, capture loss, topology cancel, отказ Done, один MoveFileEx для Done, NOACTIVATE, press/release Cancel. Не физические клавиши. |
| batch2-menu-pages.exe | Нет ограничения popup → **PASS 6 размеров 1/12/13/60/256/1000**, все действия достижимы и в прежнем порядке. |
| powershell -File tests/batch2_build.ps1 | Нет runner → **3/3**; искусственные TESTFAIL ожидаемы, следующий шаг идёт, старый exe после failed build не запускается, default останавливается. Последняя elevated-обёртка: AST syntax PASS, без выполнения UAC. |
| powershell -File tests/batch2_package.ps1 | Пропавший notice принимался → **2/2**; отдельный TEMP fixture, dummy exe, пакет с notice/отказ без него. Не реальная публикация. |
| batch2-panel-shots.exe C:/dev/AetherUI-codex2/docs/codex-batch2-shots | **PASS 6 PNG**, просмотрены агентом. Без Start ядра/appbar/takeover; рабочая область и видимость прежнего Shell_TrayWnd после равны исходным. Снимок «до» = computeLegacy + текущий renderer, не старый бинарник. |
| panel-final.dll | Последний код панели отдельно скомпилирован после доводки; не копировался в рабочую сборку владельца. |

PDF/TAR/7z запускаются отдельными детьми: deadline **2 с**, job memory **256 МиБ**, при превышении прекращается только свой test child. Это измерения малого тестового корпуса, не всех возможных файлов.

**Единственный полный прогон:**

```powershell
./build.ps1 -Tests -ContinueOnFailure -OutputDirectory build-codex -Compiler C:\dev\AetherUI\tools\compiler\ziglang\zig.exe
```

Лог `C:\dev\AetherUI-codex2\build-codex\batch2-full-build.log`, **exit 1**. Отмечены:
- `Tests failed`: собственная регрессия пустого compact task strip. Исправлена отдельным коммитом e5bd15f; целевой заново собранный `batch2-unit-fixed.exe` затем **600 648 checks passed, exit 0**, лог batch2-unit-fixed.log. Полный build не повторялся.
- `Crash recovery tests failed`: `FAIL the machine's real work area never changed`.
- `Safe mode tests failed`: тот же текст отказа. Причина двух последних не установлена; файлы восстановления не правились, повторов ради зелёного не было.
- `SKIP clipboard tests: private window station requires an elevated run`; UAC не запрашивался.

Зелёные итоговые строки полного прогона: brand migration **246**, upgrade **119**, onboarding **672**, tiling model **132 846**, scene/transaction **216 394**, tiling **3 170**, layout memory **69 012**, skin **2 239**, desktop icons **10**, ribbon **373 754**, tiling group model **2 476 436**, native group **59**, group UI **61**, popup menu **17**, feedback UI **1 442**, integration **550**, Files UI **198**, hot swap preconditions **4**, resilience **42**, crash **71**, glass **10**, auto-hide **20**, preview **37**, actions **217**, explorer actions **6**, game idle **25**, optimizer **10**, shell **14**. Hard-coded color check: 18 files/97 existing literals, PASS. UI-freeze/audio шаги вернули 0; отдельное число проверок ими не заявляется.

C2: до сборки скрипт отказал `Shellarchy.exe missing`, без выборки. Единственный начатый SelfTest остановился: `Unable to find type [ulong]` в PowerShell 5; заменено на `[uint64]`, повторной выборки не было. Импорт **20 синтетических CSV строк** дал ожидаемые P95 100/110 мс, PARTIAL; raw events/metadata/hashes/result сохранены в `%TEMP%\shellarchy-measure-314a3eb506fa4ab09d6f5bdb34b9bdef`. Это не замер Shellarchy.

Другие исправленные ошибки команд: некавыченный -Wl,--subsystem,windows дал PowerShell `Missing argument in parameter list`; флаг заключён в кавычки. Отрицательный package fixture переведён на скрытый дочерний PowerShell с раздельными stdout/stderr вместо PS5-опасного перенаправления. Первые Undo20 шаги теста пытались перемещать крайний блок за границу; заменены действительными шагами. Запросов UAC/отказов policy не было.

Перед/после UI запусков читались tasklist/Get-CimInstance. Чужие процессы не завершались. Финальный снимок: Shellarchy.exe PID 17092 и 15020, ShellarchyClip PID 19916 из `C:\dev\AetherUI\build`; Index PID 16456 без доступного ExecutablePath — не трогались. Собственных test/core процессов к концу не найдено. Это контекст двух отказов real work area, а не доказательство их причины.

## 3. Ограничения

- Два отказа recovery/safe-mode остаются неразобранными. Полный прогон не зелёный; поздняя доводка панели проверена целевыми наборами/компиляцией, не вторым полным build.
- Физический второй монитор, mixed DPI/negative origin/docking, реальная клавиатура и возвращение фокуса между приложениями, живой takeover/overflow трея не проверены. Модель второго монитора и HWND messages не заменяют оборудование. Владелец ещё не одобрил внешний вид.
- A4: SHGetFileInfo может попасть в сторонний shell handler, который нельзя принудительно отменить. Он вне UI, допускается один callback, DLL удерживается до возврата. 100 мс — бюджет между API, не принудительное прерывание чужого кода. Выгрузка с навсегда зависшим handler не проверена.
- A5: Windows PDF open сохраняет существующее ожидание до 8 с; полный нативный декодер не изолирован в production. Жёсткие 2 с/256 МиБ подтверждены тестовым child/job, не обещаны всем входам продукта. TAR cleanup остаётся рекурсивным (производимая глубина ограничена 64); отдельный жёсткий срок уборки не доказан. CRC/полная совместимость всех 7z и полный fuzz/sanitizer-аудит не заявляются.
- C2: исправленный sampling после неудачного единственного SelfTest не проверялся заново. Нет реальных cold/warm/launcher событий, ETW GPU/presents/FPS и трёх независимых сессий на эталонных ПК. CSV проверяет форму/числа, достоверность трассы подтверждает испытатель.
- C3: tree SHA относится к локальным файлам с местными stubs/config, не исходному tarball. Commit происхождения reference.cs и соответствие каждой строки конкретной upstream ревизии не установлены. Папка tools отсутствует в worktree; четыре файла прочитаны только в `C:\dev\AetherUI\tools`. Недоступный предполагаемый ScreenCapture.reference.cs не использовался. Upstream libzueci/LICENSE по проверявшемуся URL вернул 404; сведения взяты из локальных SPDX/notice и существующего манифеста, не из несуществующего LICENSE.
- Windows 10, повышение/clipboard, подпись, проектный LICENSE, сертификаты, покупки и публикация не выполнялись. Default не менялись, рабочие конфиги/пользовательские истории не удалялись.

## 4. Вопросы владельцу

1. **Сначала разобрать два real-workarea отказа в отдельной задаче интегратора**, сравнив с базой в том же окружении; затем решить допуск к слиянию. Не считать их доказанной чужой нестабильностью.
2. Посмотреть PNG собственного fixture и затем принять внешний вид на реальном рабочем столе. Нужны отдельные проверки клавиатуры, второго монитора/mixed DPI и настоящего трея. Не запускать takeover на рабочей копии автоматически.
3. Рекомендую проверить исправленный C2 sampling и собрать настоящие трассы на выделенном тестовом ПК. Сейчас нет данных для обещаний о CPU/GPU или скорости запуска.
4. В LOCAL-DATA отмечены истории файлов лаунчера, Run и Actions без найденного общего выключателя. Рекомендую отдельную задачу на понятные переключатели до продажи; в этой партии такое видимое решение не реализовано.
5. Уточнить источник/commit reference.cs по REFERENCE-CS-PROVENANCE и отдельно принять решение о LICENSE/подписи. Никаких юридических выводов или расходов здесь нет.

Решение о «Ещё» уже получено от владельца; повторного подтверждения не требуется. Новых UI-функций вне описанной партии не добавлялось.

## 5. Как принять

Только интегратор по просьбе владельца; текущую рабочую программу не заменял.

```powershell
git log --oneline main..codex/batch2-2026-10-24
git diff e371279..codex/batch2-2026-10-24 -- src tests docs build.ps1 package-steam.ps1 dev
```

Минимальные команды целевой проверки уже собранных fixtures (не заменяют новую сборку интегратора):

```powershell
C:\dev\AetherUI-codex2\build-codex\batch2-layout.exe
C:\dev\AetherUI-codex2\build-codex\batch2-edit.exe
C:\dev\AetherUI-codex2\build-codex\batch2-menu-pages.exe
powershell -NoProfile -ExecutionPolicy Bypass -File C:\dev\AetherUI-codex2\tests\batch2_package.ps1
```

Для каждого коммита команда отката указана ниже; **это инструкция, она не выполнялась**. При полном откате идти снизу вверх, сохранив незакоммиченные изменения. При частичном откате учитывать зависимости B1/B2/B3 и их доводок: одиночный откат базового коммита при оставленных зависимых может дать конфликт/неполную сборку.

| Коммит | Содержание | Откат интегратором |
|---|---|---|
| 2cc83a2 | A1 свой трей | `git revert 2cc83a2` |
| 1f804c9 | A2 lifecycle | `git revert 1f804c9` |
| ee4c98e | A3 pipe | `git revert ee4c98e` |
| 62e418a | A4 icons | `git revert 62e418a` |
| 7ed67fb | A5a PDF | `git revert 7ed67fb` |
| 17f214a | A5b TAR | `git revert 17f214a` |
| d19bad1 | TAR final disk | `git revert d19bad1` |
| 04153e4 | A5c 7z | `git revert 04153e4` |
| c74fe9b | A6 fallback | `git revert c74fe9b` |
| 9e4593c | B1 сжатие/Ещё | `git revert 9e4593c` |
| f57732e | B2 ошибки | `git revert f57732e` |
| f6d17e4 | B3/B4 черновик | `git revert f6d17e4` |
| 37f6e7d | C1 continue | `git revert 37f6e7d` |
| 5ac804c | C2 протокол | `git revert 5ac804c` |
| 986366b | C3 manifest/notice | `git revert 986366b` |
| abe6f1f | C4 документы | `git revert abe6f1f` |
| e5bd15f | B1 empty compact | `git revert e5bd15f` |
| 18a744f | C2 PS5 type | `git revert 18a744f` |
| 59c1259 | B1/B3 меню/кнопки/снимки | `git revert 59c1259` |
| d43de99 | C1 optional elevated wrapper | `git revert d43de99` |

Последний коммит оформления этого отчёта также виден в git log; при необходимости его можно откатить тем же `git revert <hash>`. Для переноса интегратор выбирает коммиты после разбора отказов, сохраняя их порядок и зависимости; автоматического merge/cherry-pick в этой сессии не было.
