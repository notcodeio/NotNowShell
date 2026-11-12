#pragma once
// Windows 11 settings pages the launcher search can open ("обновления", "printer"). Every address is taken from Microsoft's
// "Launch the Windows Settings app" (ms-settings: URI scheme reference); pages that Windows 11 removed or that only exist with
// special hardware or an enterprise setup are left out on purpose. `words` are extra search words in both languages.
namespace winsettings {
struct Page {
    const wchar_t* uri;
    const wchar_t* en;
    const wchar_t* ru;
    const wchar_t* words;
};
inline const Page* pages(unsigned& count) {
    static const Page table[] = {
        {L"ms-settings:printers", L"Printers & scanners", L"Принтеры и сканеры", L"printer scanner print printing принтер сканер печать"},
        {L"ms-settings:windowsupdate", L"Windows Update", L"Центр обновления Windows", L"updates update upgrade обновления обновление апдейт"},
        {L"ms-settings:windowsupdate-history", L"Update history", L"Журнал обновлений", L"updates installed history обновления история"},
        {L"ms-settings:mousetouchpad", L"Mouse", L"Мышь", L"mouse pointer cursor speed scroll мышка курсор указатель скорость прокрутка"},
        {L"ms-settings:devices-touchpad", L"Touchpad", L"Сенсорная панель", L"touchpad trackpad gestures тачпад тачпэд жесты"},
        {L"ms-settings:typing", L"Typing", L"Ввод", L"typing autocorrect spelling keyboard автозамена орфография набор текста"},
        {L"ms-settings:dateandtime", L"Date & time", L"Дата и время", L"clock time zone timezone часы часовой пояс время"},
        {L"ms-settings:regionformatting", L"Region", L"Регион", L"region format country regional страна формат даты региональные"},
        {L"ms-settings:regionlanguage", L"Language & region", L"Язык и регион", L"language input keyboard layout язык раскладка клавиатуры"},
        {L"ms-settings:yourinfo", L"Your info", L"Ваши данные", L"account profile picture avatar учётная запись аккаунт профиль фото"},
        {L"ms-settings:emailandaccounts", L"Email & accounts", L"Электронная почта и учётные записи", L"email mail accounts почта аккаунты"},
        {L"ms-settings:otherusers", L"Family & other users", L"Семья и другие пользователи", L"users add user family account пользователи добавить пользователя семья учётные записи"},
        {L"ms-settings:signinoptions", L"Sign-in options", L"Варианты входа", L"password pin hello fingerprint face login пароль пин вход отпечаток пальца лицо"},
        {L"ms-settings:defaultapps", L"Default apps", L"Приложения по умолчанию", L"default browser program open with браузер по умолчанию программа открытие файлов"},
        {L"ms-settings:appsfeatures", L"Installed apps", L"Установленные приложения", L"apps programs uninstall features удалить программу приложения программы удаление"},
        {L"ms-settings:startupapps", L"Startup apps", L"Автозагрузка", L"startup autostart boot автозапуск запуск при входе"},
        {L"ms-settings:storagesense", L"Storage", L"Память устройства", L"storage disk space cleanup drive диск место очистка хранилище память"},
        {L"ms-settings:disksandvolumes", L"Disks & volumes", L"Диски и тома", L"disks volumes partitions drives format диски разделы тома форматирование"},
        {L"ms-settings:display", L"Display", L"Дисплей", L"screen monitor resolution scale brightness refresh rate экран монитор разрешение масштаб яркость частота обновления"},
        {L"ms-settings:nightlight", L"Night light", L"Ночной свет", L"night light blue light warm color ночной режим синий свет тёплый"},
        {L"ms-settings:sound", L"Sound", L"Звук", L"sound audio volume speakers headphones output input громкость динамики наушники аудио"},
        {L"ms-settings:apps-volume", L"Volume mixer", L"Микшер громкости", L"volume mixer app volume микшер громкость приложений"},
        {L"ms-settings:bluetooth", L"Bluetooth & devices", L"Bluetooth и устройства", L"bluetooth devices pair wireless блютуз устройства подключить"},
        {L"ms-settings:autoplay", L"AutoPlay", L"Автозапуск носителей", L"autoplay usb flash drive автовоспроизведение флешка"},
        {L"ms-settings:network-status", L"Network & internet", L"Сеть и интернет", L"network internet connection status сеть интернет подключение"},
        {L"ms-settings:network-wifi", L"Wi-Fi", L"Wi-Fi", L"wifi wi-fi wireless вайфай вай-фай беспроводная сеть"},
        {L"ms-settings:network-vpn", L"VPN", L"VPN", L"vpn virtual private network впн"},
        {L"ms-settings:network-proxy", L"Proxy", L"Прокси-сервер", L"proxy server прокси"},
        {L"ms-settings:network-airplanemode", L"Airplane mode", L"Режим «в самолёте»", L"airplane flight mode режим полёта самолёт"},
        {L"ms-settings:notifications", L"Notifications", L"Уведомления", L"notifications alerts focus do not disturb уведомления оповещения не беспокоить"},
        {L"ms-settings:powersleep", L"Power & battery", L"Питание и батарея", L"power battery sleep screen timeout питание батарея сон электропитание аккумулятор"},
        {L"ms-settings:personalization", L"Personalization", L"Персонализация", L"personalize appearance look оформление внешний вид"},
        {L"ms-settings:personalization-background", L"Background", L"Фон", L"background wallpaper desktop picture обои фон рабочий стол"},
        {L"ms-settings:colors", L"Colors", L"Цвета", L"colors accent dark mode light mode цвет акцент тёмная тема светлая тема"},
        {L"ms-settings:themes", L"Themes", L"Темы", L"themes theme тема оформления"},
        {L"ms-settings:lockscreen", L"Lock screen", L"Экран блокировки", L"lock screen экран блокировки заставка"},
        {L"ms-settings:taskbar", L"Taskbar", L"Панель задач", L"taskbar панель задач"},
        {L"ms-settings:personalization-start", L"Start", L"Пуск", L"start menu меню пуск"},
        {L"ms-settings:fonts", L"Fonts", L"Шрифты", L"fonts typeface шрифт"},
        {L"ms-settings:easeofaccess-display", L"Text size & display accessibility", L"Специальные возможности: размер текста", L"text size bigger text brightness размер текста крупный текст accessibility специальные возможности"},
        {L"ms-settings:easeofaccess-magnifier", L"Magnifier", L"Лупа", L"magnifier zoom lupa увеличение экрана accessibility специальные возможности"},
        {L"ms-settings:easeofaccess-narrator", L"Narrator", L"Экранный диктор", L"narrator screen reader диктор чтение с экрана accessibility специальные возможности"},
        {L"ms-settings:easeofaccess-colorfilter", L"Color filters", L"Цветовые фильтры", L"color filters colour blind grayscale цветовой фильтр дальтонизм чёрно-белый accessibility специальные возможности"},
        {L"ms-settings:easeofaccess-highcontrast", L"Contrast themes", L"Контрастные темы", L"high contrast contrast themes контрастность высокая контрастность accessibility специальные возможности"},
        {L"ms-settings:easeofaccess-keyboard", L"Accessibility: keyboard", L"Специальные возможности: клавиатура", L"sticky keys filter keys on-screen keyboard залипание клавиш экранная клавиатура accessibility специальные возможности"},
        {L"ms-settings:privacy-microphone", L"Microphone privacy", L"Конфиденциальность: микрофон", L"microphone mic privacy permissions микрофон доступ приложений"},
        {L"ms-settings:privacy-webcam", L"Camera privacy", L"Конфиденциальность: камера", L"camera webcam privacy permissions камера веб-камера доступ приложений"},
        {L"ms-settings:camera", L"Cameras", L"Камеры", L"camera webcam cameras камера веб-камера"},
        {L"ms-settings:privacy-location", L"Location privacy", L"Конфиденциальность: расположение", L"location gps privacy расположение геолокация местоположение"},
        {L"ms-settings:privacy", L"Privacy & security", L"Конфиденциальность и защита", L"privacy security конфиденциальность безопасность приватность"},
        {L"ms-settings:windowsdefender", L"Windows Security", L"Безопасность Windows", L"security antivirus defender firewall virus безопасность антивирус защитник брандмауэр вирусы"},
        {L"ms-settings:recovery", L"Recovery", L"Восстановление", L"recovery reset this pc restore advanced startup восстановление сброс компьютера вернуть в исходное состояние"},
        {L"ms-settings:troubleshoot", L"Troubleshoot", L"Устранение неполадок", L"troubleshoot fix problems diagnostics неполадки проблемы диагностика исправить"},
        {L"ms-settings:about", L"About", L"О системе", L"about system info version computer name specs rename pc о компьютере версия имя компьютера характеристики"},
        {L"ms-settings:activation", L"Activation", L"Активация", L"activation licence license product key активация лицензия ключ"},
        {L"ms-settings:developers", L"For developers", L"Для разработчиков", L"developer mode developers режим разработчика разработка"},
        {L"ms-settings:gaming-gamemode", L"Game Mode", L"Игровой режим", L"game mode gaming games игровой режим игры"},
        {L"ms-settings:gaming-gamebar", L"Game bar", L"Игровая панель", L"game bar xbox overlay игровая панель запись игры"},
        {L"ms-settings:clipboard", L"Clipboard", L"Буфер обмена", L"clipboard copy paste history буфер обмена копирование история"},
        {L"ms-settings:multitasking", L"Multitasking", L"Многозадачность", L"multitasking snap windows desktops alt tab многозадачность привязка окон рабочие столы"},
        {L"ms-settings:remotedesktop", L"Remote Desktop", L"Удалённый рабочий стол", L"remote desktop rdp удалённый доступ рабочий стол"},
        {L"ms-settings:usb", L"USB", L"USB", L"usb ports devices юсб порты"},
    };
    count = sizeof(table) / sizeof(table[0]);
    return table;
}
} // namespace winsettings
