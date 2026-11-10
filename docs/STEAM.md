# Выпуск в Steam

## Содержимое депо
`./build.ps1 -Tests`, затем `./package-steam.ps1` → `dist\steam\content`. В депо попадают
только EXE/DLL, стандартный `notnow.ini` и темы. `NotNowSession.exe` (замена оболочки при
входе) и скрипты разработки не поставляются.

## Загрузка (steamcmd)
`./package-steam.ps1 -AppId <app> -DepotId <depot>` кладёт рядом с `content` папку `scripts` с `app_build.vdf` и
`depot_build.vdf` (пока нет аккаунта Steamworks, номера нулевые; 5.11.2026). Загрузка: из `dist\steam` выполнить
`steamcmd +login <имя> +run_app_build scripts/app_build.vdf +quit` (пароль и Steam Guard вводит владелец).

## Установщик вне Steam (5.11.2026, владелец)
`./package-setup.ps1` → `dist\NotNow-Setup-x64.exe` (`src/setup.cpp`). Ставит для текущего пользователя без прав
администратора в `%LOCALAPPDATA%\Programs\NotNow Shell`, ярлыки в меню «Пуск» (запуск и удаление), запись в
«Приложения» Windows, галочка «Запускать вместе с Windows» (значение Run `NotNow`, как у `--autostart`). NotNow
запускается с `--user-config`. В конце установки «Готово» с галочкой «Запустить NotNow Shell». Повторная установка =
обновление: работающая копия закрывается, файлы прошлой версии, которых нет в новой, удаляются (список `install.files`).
Удаление (как у обычных программ, владелец): один вопрос, затем удаляются папка программы целиком, ярлыки, автозапуск и
данные `%APPDATA%\NotNow` и `%LOCALAPPDATA%\NotNow` (в тестовом режиме `--reg-root` данные не трогаются).
Проверка без следов в системе: `--silent --dir <папка> --reg-root Software\NotNowSetupTest --start-menu <папка>`.

## Параметры запуска (Steamworks → Installation → General → Launch Options)
| Название | Executable | Arguments |
|---|---|---|
| NotNow Shell | `NotNow.exe` | `--user-config` |

Режим без Explorer (`--hot-swap`) в Launch Options первого выпуска НЕ добавлять: он экспериментальный (разбор 06.11.2026).

- Пакет содержит `notnow.package`: NotNow.exe, запущенный без параметров (свой ярлык, двойной щелчок в папке), берёт
  настройки из `%APPDATA%\NotNow`, как с `--user-config`. Папка сборки разработчика этого файла не имеет и остаётся «портативной».
- Удаление: Steamworks → Installation → General → Installscript = `installscript.vdf` (кладёт `package-steam.ps1`).
  Steam запускает `NotNow.exe --uninstall-cleanup`: закрывает NotNow из этой папки, возвращает панель задач/рабочую
  область/Snap после аварии, убирает автозапуск и регистрацию терминала по умолчанию. Настройки пользователя остаются.

- Без флагов режима NotNow Shell работает **поверх Explorer** (решение 18.10.2026): панель задач Explorer убирается
  (`[explorer] hideTaskbar=1`), сочетания по умолчанию Win+Ctrl+Alt через обычную регистрацию, без перехватчика клавиатуры
  (`[keys] modifier=winctrlalt`, решение владельца 10.11.2026; `modifier=win` — перехват Win по желанию пользователя), область уведомлений
  берёт наше окно (`[tray] takeover=1`). При выходе и после падения панель задач возвращается.
- `--autostart on|off|status` включает запуск при входе в Windows (ключ Run текущего пользователя); то же делает
  `[general] autostart=1` в `notnow.ini`.
- `--hot-swap` (экспериментально): панель, тайлинг и watchdog стартуют, затем Explorer закрывается сообщением 0x05B4.
  Выход из NotNow Shell или Ctrl+Alt+Shift+Esc возвращает Explorer.
- `--user-config`: настройки, история и индекс Store живут в `%APPDATA%\NotNow`; при первом
  запуске копируются из `notnow.ini` рядом с EXE. Обновления Steam их не затрагивают.

## Особенности при запуске из Steam
- Steam показывает NotNow Shell запущенным всё время сеанса; время «в игре» растёт. Это ожидаемо.
- Оверлей Steam: интерфейс теперь на Direct2D/D3D, поэтому оверлей может внедриться в NotNow.exe. В Steamworks выключить
  оверлей для приложения и проверить на тестовой сборке (разбор 06.11.2026).
- Переменные Steam (`SteamAppId`, `SteamGameId`, `SteamOverlayGameId` и др.) ядро удаляет при старте (`src/steam_env.hpp`):
  программы и игры, запущенные из NotNow Shell, не должны считать себя NotNow Shell.
- Игровой режим не считает играми программы, запущенные из NotNow Shell, хотя NotNow Shell сам —
  потомок steam.exe (обход предков останавливается на процессе NotNow Shell).
- Обновление Steam требует закрыть NotNow Shell: файлы работающей оболочки заблокированы.

## Перед публикацией (этап 3–4)
- Мастер первого запуска: клавиши, тема, аварийный выход.
- Английский интерфейс (сейчас строки смешанные RU/EN).
- Подпись EXE/DLL, LICENSE, проверка tools/*.reference.cs.
