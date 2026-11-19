# NotNow Shell — Privacy Policy / Политика конфиденциальности

*Last updated: November 2026 / Дата обновления: ноябрь 2026*  
*Copyright © 2026 NotNow. All rights reserved.*

---

## English Version

### 1. Introduction and Core Philosophy
NotNow Shell is a native, lightweight desktop environment and shell for Windows 11 designed with **complete privacy by design**. We believe that your desktop, your open windows, your commands, and your clipboard are entirely your own private domain.

**NotNow Shell operates 100% offline. The application does not collect, track, store, or transmit any personal data, telemetric data, analytics, or usage statistics to external servers or third parties.**

### 2. Verified Offline Architecture
NotNow Shell is built using native C++17, Win32 API, and Direct2D. The codebase undergoes continuous architecture audits:
- **No Network Libraries:** The application does not link against or call network libraries such as `WinHTTP`, `WinINet`, `urlmon` (`URLDownloadToFile`), or socket APIs (`ws2_32.lib` / Winsock).
- **No Store Network Capabilities:** The Microsoft Store application package (MSIX) declares strictly desktop execution capabilities (`runFullTrust`) and does not request `internetClient` or `internetClientServer` network capabilities in its package manifest.
- **No Analytics / Telemetry:** There are no SDKs, trackers, or hidden analytics beacons integrated into the software.

### 3. Local Data Storage & User Control
All settings, caches, and session data are stored strictly on your local disk within your Windows user profile (`%LOCALAPPDATA%\NotNow`, `%APPDATA%\NotNow`, or the local `notnow.ini` configuration file). Below is an exhaustive breakdown of all local data handled by NotNow Shell:

| Component | Stored Information | Local Storage Location | Retention & How to Clear |
| :--- | :--- | :--- | :--- |
| **Settings & Layouts** | Theme preferences, window tiling rules, panel layout, keybindings, pinned applications | `notnow.ini` | Stored persistently. You can edit settings in UI, modify `notnow.ini`, or delete the file to restore defaults. |
| **Launcher History** | Up to 50 recently launched applications and files to prioritize fast search | `<ini>.history.ini`, `<ini>.files.history.ini` | Can be disabled by setting `[launcher] history=0`. Delete the `.history.ini` files to wipe history. |
| **Clipboard History** | Optional history of copied text snippets, file lists, and images | `<ini>.clipboard` and `<ini>.clipboard.d\` | **Disabled by default** (`enabled=0`, `persist=0`). When enabled, respects password managers (entries flagged with `ExcludeClipboardContentFromMonitorProcessing` or `CanIncludeInClipboardHistory=0` are strictly ignored). Clearable from UI or by deleting the file. |
| **Safe** | Logins and passwords you add or import into the Safe tab of the shelf | `<ini>.safe` | Created only when you set a master password. Encrypted with AES-256-GCM under a key made from the master password (PBKDF2-SHA256) and wrapped with Windows DPAPI, so it opens only with the master password and only for your Windows account. Nothing is sent anywhere. A copied password is marked so clipboard histories skip it and leaves the clipboard after 20 seconds. The safe locks itself after 3 minutes without use. Delete the file to remove it. |
| **Notification Center** | Notification messages received via system tray icons | `<ini>.notifications.log` | Circular log limited to 96 KB (~150 records). Can be disabled via `[notifications] keepHistory=0`. |
| **Search Index** | Local file names and paths on fixed drives for instant search (`NotNowIndex.exe`) | In-memory only; no persistent database | Operates with normal user rights. File content search is restricted to user-whitelisted folders (`fileContentFolders`). Cloud placeholders (e.g. OneDrive) are never accessed. Disabled via `[launcher] fileIndex=0`. |
| **AI Agents Status** | Local session state of development agents (Claude Code, OpenAI Codex, Google Antigravity, custom hooks) | `%LOCALAPPDATA%\NotNow\agents\` | Operates strictly via local CLI hook (`notnow-agent.exe`). Only status events (idle, working, waiting for input) and session timestamps are saved locally. Prompts, code, and chat content are never monitored, read, or stored. |
| **Crash & Diagnostic Logs** | Diagnostic error logs and process crash dumps | `<ini>.log`, `%LOCALAPPDATA%\NotNow\crashes\` (max 5 dumps) | Retained locally for troubleshooting. When using "Export Diagnostic Report", logs are bundled into a local `.zip` file with the Windows username automatically sanitized to `<user>`. The report is never uploaded automatically; the user decides whether to share it. |

### 4. Local System Integrations & External Interactions
To avoid any ambiguity, the following interactions with the Windows operating system are clarified:
- **Wi-Fi & Network Controls:** The quick settings flyout uses the local Windows Native Wi-Fi API (`wlanapi.dll`) solely to query local Wi-Fi interface status, display available networks, and allow you to toggle Wi-Fi or switch connections. No network telemetry or scanning data is sent externally.
- **Web Search & URL Launching:** When you explicitly trigger an internet search (e.g., typing `? search query` in the launcher) or open a web URL, NotNow Shell delegates the request to your default web browser via the standard Windows `ShellExecuteW` API. NotNow Shell does not perform the web request itself.
- **Web search:** The search query goes to the search engine you choose in Settings > Search and launch (Google by default; Bing, DuckDuckGo, Yandex or your own address). The query is sent only when you pick the web search row, and only through your browser.
- **Windows notifications:** If the notification card is on (`[notifications] systemToasts=1`), NotNow Shell reads the notifications other apps show, read-only, from the Windows notification database on your PC, to show them near the panel. They are not sent anywhere. Turn it off in Settings > Icons and notifications.
- **Microphone level:** The volume mixer shows the live level of your microphone only while the mixer window is open. Sound is not recorded or stored.
- **Screenshots:** Screenshots you take with NotNow are saved only where you choose or copied to the clipboard.
- **Audio Sessions:** The volume mixer interacts locally with the Windows Core Audio API to monitor and adjust volume levels of running processes.

### 5. Data Deletion and Uninstallation
Microsoft Store version: uninstalling NotNow Shell in Windows Settings > Apps removes the program together with all its settings and histories. Before uninstalling you can keep your settings with Settings > About > Save settings to a file.

Because all data resides exclusively on your local device, uninstalling NotNow Shell via Windows Settings > Installed Apps removes the application binaries. To completely remove all user data and preferences, delete the `%LOCALAPPDATA%\NotNow` and `%APPDATA%\NotNow` directories.

### 6. Contact Information
If you have any questions or feedback regarding this Privacy Policy, please contact the development team:
- **Developer:** NotNow
- **Email:** creonicmusic@gmail.com

---

## Русская версия

### 1. Введение и основные принципы
NotNow Shell — это нативная легковесная оболочка рабочего стола для Windows 11, созданная на принципах **полной конфиденциальности и локальности данных** (Privacy by Design). Мы убеждены, что ваш рабочий стол, открытые окна, запущенные команды и буфер обмена принадлежат исключительно вам.

**NotNow Shell работает на 100% автономно в режиме офлайн. Приложение не собирает, не отслеживает, не хранит и не передает персональные данные, телеметрию, аналитику или статистику использования на внешние серверы или третьим лицам.**

### 2. Подтверждённая локальная архитектура
NotNow Shell разработана на C++17, Win32 API и Direct2D. Архитектура приложения гарантирует отсутствие сетевой активности:
- **Отсутствие сетевых библиотек:** В коде программы отсутствуют вызовы и связывание с сетевыми библиотеками `WinHTTP`, `WinINet`, `urlmon` (`URLDownloadToFile`) и сокетами Winsock (`ws2_32.lib`).
- **Отсутствие сетевых разрешений в Microsoft Store:** Пакет приложения для Microsoft Store (MSIX) запрашивает исключительно базовые десктопные права (`runFullTrust`) и не запрашивает разрешений на доступ к интернету (`internetClient` или `internetClientServer`).
- **Отсутствие телеметрии и трекеров:** В продукте полностью отсутствуют аналитические модули, сторонние SDK и трекеры.

### 3. Локальное хранение данных и управление ими
Все настройки, кеши и истории хранятся исключительно на локальном диске в профиле пользователя Windows (`%LOCALAPPDATA%\NotNow`, `%APPDATA%\NotNow` или в файле `notnow.ini`). Ниже приведен полный список локальных данных:

| Компонент | Сохраняемые данные | Место хранения | Управление и удаление |
| :--- | :--- | :--- | :--- |
| **Настройки и раскладки** | Выбранная тема, правила оконного тайлинга, панель задач, сочетания клавиш, закрепления | `notnow.ini` | Хранятся постоянно. Можно изменять в интерфейсе, редактировать файл вручную или удалить его для сброса к заводским настройкам. |
| **История лаунчера** | До 50 недавно запущенных программ и файлов для ускорения повторного поиска | `<ini>.history.ini`, `<ini>.files.history.ini` | Отключается параметром `[launcher] history=0`. Удаление указанных файлов полностью очищает историю. |
| **История буфера обмена** | Скопированный текст, пути файлов и эскизы изображений | `<ini>.clipboard` и папка `<ini>.clipboard.d\` | **По умолчанию выключена** (`enabled=0`, `persist=0`). Поддерживает исключение конфиденциальных данных (пароли и секреты от менеджеров паролей с флагами `ExcludeClipboardContentFromMonitorProcessing` / `CanIncludeInClipboardHistory=0` не сохраняются). Очищается из UI или удалением файла. |
| **Сейф** | Логины и пароли, которые вы добавили или перенесли во вкладку «Сейф» полки | `<ini>.safe` | Создаётся только после того, как вы задали мастер-пароль. Зашифрован AES-256-GCM с ключом из мастер-пароля (PBKDF2-SHA256) и дополнительно обёрнут в Windows DPAPI: открывается только мастер-паролем и только в вашей учётной записи Windows. Ничего никуда не отправляется. Скопированный пароль помечается, чтобы истории буфера его пропускали, и через 20 секунд убирается из буфера. Сейф сам запирается через 3 минуты без использования. Чтобы удалить, удалите файл. |
| **Центр уведомлений** | История уведомлений, полученных через иконки трея | `<ini>.notifications.log` | Кольцевой журнал размером до 96 КБ (~150 записей). Отключается параметром `[notifications] keepHistory=0`. |
| **Поисковый индекс** | Имена файлов и папок на локальных дисках (`NotNowIndex.exe`) | Только в оперативной памяти; база на диске отсутствует | Работает с правами обычного пользователя. Поиск по содержимому файлов выполняется только в разрешённых папках (`fileContentFolders`). Облачные файлы OneDrive не скачиваются. Отключается параметром `[launcher] fileIndex=0`. |
| **Статус ИИ-агентов** | Состояние локальных сессий разработки (Claude Code, OpenAI Codex, Google Antigravity, свои хуки) | `%LOCALAPPDATA%\NotNow\agents\` | Работает через локальный CLI-хук (`notnow-agent.exe`). Сохраняются только статусы сессий (ожидание, работа, завершение). Текст промптов, код проектов и переписка не отслеживаются и никуда не передаются. |
| **Диагностические журналы и дампы сбоев** | Лог запуска и работы, дампы памяти при сбоях | `<ini>.log`, `%LOCALAPPDATA%\NotNow\crashes\` (до 5 дампов) | Хранятся локально. При формировании отчёта («Собрать отчёт») создаётся локальный ZIP-архив на рабочем столе с автоматической маскировкой имени пользователя на `<user>`. Архив отправляется только лично пользователем по его желанию. |

### 4. Взаимодействие с компонентами Windows
Для абсолютной прозрачности описаны следующие системные взаимодействия:
- **Управление Wi-Fi:** Виджет быстрых настроек использует локальный системный API Windows Native Wi-Fi (`wlanapi.dll`) исключительно для опроса состояния адаптера, отображения списка сетей и переключения соединений по вашей команде. Данные сканирования никуда не передаются.
- **Веб-поиск и ссылки:** При явном выборе веб-поиска (например, ввод `? запрос` в строке лаунчера) или открытии URL-адреса NotNow Shell вызывает стандартный системный вызов `ShellExecuteW`, открывая ваш браузер по умолчанию. Сетевой запрос делает браузер, а не NotNow Shell.
- **Веб-поиск:** Запрос уходит в поисковую систему, которую вы выбрали в Настройках > Поиск и запуск (по умолчанию Google; также Bing, DuckDuckGo, Яндекс или свой адрес). Запрос отправляется только когда вы выбрали строку веб-поиска, и только через ваш браузер.
- **Уведомления Windows:** Если включена карточка уведомлений (`[notifications] systemToasts=1`), NotNow Shell читает уведомления других программ — только чтение — из базы уведомлений Windows на вашем ПК, чтобы показать их у панели. Никуда они не передаются. Отключается в Настройках > Значки и уведомления.
- **Уровень микрофона:** Микшер громкости показывает уровень микрофона только пока окно микшера открыто. Звук не записывается и не сохраняется.
- **Снимки экрана:** Снимки экрана, сделанные в NotNow, сохраняются только туда, куда вы укажете, или копируются в буфер обмена.
- **Управление громкостью:** Микшер взаимодействует с Windows Core Audio API для локального отображения и регулировки уровня звука запущенных программ.

### 5. Удаление данных и деинсталляция
Версия из Microsoft Store: удаление NotNow Shell через Параметры Windows > Приложения удаляет программу вместе со всеми настройками и историями. Перед удалением настройки можно сохранить: Настройки > О программе > Сохранить настройки в файл.

Поскольку все данные хранятся только локально, стандартное удаление программы через «Параметры Windows» > «Установленные приложения» удаляет исполняемые файлы. Для полного удаления пользовательских настроек и историй достаточно удалить папки `%LOCALAPPDATA%\NotNow` и `%APPDATA%\NotNow`.

### 6. Контакты
По любым вопросам относительно политики конфиденциальности вы можете обратиться к разработчикам:
- **Разработчик:** NotNow
- **Электронная почта:** creonicmusic@gmail.com
