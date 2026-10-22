# Переименование продукта в Shellarchy — 22.10.2026

## Изменения

Работа выполнена непосредственно в main, по последнему решению владельца. Физический каталог C:/dev/AetherUI сохранён. Исходная точка — f8443fa; в начале рабочее дерево было чистым. Правка cardAlpha уже находилась в истории: её поведение не менялось, tests/skin.cpp и menu-opacity97-*.png не изменены.

Обновлены текущий интерфейс EN/RU, названия окон, надпись панели, классы и свойства окон, IPC, события, переменные окружения, брендированные экспорты, команды, сборка, упаковка и актуальная документация. Все 11 EXE имеют префикс Shellarchy. Нейтральные windows/panel/launcher/tray.dll и экспорты HostAbiVersion/AbiVersion/Start/Stop/Event/Filter сохранены. ModuleAbi повышен с 2 до 3: старый DLL отвергается до Start. config/aetherui.ini переименован в config/shellarchy.ini.

Инфраструктура миграции и тесты закоммичены отдельно от массового переименования. Она публикует данные через backup, manifest, атомарные замены и durable complete marker. Старые источники удаляются только после успешной обработки всех каталогов и автозапуска; изменившиеся источники сохраняются. При конфликте новый файл имеет приоритет, старые байты остаются в backup. Readonly-источники сохраняются; отыгранный recovery можно снять с readonly и удалить только после сохранения backup, иначе он воспроизводился бы бесконечно. Истории и clipboard не проходят текстовую замену. Подробный контракт и восстановление — [BRAND-MIGRATION.md](BRAND-MIGRATION.md).

Обучение восстановлено из сохранившегося aui-clarity-tree, найденного по исходным путям установленного PDB. Перенесены только onboarding-исходники, тесты и генератор медиа. ShellarchyOnboarding.exe собирается из исходников, принимает прежний формат прогресса, открывается из панели/настроек/--onboarding. Все 16 PNG и 8 MP4 заново построены собственным Direct2D/WIC-рендерером; пользовательский экран для этого не записывался.

Общие файлы изменены точечно: common.hpp (имена протокола, ABI, команда обучения, aliases окружения), strings.hpp (EN/RU), panel_layout.hpp (ширина более длинного названия), build.ps1/CMakeLists.txt (новые имена, обучение и проверки), tests/unit.cpp (обновлённые имена fixture). Общие файлы не переформатированы целиком.

### Оставшиеся старые имена

Полный построчный результат поиска — [SHELLARCHY-REMAINING.txt](SHELLARCHY-REMAINING.txt). Поиск включает исходники, untracked-файлы, скрипты и документацию; исключены tools, build*, dist, .git и бинарные изображения/видео. Сам отчёт и его результат исключены, чтобы не создавать рекурсивные совпадения.

| Файлы | Причина |
|---|---|
| src/brand_migration.hpp, brand_environment.hpp, brand_legacy_recovery.hpp | Обнаружение старых данных, процессов, блокировок, свойств и переменных окружения |
| src/clip.cpp, recovery_journal.hpp, onboarding_model.hpp | Чтение прежних clipboard/journal/onboarding форматов |
| tests/brand_migration.cpp, brand_upgrade.cpp, onboarding.cpp, shell.ps1, suite_lock.hpp | Старые fixtures, переход между версиями и сериализация с прежними тестами |
| build.ps1, CMakeLists.txt | Запрет записывать defaults поверх ещё не перенесённого старого INI |
| shell.ps1, optimize-windows.ps1 | Старые пути policy/optimization backups и распознавание прежнего Session |
| check-logon.ps1, compare-reports.ps1, measure.ps1, dev/dumpinfo.cpp | Чтение исторической диагностики обеих версий |
| src/skin.hpp, ui_settings_model.hpp, ui_settings_page.hpp, strings.hpp | Совместимое значение preset aether и внутренний FilesManagerAether; отображаемое имя новое |
| dev/click-at.ps1, shot-region.ps1, win-rect.ps1; AUDIT.md | Внутренние типы C# и историческое предложение namespace, не пользовательский бренд |
| README.md, CLAUDE.md, docs/BRAND-MIGRATION.md | Описание перехода, источник onboarding, фактический путь текущего checkout |
| docs/CODEX-HANDOFF-2026-10-18.md, FPS-INVESTIGATION.md, TILING-ACCESSIBILITY-REPORT.md, TILING-APPLICATIONS-REPORT.md, TILING-FRAME-REPORT.md, TILING-GROUPS-LIFECYCLE-REPORT.md, TILING-GROUPS-NATIVE-REPORT.md, TILING-GROUPS-RESTORE-REPORT.md, TILING-GROUPS-UI-REPORT.md, TILING-MEMORY-REPORT.md, TILING-PERFORMANCE-REPORT.md, TILING-RIBBON-REPORT.md, TILING-SETTINGS-REPORT.md, TILING-STAGE1-REPORT.md, TILING-STAGE3-REPORT.md, TILING-TRANSACTIONS-REPORT.md, TILING-WORKSPACE-REPORT.md | Исторические результаты и команды с прежними именами; не сертификация новой сборки |

