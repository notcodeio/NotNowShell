# Тайлинг: настоящие Brave и Files

## Изменения

Добавлен явно запускаемый стенд `tests/tiling_applications.cpp`. Он проверяет установленные приложения,
а не имитацию Chromium-класса: Brave `155.1.97.59` и текущий `build-codex/AetherUIFiles.exe`.
Проверены Smart/Master/Grid, явный float и возврат, логические пространства, лента,
восстановление неактивной вкладки группы, dissolution и исходная геометрия после завершения core.

В `src/group_tiling.hpp` и `src/ribbon_tiling.hpp` исправлен жизненный цикл native restore acknowledgment.
Запоздалое подтверждение собственного восстановления больше не считается отказом нового сворачивания
и не переводит окно в floating. Новое native MINIMIZESTART закрывает старое неподтверждённое
восстановление, если сейчас не выполняется обратный переход restore. Иначе следующий внешний restore
мог ошибочно приниматься за собственный и вкладка сворачивалась повторно.
Лимиты повторных native-запросов и безопасный отказ при действительном отказе приложения сохранены.
В `tests/tiling_groups_native.cpp` и `tests/tiling_ribbon.cpp` добавлены детерминированные регрессии.

Общие файлы: `build.ps1` — только opt-in параметры Applications/Browser/ApplicationWindows/
ApplicationIdleSeconds и сборка/запуск стенда; `CMakeLists.txt` — отдельная исполняемая цель.
В обычном `-Tests` браузер не запускается; цель не добавлена в автоматический CTest.
Дополнены этот отчёт и `docs/TILING-PROGRESS.md`. Коммитов и изменений чужих файлов нет.

## Изоляция

