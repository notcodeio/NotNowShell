# Проверка настоящего MSIX в Windows Sandbox (1.0.0)

Проверено 14.11.2026 на коммите `c21bdd1`. Пакет с **dev-идентичностью** (`NotNow.NotNowShell.Dev`, Publisher `CN=NotNowDev`), собран `./package-msix.ps1`, подписан одноразовым самоподписанным сертификатом (`dev/sandbox/make-cert-and-sign.ps1`; сертификат создаётся в памяти и пишется только в `dev/sandbox/cert/`, ни в одно хранилище хозяина не импортирован; в песочнице он лежит в `LocalMachine\TrustedPeople`). Версия для проверки обновления — `1.0.1.0` (тот же код, другой номер).

Песочница: чистая Windows 11 (10.0.26100), интерфейс и регион **ru-RU**, масштаб 150 % (`AppliedDPI=144`), экран 3050×1668 (потом окно сжато до 1366×768). Всё нажималось и печаталось **только внутри песочницы** (скрипты из `C:\guest`, команды через `dev/sandbox/sbx.sh`, результаты в `dev/sandbox/results/`, не коммитятся). Скриншоты — снимки экрана песочницы изнутри и два снимка её окна с хоста.

Как повторить: `./package-msix.ps1`, `./package-msix.ps1 -Version 1.0.1.0 -Output dist/sandbox-update/NotNowShell-x64-1.0.1.msix`, `./dev/sandbox/make-cert-and-sign.ps1 <оба msix>`, `WindowsSandbox.exe dev\sandbox\NotNowQA.wsb`, дальше `dev/sandbox/sbx.sh <номер> '<powershell>'` (помощники — `dev/sandbox/guest/lib.ps1`). Закрывать песочницу так: `wsb.exe list`, затем `wsb.exe stop --id <id>` (убивать процесс окна нельзя: виртуалка остаётся, и новая не стартует — «достигнут предел числа сеансов»).

## Итог

