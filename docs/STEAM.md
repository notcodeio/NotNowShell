# Выпуск в Steam

## Содержимое депо
`./build.ps1 -Tests`, затем `./package-steam.ps1` → `dist\steam\content`. В депо попадают
только EXE/DLL, стандартный `aetherui.ini` и темы. `AetherUISession.exe` (замена оболочки при
входе) и скрипты разработки не поставляются.

## Параметры запуска (Steamworks → Installation → General → Launch Options)
| Название | Executable | Arguments |
|---|---|---|
| AetherUI | `AetherUI.exe` | `--hot-swap --user-config` |
| Preview (Explorer stays) | `AetherUI.exe` | `--user-config` |

- `--hot-swap`: панель, тайлинг и watchdog стартуют, затем Explorer закрывается сообщением 0x05B4.
  Выход из AetherUI или Ctrl+Alt+Shift+Esc возвращает Explorer.
- `--user-config`: настройки, история и индекс Store живут в `%APPDATA%\AetherUI`; при первом
  запуске копируются из `aetherui.ini` рядом с EXE. Обновления Steam их не затрагивают.

## Особенности при запуске из Steam
- Steam показывает AetherUI запущенным всё время сеанса; время «в игре» растёт. Это ожидаемо.
- Оверлей Steam не внедряется: интерфейс на GDI.
- Игровой режим не считает играми программы, запущенные из AetherUI, хотя AetherUI сам —
  потомок steam.exe (обход предков останавливается на процессе AetherUI).
- Обновление Steam требует закрыть AetherUI: файлы работающей оболочки заблокированы.

## Перед публикацией (этап 3–4)
- Мастер первого запуска: клавиши, тема, аварийный выход.
- Английский интерфейс (сейчас строки смешанные RU/EN).
- Подпись EXE/DLL, LICENSE, проверка tools/*.reference.cs.