- Все исполняемые файлы и тестовые данные находятся только в `C:/dev/AetherUI/build-codex`.
- Каждый прогон создаёт уникальные `application-test-PID/aetherui.ini` и пустой `browser-profile`.
  Chromium документирует [отдельный профиль через --user-data-dir](https://www.chromium.org/developers/creating-and-using-profiles/).
  При обнаружении политики UserDataDir стенд отказывается от запуска.
- Приватный desktop не показывается пользователю; SwitchDesktop не вызывается.
  Приложения создаются suspended и возобновляются только после включения в собственный kill-on-close Job.
- Не используются пользовательский профиль, remote debugging, отключение sandbox, вход в аккаунт
  или автоматизация интерфейса браузера. Открываются только about:blank.
  Флаги ограничения фоновой сети не являются обещанием полного отсутствия сетевой активности.
- Files открывает только собственный тестовый каталог. Завершение затрагивает лишь принадлежащие
  тесту приложения. Отдельно проверяются завершение watcher и отсутствие процессов в Job.

## Проверки и измерения

Воспроизведение из корня проекта (остановить только запущенные core/watcher этой сборки перед пересборкой):

```powershell
./build.ps1 -Tests -Applications -Browser 'C:\Program Files\BraveSoftware\Brave-Browser\Application\brave.exe' -ApplicationWindows 3 -ApplicationIdleSeconds 30 -OutputDirectory build-codex
```

Повтор без пересборки, с тремя окнами браузера и Files:

```powershell
./build-codex/tiling-application-tests.exe 'C:\dev\AetherUI\build-codex\AetherUI.exe' 'C:\Program Files\BraveSoftware\Brave-Browser\Application\brave.exe' 3 2 'C:\dev\AetherUI\build-codex\AetherUIFiles.exe'
```

После исправления smoke `build-codex/tiling-applications-ack-fix-smoke-tests.log`:
**212 real application compatibility checks passed**, Built, код 0.
Финальный полный прогон `build-codex/tiling-applications-full-tests.log`: код 0, Built,
**0 FAIL, 1 SKIP** (clipboard). Итоговые строки checks passed присутствуют:

| Набор | Проверки |
|---|---:|
| Unit / модель / сцена | 599327 / 132846 / 216394 |
| Win32/workspace / память | 3127 / 69004 |
| Ribbon / group model / native groups | 373754 / 2476436 / 51 |
| Group UI / feedback/settings UI | 61 / 1172 |
| Integration / Files UI | 465 / 144 |
| Hot swap / optimizer / shell | 4 / 10 / 8 |
| Настоящие 3 Brave + Files | 212 |

Повторы на той же финальной сборке: `tiling-applications-final-repeat-3-tests.log` — 212 проверок,
`tiling-applications-final-repeat-7-tests.log` — 228 (7 Brave + Files). Оба код 0, FAIL нет;
watcher завершён, Job пуст, исходная геометрия восстановлена.
В полном mixed-прогоне 40 native отсчётов: p50 30.782 мс, p95 31.745 мс,
idle 29999.553 мс, CPU core 0.000 мс по счётчику, наблюдаемых изменений геометрии 0.
Ограничения методики ниже применяются и к этим цифрам.

Core и watcher снова запущены только из `build-codex`. Рабочий INI до/после совпадает:
SHA-256 `EE83844FBDECFA924F8E1170F5528AAED43A6472109EED0A0D4F76C18B613991`.
`git diff --check` проходит. CMake-конфигурация отдельно не собиралась; проверен Zig/build.ps1.

Исходные отказы сохранены в `tiling-applications-mixed-smoke-tests.log` и
`tiling-applications-ack-interim-full-tests.log`; они не выдаются за успешные прогоны.
Промежуточная polling-проверка `tiling-applications-displacement-observer-interim-tests.log`
заменена наблюдением root location WinEvent: быстрое восстановление могло завершиться между опросами.

Предшествующие измерения до исправления mixed-race (не подтверждение текущей версии):

| Реальные окна | Проверки | Native p50 / p95, мс | Idle, мс | CPU core, мс | Изменения геометрии в idle |
|---|---:|---:|---:|---:|---:|
| Brave 3 | 116 | 31.018 / 46.298 | 59984.849 | 62.500 | 0 |
| Brave 7 | 223 | 30.762 / 31.635 | 59989.972 | 0.000 | 0 |

Логи: `tiling-applications-brave-3-tests.log`, `tiling-applications-brave-7-tests.log`.
Первая серия содержит 10 отсчётов, вторая — 40; в текущем стенде 40 после двух прогревочных.
Интервал начинается перед внешним SetWindowPos и заканчивается подтверждённой native-геометрией
всех окон: включает приложение, очередь core и опрос, но не рисование содержимого приложения,
DWM/GPU или input-to-photon. CPU — только GetProcessTimes core, не браузера, Files, watcher или DWM.
Нулевой отсчёт CPU не доказывает отсутствие активности. Опрос каждые 5 мс не обнаруживает
любые кратковременные колебания между отсчётами. Это не обещание кадрового бюджета на любой машине.

## Ограничения

UAC clipboard-теста ранее отменён. Владелец разрешил повторить его позже; в этом шаге повышение
повторно не запрашивается. Один монитор: физические mixed-DPI/hotplug не проверены.
Brave не заменяет приёмку всех Electron/Store-приложений и повышенных окон.
Настоящие пользовательские Alt+Tab, мышиные drag/resize, speech screen reader, длительные GPU/frame
нагрузки, групповые сохранённые шаблоны и связанный workspace Undo остаются отдельными воротами.

Очистка старых собственных тестовых профилей не выполнена: составная PowerShell-команда с
`Remove-Item -LiteralPath $path -Recurse -Force` была отклонена до выполнения: `rejected: blocked by policy`.
Удаление другими инструментами не повторялось. Данные остаются в `build-codex/application-test-*`;
это тестовые данные, а не дополнительные сборки. Удалять чужие каталоги не предпринималось.
Новых скриншотов нет: внешний вид не менялся, desktop теста скрыт.
Ранее осмотренный renderer: `docs/shots/codex-tiling-groups-strip-ru.png` и
`docs/shots/codex-tiling-groups-menu-ru.png` — не снимки этого теста с настоящим браузером.

## Вопросы интегратору

Для текущего исправления дополнительных решений не требуется. Режимы Ribbon и Groups остаются opt-in;
рабочая Grid не переключается автоматически. Основной текущий шаг закончен;
это не закрывает весь многоэтапный продуктовый план.