Бинарная сигнатура layout AUILAY01, пользовательские данные, старые screenshots/dumps и установленные runtime/archive сохраняются ради совместимости. Они не являются текущими именами продукта. В установленной Shell policy остаётся действующий старый Session: обычный запуск приложения её не меняет и не удаляет указанный runtime. Явный shell.ps1 Enable умеет выполнить переход с сохранением настоящей исходной policy; этот сценарий проверен в частном ключе реестра.

## Проверки

Сборка и тесты выполнялись в %TEMP%/shellarchy-rename-validation/candidate с компилятором C:/dev/AetherUI/tools/compiler/ziglang/zig.exe; новые build-* в репозитории не создавались. Исходный baseline f8443fa также собран и протестирован для сравнения.

Окончательный `build.ps1 -Tests -ElevateClipboardTests` завершился строкой Built; stderr пуст, FAIL и SKIP отсутствуют. Полный журнал — %TEMP%/shellarchy-rename-validation/release2.stdout.log. Проверенная временная копия src/tests/assets/config побайтно совпадает с исходниками репозитория.

| Набор | Результат |
|---|---:|
| Миграция файлов/данных/Run/окружения | 246 |
| Настоящее новое ядро и старые протокол/ABI fixtures | 119 |
| Дополнительно: настоящий старый core и DLL из baseline | 119 |
| Обучение, прогресс, защита практики и медиаплеер | 672 |
| Unit | 600039 |
| Tiling model / scene и transactions / Win32 | 132846 / 216394 / 3170 |
| Layout memory / skin / desktop icons | 69012 / 2239 / 10 |
| Ribbon / groups model / native adapter / strip UI | 373754 / 2476436 / 59 / 61 |
| Tiling feedback UI | 1293 |
| Integration / UI freeze | 545 / 27 |
| Clipboard elevated / Files UI, preview и DPI | 28 / 144 |
| Hot swap refusal / recovery (20 kill cycles) | 4 / 183 |
| Resilience / crash / safe mode | 42 / 71 / 41 |
| Glass / panel auto-hide / game idle | 10 / 20 / 10 |
| Optimizer / shell policy в частном ключе | 10 / 14 |

Проверенные 11 EXE и 4 DLL скопированы в C:/dev/AetherUI/build; их хеши совпадают с candidate. Прежние EXE, PDB, DLL и медиа сохранены в %TEMP%/shellarchy-rename-validation/old-build-runtime. Исходный build/aetherui.ini и его спутники сохранены для штатной миграции при следующем обычном запуске. SHA-256 исходного INI после публикации: 5BD2E6AF18A29EB789270BD8F0EBB16669C12344D89275267AA726FEB4130A18.

Portable-пакет: 11 новых EXE, 4 DLL, 16 PNG и 8 MP4. Steam depot: 10 EXE (Session исключён согласно режиму релиза), 4 DLL и те же медиа. Файлов старого runtime в пакетах нет. Оба packaging-скрипта запускались в проверенной временной копии.