| № | Проверка | Результат | Доказательство | Заметки |
|---|---|---|---|---|
| 1 | Установка (`Add-AppxPackage`) с доверенным сертификатом | **PASS** | `logon.log`: пакет `NotNow.NotNowShell.Dev 1.0.0.0` установлен | — |
| 2 | Первый запуск и мастер | **PASS** | `shots/sandbox-first-start.png`, `shots/sandbox-host-first-start.png` (окно песочницы с хоста) | Мастер из 5 шагов, панель NotNow сверху, панель Windows скрыта (`Shell_TrayWnd visible=False`), язык русский |
| 3 | Выбор автозапуска в мастере соблюдается | **PASS** | галочка по умолчанию стоит (`shots/sandbox-wizard-autostart.png`), «Готово» → ключ StartupTask `State=2`, `UserEnabledStartupOnce=1`. Вторая установка, галочка снята (`shots/sandbox-small-wizard-5.png`) → `State=0`, `UserEnabledStartupOnce=0` | `Run`-ключ не создаётся, только StartupTask |
| 4 | Панель Windows заменена и возвращается при «Выйти из NotNow» | **PASS** | до: `visible=False`, рабочая область `0,0,3050,1668`; после выхода через меню панели: `visible=True`, область `0,0,3050,1596`, процессов `NotNow*` нет (`shots/sandbox-menu-exit.png`) | — |
| 5 | Аварийный выход Ctrl+Alt+Shift+Esc (послан внутри песочницы) | **PASS** | через 6 с: панель Windows вернулась, область восстановлена, Snap-ключи удалены (умолчание Windows), в `notnow.ini.log` «Stopped tray/launcher/panel/windows» (`shots/sandbox-emergency-exit.png`) | — |
| 6 | **Удаление при работающем NotNow** (REVIEW п. 1) | **PASS** | `Remove-AppxPackage` при 2 процессах NotNow: сразу после — `Shell_TrayWnd visible=True`, область `0,0,3050,1596`, Snap-ключи сняты, пакета нет (`shots/sandbox-uninstall-before.png`, `shots/sandbox-uninstall-after.png`) | Работает и без «Выйти» |
| 7 | **Обновление до более высокой версии при работающем NotNow** | **PASS** (с оговоркой) | `Add-AppxPackage` 1.0.1.0 без ключа: `0x80073D02` (пакет используется — Windows не трогает работающую программу). С `-ForceApplicationShutdown` (так закрывает Магазин): версия `1.0.1.0`, панель Windows вернулась, область и Snap восстановлены; 1.0.1 запускается, `notnow.ini` и настройки на месте (`shots/sandbox-update-before.png`, `shots/sandbox-update-after.png`) | Оговорка: обычный `Add-AppxPackage` при запущенной программе отказывает. Через Магазин это не проблема, при ручной установке `.msix` будет ошибка |
| 8 | Сохранить настройки в файл / загрузить из файла | **PASS** | сохранён `settings-saved.ini` (23 676 байт); в копии `panelHeight=42→60`, «Загрузить…» → в рабочем `notnow.ini` `panelHeight=60`, панель стала выше, внизу «Настройки загружены. Прежние сохранены в notnow.ini.before-load.bak» (`shots/sandbox-settings-load.png`); повторная загрузка исходного файла вернула `42` | Диалог открывается в `C:\Windows\System32` — мелочь (замечание 2) |
| 9 | «Открыть папку данных» | **PASS** | Проводник на `…\Packages\NotNow.NotNowShell.Dev_…\LocalCache\Roaming\NotNow` с `notnow.ini`, `.log`, `.recovery`, `.onboarding` (`shots/sandbox-open-data-folder.png`) | Путь внутри пакета (виртуализированный `%APPDATA%`), как задумано в REVIEW п. 5 |
| 10 | Тёмная/светлая тема Windows пишется из пакета (REVIEW п. 3) | **PASS** | включил «Менять и режим Windows», выбрал Tokyo Night → настоящий `HKCU\…\Themes\Personalize`: `AppsUseLightTheme=0`, `SystemUsesLightTheme=0`; Solarized Light → обе `1` (читал скрипт без идентичности пакета) (`shots/sandbox-windows-mode-dark.png`, `shots/sandbox-windows-mode-light.png`) | Не проверено: возвращается ли режим Windows при выходе/удалении |
| 11 | Snap из пакета пишется в настоящий реестр | **PASS** | работающий NotNow: `EnableSnapAssistFlyout=0 SnapAssist=0 EnableSnapBar=0`; выключатель Snap вкл → ключи удалены (умолчание Windows), выкл → снова `0`; при выходе/удалении/аварийном выходе ключи удаляются | — |
| 12 | Три новых выключателя («Вернуть Windows как было»: панель Windows, Snap, автозапуск) | **PASS** | панель Windows вкл → `visible=True`, выкл → `visible=False`; Snap — п. 11; автозапуск выкл → `State=0`, вкл → `State=2` (`shots/sandbox-switches.png`, `shots/sandbox-give-back-page.png`) | — |
| 13 | Повторный запуск с плитки открывает Настройки (REVIEW п. 4) | **PASS** | второй `shell:AppsFolder\…!NotNowShell` → окно «Настройки NotNow Shell» | — |
| 14 | Запуск программ из лаунчера (Win+Пробел), вне песочницы пакета (REVIEW п. 8) | **PASS** (cmd, regedit) | «Command Prompt» и «Registry Editor» запущены; родитель — `explorer.exe`, у процесса **нет** идентичности пакета (`GetPackageFamilyName` → «нет пакета»), у `NotNow.exe` — есть (`shots/sandbox-launcher-command-prompt.png`) | Запасной путь (`ShellExecuteEx`, когда Проводника нет) не вызывался, не проверен |
| 14а | Запуск Notepad | **не проверено** | «Не удалось запустить: notepad.exe», в логе `Launch failed (2)` (`shots/sandbox-launcher-notepad-error.png`) | В образе Windows Sandbox **нет** `notepad.exe` (и `mspaint`), а Start-меню показывает «Notepad» — особенность образа, не ошибка NotNow |
| 14б | Запуск приложения из Магазина и файла | **не проверено** | — | В образе нет приложений Магазина (`calc.exe` не стартует), у файлов нет сопоставлений; список «Программы» берёт только ярлыки Пуск (`shots/sandbox-launcher-programs.png`) |
| 15 | Язык = язык Windows | **PASS** (частично) | в песочнице ru-RU: весь интерфейс русский, «Язык: Как в Windows» (`shots/sandbox-about-page.png`) | Другой язык Windows не ставил (нет языковых пакетов без скачивания); проверена только русская ветка |
| 16 | Мастер и гид на 1366×768 (R2) | **PASS** | экран 1366×768 при масштабе 150 % (самый тесный случай, логически ≈ 910×512): мастер целиком в экране, «Далее/Назад/Пропустить/Готово» нажимаются; гид: «Закрыть» и «Начать» внизу видны и нажимаются; в настройках меню слева прокручивается колесом (`shots/sandbox-small-wizard-1.png`, `-5.png`, `shots/sandbox-small-guide.png`, `shots/sandbox-small-settings.png`, `shots/sandbox-host-small-resolution.png`) | **Замечание 1:** строка заголовка этих окон под панелью NotNow |

## Замечания (не ломают выпуск, для разборщика)

