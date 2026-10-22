# Выпуск в Steam

## Содержимое депо
`./build.ps1 -Tests`, затем `./package-steam.ps1` → `dist\steam\content`. В депо попадают
только EXE/DLL, стандартный `shellarchy.ini` и темы. `ShellarchySession.exe` (замена оболочки при
входе) и скрипты разработки не поставляются.

## Параметры запуска (Steamworks → Installation → General → Launch Options)
| Название | Executable | Arguments |
|---|---|---|
| Shellarchy | `Shellarchy.exe` | `--user-config` |
| Shellarchy (experimental, no Explorer) | `Shellarchy.exe` | `--hot-swap --user-config` |

- Без флагов режима Shellarchy работает **поверх Explorer** (решение 18.10.2026): панель задач Explorer убирается
  (`[explorer] hideTaskbar=1`), сочетания на Win перехватываются хуком (`[keys] modifier=win`), область уведомлений
  берёт наше окно (`[tray] takeover=1`). При выходе и после падения панель задач возвращается.
- `--autostart on|off|status` включает запуск при входе в Windows (ключ Run текущего пользователя); то же делает
  `[general] autostart=1` в `shellarchy.ini`.
- `--hot-swap` (экспериментально): панель, тайлинг и watchdog стартуют, затем Explorer закрывается сообщением 0x05B4.
  Выход из Shellarchy или Ctrl+Alt+Shift+Esc возвращает Explorer.
- `--user-config`: настройки, история и индекс Store живут в `%APPDATA%\Shellarchy`; при первом
  запуске копируются из `shellarchy.ini` рядом с EXE. Обновления Steam их не затрагивают.

## Особенности при запуске из Steam
- Steam показывает Shellarchy запущенным всё время сеанса; время «в игре» растёт. Это ожидаемо.
- Оверлей Steam не внедряется: интерфейс на GDI.
- Игровой режим не считает играми программы, запущенные из Shellarchy, хотя Shellarchy сам —
  потомок steam.exe (обход предков останавливается на процессе Shellarchy).
- Обновление Steam требует закрыть Shellarchy: файлы работающей оболочки заблокированы.

## Перед публикацией (этап 3–4)
- Мастер первого запуска: клавиши, тема, аварийный выход.
- Английский интерфейс (сейчас строки смешанные RU/EN).
- Подпись EXE/DLL, LICENSE, проверка tools/*.reference.cs.
