# План подготовки NotNow Shell к релизу в Steam — 10.11.2026

## Цель
Устранение всех блокеров перед релизом NotNow Shell в Steam, обеспечение стабильности прогона тестов (`build.ps1 -Tests`), 100% локализации (EN/RU), отказоустойчивости экстренного возврата к Проводнику и чистого удаления программы.

---

## 1. Аварийный возврат к Проводнику («Restore Windows Explorer & Exit»)
### Текущее состояние:
- В контекстное меню панели добавлен пункт `tr::MenuRestoreExplorer` («Вернуть стандартный Explorer и выйти» / «Restore Windows Explorer & Exit») первого уровня (без вложенности в подменю) перед выходом, выделенный цветом опасности (`danger = true`).
- В настройки (`ui_settings_page.hpp`) добавлен пункт `@restore` в раздел `Advanced` («Дополнительно»), активирующий команду `RestoreExplorer`.
- В `main.cpp` обработчик `RestoreExplorer` ищет `restore-explorer.ps1` в папке программы и корне репозитория.

### Выявленные риски и доработки:
1. **Автономность без PowerShell**: В релизной сборке Steam или при запрещённой политике PowerShell (`ExecutionPolicy Restricted`) вызов скрипта `.ps1` может не сработать.
   - Добавить прямой C++ откат Winlogon Shell (в `HKCU\Software\Microsoft\Windows NT\CurrentVersion\Winlogon` и `HKLM` при наличии прав) на `explorer.exe`.
   - Гарантированный запуск `explorer.exe`, если окно `Shell_TrayWnd` отсутствует.
   - Восстановление оригинального состояния панели задач из журнала восстановления.

---

## 2. 100% Английская и русская локализация UI
### Текущее состояние:
- Таблица строк `src/strings.hpp`: 333 строки (`enum tr::Id`), проверены 1:1 по индексам в массивах `en` и `ru`.
- Все UI-элементы в `launcher`, `panel`, `tray`, `files`, `control`, `mixer`, `quick`, `peek`, `snip`, `onboarding` проверены на использование `tr::get()` и `tr::pick(L"EN", L"RU")`.
- Локализация динамических строк (числительные, окончания «запись/записи/записей», калькулятор, календарь) проверена.

---

## 3. Стабильность сборки и тестов (`build.ps1 -Tests`)
### Выявленная проблема (FAIL в Files UI):
- **Симптом**: При выполнении `build.ps1 -Tests` тест падает:
  `FAIL file for Shift+Del listed` в `tests/files_ui.cpp:362`.
- **Root Cause**: Асинхронная гонка потоков (`race condition`): после выхода из корзины кнопкой `Back` (`settled() && directory == root`) создаётся файл `forever.txt` функцией `make(L"forever.txt")`. Поток наблюдения за каталогом `watchThread` создаётся асинхронно через `CreateThread`. Под нагрузкой компилятора и тестов `watchThread` не успевает вызвать `ReadDirectoryChangesW` до того, как тестовый поток запишет файл. Уведомление ядра Windows о создании файла теряется, повторное чтение не триггерится, и тест зависает до таймаута в 10 секунд.
- **Решение**:
  - В `src/files_watch.hpp` устанавливать свойство окна `SetPropW(shared->owner, L"NotNow.Files.Watching", (HANDLE)shared->token)` сразу после успешного вызова `ReadDirectoryChangesW`.
  - В `tests/files_ui.cpp` перед созданием файла синхронизироваться по предикату `settled() && directory == root && GetPropW(uiBrowser, L"NotNow.Files.Watching")`.

---

## 4. Чистое удаление, восстановление и изоляция настроек
### Анализ и доработки:
1. **Изоляция настроек**: В релизной сборке Steam присутствует маркер `notnow.package`, который направляет настройки в `%APPDATA%\NotNow\notnow.ini` (`paths::userConfig`), предотвращая перезапись пользовательских настроек при обновлениях Steam.
2. **Очистка при удалении (`--uninstall-cleanup`)**:
   - `main.cpp`: При вызове `--uninstall-cleanup` из `installscript.vdf` Steam:
     - Остановка всех экземпляров NotNow Shell.
     - Запуск `--recover` для возврата панели задач, рабочей области и Snap из журнала.
     - Удаление записи автозапуска из `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.
     - Сброс NotNow Terminal из системных терминалов по умолчанию.
     - Проверка и сброс значения Winlogon Shell в `HKCU` и `HKLM` (если оно указывало на NotNow), чтобы пользователь не остался с черным экраном после удаления через Steam.

---

## 5. График выполнения
- [x] Полный статический и динамический аудит кодовой базы NotNowShell.
- [x] Проверка строк локализации `src/strings.hpp` и UI-модулей.
- [x] Исправление состояния готовности `fileswatch::Watcher` в `src/files_watch.hpp` и `src/files_nav.hpp`.
- [x] Исправление проверки в `tests/files_ui.cpp`.
- [x] Усиление безопасности аварийного выхода `RestoreExplorer` и `--uninstall-cleanup` в `src/main.cpp`.
- [x] Полный успешный контрольный прогон `build.ps1 -Tests`.
