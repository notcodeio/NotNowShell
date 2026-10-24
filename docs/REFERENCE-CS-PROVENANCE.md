# C# reference files: observed provenance, 24.10.2026

Факты, без юридического вывода. В `C:\dev\AetherUI-codex2` папки tools нет. Прочитаны четыре файла в `C:\dev\AetherUI\tools` (только чтение). Они не перечислены как исходники компиляции или содержимое Steam-пакета в текущих build.ps1/package-steam.ps1.

| Локальный файл | Наблюдение и место проверки upstream | SHA256 локальных байтов |
|---|---|---|
| NotificationArea.reference.cs | namespace ManagedShell.WindowsTray; класс NotificationArea. Сопоставимый [NotificationArea.cs](https://github.com/cairoshell/ManagedShell/blob/master/src/ManagedShell.WindowsTray/NotificationArea.cs) | `CAC2DC3536ED25612EA4B058DDAB76B6CABE6FE846DF8E58B83AD5CB809D6F73` |
| TrayService.reference.cs | тот же namespace, TrayService, Shell_TrayWnd/TrayNotifyWnd. Сопоставимый [TrayService.cs](https://github.com/cairoshell/ManagedShell/blob/master/src/ManagedShell.WindowsTray/TrayService.cs) | `B77A0190CD9661EE6E997601B09E29ED2EF135FC6F0045EA012E0B998BBA7D28` |
| SafeNotify.reference.cs | SafeNotifyIconData; upstream файл называется [SafeNotifyIconData.cs](https://github.com/cairoshell/ManagedShell/blob/master/src/ManagedShell.WindowsTray/SafeNotifyIconData.cs) | `FCBC9CD128DE8D9EA1A21384CEFDCACEA372D4A0C94BB79B114B94DA1FF3D3A3` |
| Shell32.reference.cs | namespace ManagedShell.Interop, NativeMethods, APPBARDATA и Shell32 interop. Сопоставимый [NativeMethods.Shell32.cs](https://github.com/cairoshell/ManagedShell/blob/master/src/ManagedShell.Interop/NativeMethods.Shell32.cs) | `7C2C59C4F5C70E2F317066549821D89D938416F8E5D889010DAC2C91B3256BEB` |

На дату проверки в [LICENSE репозитория ManagedShell](https://github.com/cairoshell/ManagedShell/blob/master/LICENSE) указан Apache License 2.0. Это установленный факт об upstream, а не доказательство лицензии каждой локальной строки. В открытых началах локальных файлов нет записи URL, даты загрузки и точного commit. Побайтовое совпадение с конкретной исторической ревизией не установлено. Ссылки master меняются; перед выпуском нужно закрепить найденную ревизию.

Что ещё проверить интегратору: откуда и когда загружены эти четыре файла; история их добавления и сохранённые исходные уведомления; какие фрагменты использовались в C++ (сравнение с зафиксированным upstream commit); наличие отдельных уведомлений конкретных файлов. Наличие файлов рядом с исходниками само по себе не устанавливает использование или отсутствие использования в продукте.

В этой партии tools, LICENSE проекта, подпись и сертификаты не менялись. Решение о лицензии продукта и условиях распространения остаётся владельцу после проверки происхождения.