1. **Заголовок окон под панелью на маленьком экране.** *(исправлено)* На 1366×768 (150 %) окна мастера, гида и настроек стоят с верхом y≈8…75, а панель NotNow (0…87 px) их перекрывает: кнопки закрытия/сворачивания не видны и не нажимаются мышью (кнопки внутри окна нажимаются). Как повторить: `dev/sandbox/resize-sandbox.ps1 1366 817`, запустить пакет; на `shots/sandbox-small-wizard-1.png` окно мастера `212,8,1154,760`, панель `0,0,1366,87`. Догадка по коду: расчёт положения не вычитает панель, `src/onboarding_wizard.hpp:680,695-700`, `src/onboarding.cpp:1517,1722-1725`.
2. **Диалоги «Сохранить/Загрузить настройки»** *(исправлено)* при первом открытии стоят в `C:\Windows\System32`. Лучше «Документы». Догадка: `src/ui_settings_page.hpp:653` (папка по умолчанию не задана).

**Исправлено (14.11.2026):** окна мастера, гида и настроек теперь размещаются внутри рабочей области монитора за вычетом видимой панели NotNow с любого края (`workarea::trimPanels`, `src/workarea.hpp`), даже если система ещё не зарезервировала место под панель. Диалоги сохранения/загрузки открываются в «Документах» (`SetDefaultFolder`, `src/ui_settings_page.hpp`). Проверено в песочнице 1366×768 при 150 % (обычная папка сборки, `dev/sandbox/NotNowQA-direct.wsb`; система там не резервирует место под панель — рабочая область `0,0,1366,768`): мастер, гид и настройки под панелью, кнопки заголовка видны (`shots/fix-sandbox-wizard.png`, `-guide.png`, `-settings.png`); на хосте — `shots/fix-sandbox-settings-host.png`.
3. **Обычное обновление `.msix` при запущенной программе** отказывает (`0x80073D02`); через Магазин/`-ForceApplicationShutdown` всё правильно. При ручной установке по ссылке стоит сказать «сначала выйдите из NotNow».
4. В образе песочницы нет Блокнота: в лаунчере виден пункт «Notepad», запуск даёт «Не удалось запустить». На обычной Windows 11 Блокнот есть.

## Что не удалось проверить и почему

- **Пакет Store-идентичности** (`-Store`): подписывает только Магазин, локально не установить. Манифест общий, отличаются только имя и издатель.
- **Приложение из Магазина и файл из лаунчера, Notepad/Calc**: в образе Windows Sandbox их нет.
- **Другой язык Windows** (кроме ru-RU) и **масштаб 125 %**: песочница берёт масштаб хоста (150 %), языковые пакеты без скачивания не добавить.
- **Запасной путь запуска** (Проводник недоступен) и «режим Windows возвращается после выхода»: отдельно не воспроизводились.
- Клавиши и мышь шли синтетически (`keybd_event`, `SendKeys`, `mouse_event`) только изнутри песочницы; на рабочем столе хозяина ничего не посылалось.

## Повторная проверка после `a27f2ba` (алиас `notnow-agent.exe` в основном приложении)

Пересобран и подписан тем же сертификатом `dist/NotNowShell-x64.msix` (dev-идентичность, 1.0.0.0), чистая песочница.

| Проверка | Результат | Доказательство |
|---|---|---|
| Пакет ставится | **PASS** | `Add-AppxPackage` без ошибок, `NotNow.NotNowShell.Dev 1.0.0.0` |
| В Пуске одна запись «NotNow Shell» | **PASS** | `Get-StartApps` → одна строка, AppID `…!NotNowShell`; в манифесте пакета одно приложение (`NotNowShell`) |
| Алиас запускает `NotNowAgent.exe`, а не `NotNow.exe` | **PASS** | `%LOCALAPPDATA%\Microsoft\WindowsApps\notnow-agent.exe` есть; `Start-Process … --help` → модуль процесса `…\NotNow.NotNowShell.Dev_…\NotNowAgent.exe`, в stdout справка «NotNow agent helper …»; процессов `NotNow.exe` при этом нет |
| NotNow нормально стартует из Пуска | **PASS** | `shell:AppsFolder\…!NotNowShell`: панель NotNow, панель Windows скрыта, процессы NotNow/Overview/Shelf/Onboarding (мастер) (`shots/sandbox-alias-start.png`) |

Заметка: при перенаправлении вывода внутри песочницы без консоли (`cmd /c … > файл`) справка не писалась, а через `Start-Process -RedirectStandardOutput` писалась. Это особенность проверочного окружения (программа графическая и подключается к консоли родителя), в обычном cmd/PowerShell, судя по коду `src/agent.cpp:143-151`, вывод идёт в консоль.