Первый окончательный прогон остановился только на немедленной очистке тестового EXE после исчезновения окна watcher: Windows ещё отпускала image mapping. Тест теперь ограниченно повторяет очистку после завершения процесса, не пропуская итоговую проверку. Реальные сценарии миграции и смешанного ABI до очистки прошли.

### Живой рабочий стол

Запускался опубликованный build/Shellarchy.exe с --user-config, временными APPDATA/LOCALAPPDATA и частным --autostart-key. Использовалась копия настоящего build/aetherui.ini со спутниками; для проверки были отключены автозапуск, tiling, Snap, clipboard watcher, системные уведомления и night light. Вид панели, тема, реальные tray takeover/hideTaskbar и reserveWorkArea взяты из пользовательского INI. Файлы-спутники, не требующие записи runtime, — 22 — найдены под новым именем и побайтно совпали с исходной копией.

На настоящем мониторе 3840x2160, DPI 144 проверены видимость, ненулевые размеры, PID и новые классы/заголовки: Shellarchy.Panel (3840x48), Launcher, Quick, Control («Shellarchy — сеть»), Mixer («Shellarchy — звук»), Onboarding («Shellarchy — первые шаги»). Окна открывались штатными командами продукта. Никакие синтетические клавиши не отправлялись. Лаунчер и корень настроек также осмотрены на снимках живого окна:

- [Лаунчер RU](shots/shellarchy-launcher-ru.png).
- [Настройки RU](shots/shellarchy-settings-ru.png): новое имя видно и в заголовке, и в названии оформления.

Инструмент Computer Use дважды вернул `failed to activate captured window`, поэтому клики дальше не выполнялись. Панель и tool-window флайауты он не предоставил как отдельные целевые окна; их проверка выполнена чтением Win32-состояния, без заявления о визуальной проверке каждой поверхности. Старый fileIndexMft=1 вызвал UAC при открытии лаунчера: свой первый экземпляр закрыт штатно, запросы исчезли, во временном INI дополнительно выключен MFT перед повторным запуском. Это не изменение рабочих настроек и не исправление индексатора в рамках переименования.

Все собственные помощники закрыты WM_CLOSE с проверкой точного PID и временного --config, ядро — --quit. До запуска и после выхода: taskbarFlags=1, workarea=[0,0,3840,2160], controller/panel отсутствуют. Во время работы: taskbarFlags=0, workarea=[0,48,3840,2160], controller/panel присутствуют. Состояние после выхода точно совпало с исходным; собственных процессов и UAC-запросов не осталось, временный ключ Run удалён. Исходный INI сохранил приведённый выше хеш; все 26 исходных файлов-спутников также побайтно совпадают со снимком до проверки. Настоящая Shell policy осталась на прежнем установленном runtime.

Промежуточные доказательства: %TEMP%/shellarchy-rename-validation/live/{before,during,after}.json, windows-*.txt, migration-hashes.json, fixture.json; публикация — publication.json. В этих файлах нет утверждения, что временные ограничения проверки являются новыми defaults продукта.

## Ограничения

- CMake-конфигурация обновлена, отдельная CMake-сборка не запускалась; проверен штатный build.ps1.
- Окончательная сборка выполнена без DebugInfo; старые PDB сохранены с прежними бинарниками, несовпадающие PDB к новым EXE не подкладывались.
- Физический смешанный DPI и несколько мониторов не проверялись; тесты UI используют изолированные DPI/desktop fixtures.
- Настоящая Windows Shell policy и установленный старый logon runtime не переключались. Следующий logon с новой policy не проверен.
- Текущий каталог репозитория и исторические скриншоты намеренно сохраняют прежнее имя.
- Пользовательская визуальная приёмка новой сборки ещё не получена.

## Вопросы интегратору

Конфликтов с чужими незакоммиченными изменениями при старте не обнаружено. Отдельная ветка отменена владельцем. Для визуальной приёмки доступны новые снимки живой сборки; переключение установленной logon shell остаётся отдельным явным действием.
