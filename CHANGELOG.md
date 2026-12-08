# Список изменений

## [1.4.0](https://github.com/notcodeio/NotNowShell/compare/v1.3.0...v1.4.0) (2026-12-08)

### Новое

* открытый релиз 0.0.1 под MIT, донаты и один GitHub Release ([057d805](https://github.com/notcodeio/NotNowShell/commit/057d805adefe758c7ce25d8c5da91322f7f32da2))
* отмечает на панели окна от администратора и фиксирует ограничения Store для прав доступа ([d04c782](https://github.com/notcodeio/NotNowShell/commit/d04c782c8d0797c277c14a1b37bb3aab2defe0ac))

### Исправления

* вызывает запасной переключатель фокуса только после прямого клика в последнюю очередь ([3868497](https://github.com/notcodeio/NotNowShell/commit/3868497d7818efef51831c5fef24ddd6e48f16d5))
* добавляет однократное логирование отказов скрытия окон и стартовую проверку на служебном окне ([496d9db](https://github.com/notcodeio/NotNowShell/commit/496d9dbf1af7b1cb051e1440dc5ce72877aa1a4a))
* исправляет расчёт минимальных размеров, перенос окон и тему панели между мониторами с разным масштабом ([3157911](https://github.com/notcodeio/NotNowShell/commit/31579119d1d582e45db13e20d6e6c19d92b2e91a))
* обновляет кадры DirectComposition без повторного изменения размера после снятия cloaking ([c452b34](https://github.com/notcodeio/NotNowShell/commit/c452b34ed958f3245d61081df67a4b256506b7c6))
* переводит синхронизацию рабочей области на событийную схему и проверяет возврат состояния панели задач ([99dd6f5](https://github.com/notcodeio/NotNowShell/commit/99dd6f5aef3699489821bbddf11af2315685f556))
* переносит изменение региона чужих окон с UI-потока в фоновую проверку ([ee444af](https://github.com/notcodeio/NotNowShell/commit/ee444af6bfaf2a4bd708a3137d2fb2e5691cf54b))
* считает полноэкранные всплывающие окна с флагом заголовка безрамочными при скрытии панели ([f4e817c](https://github.com/notcodeio/NotNowShell/commit/f4e817c016905105ae502201c12a96bd5ec651d6))
* убирает жёсткую паузу при скольжении окон в пользу проверки готовности и плавного исчезновения ([798cd57](https://github.com/notcodeio/NotNowShell/commit/798cd57f8eeef55a3a9430c5cfc182adf7702d50))
* улучшает порядок аварийного восстановления окон и добавляет тесты снятия процесса на этапах ([e9ce848](https://github.com/notcodeio/NotNowShell/commit/e9ce84885183a2c71b648aa97162683826bcd84b))

### Скорость

* снижает нагрузку панели, трея и опроса игры при работе на двух мониторах ([5132587](https://github.com/notcodeio/NotNowShell/commit/51325872d4b69ba6b19f145f3bf29b71c6dc6d36))

## [0.0.1](https://github.com/notcodeio/NotNowShell/releases/tag/v0.0.1) (2026-12-08)

### Новое

* первый открытый релиз на GitHub (лицензия MIT): portable ZIP и установщик Windows
* снимки экрана, собственный Win+Tab / Alt+Tab и быстрый просмотр файла убраны; Snap и системные переключатели задач как у Windows
* донаты: кнопка «Поддержать» в настройках и [FUNDING.yml](.github/FUNDING.yml)

## [1.3.0](https://github.com/notcodemikenovum/NotNowShell/compare/v1.2.0...v1.3.0) (2026-12-02)

### Новое

* включена нативная подсветка активного окна Windows 11 по умолчанию и настройка режима рамки ([d92389a](https://github.com/notcodemikenovum/NotNowShell/commit/d92389a9e1ab5c75890ad7a59a28c35fcc7862c9))
* добавлен угловой 2D-ресайз, перетаскивание окон через Mod и мышь, сжатие отступов при переполнении ([449e239](https://github.com/notcodemikenovum/NotNowShell/commit/449e23978cb16895ffbf23502e1c484e5e441829))
* переведено переключение рабочих столов и парковка вкладок на DWM Cloak с реакцией по одному монитору ([434e0ca](https://github.com/notcodemikenovum/NotNowShell/commit/434e0cadd3ae7e7ee1eb109913a9644ce91b51ba))
* скрытие соседних окон плашками при перетаскивании границ и уточнение итогового размера ([de3cc0f](https://github.com/notcodemikenovum/NotNowShell/commit/de3cc0f2f51517c515ab539cbdd6a2b5442b2d88))
* ускорено скрытие окон через кэш оболочки и добавлено снятие маскировок при восстановлении ([1882396](https://github.com/notcodemikenovum/NotNowShell/commit/1882396209993fd843148d90f96304b94d464208))

### Исправления

* доработаны очистка повышенного автозапуска, отображение правил по мониторам, конфигурация по умолчанию и локализация ([7cdf5b4](https://github.com/notcodemikenovum/NotNowShell/commit/7cdf5b4e54ddd1f398c6d8134cb3e7ee19efbeb2))
* исправлено зависание цветной рамки на месте, где окно было до переезда в плитку ([ce848d8](https://github.com/notcodemikenovum/NotNowShell/commit/ce848d80f351393ad014d3456d9d24e554572693))
* сохранена доля главного окна при переносе окна на другой монитор ([ab64370](https://github.com/notcodemikenovum/NotNowShell/commit/ab64370ab688afca0198e2fc1252bcc9b9b0c3e3))
* устранено растягивание окон при появлении и перекладке, сглажено изменение размера окна в фокусе ([4854af9](https://github.com/notcodemikenovum/NotNowShell/commit/4854af925d05f81fb663ffa01704a952b181d814))

## [1.2.0](https://github.com/notcodemikenovum/NotNowShell/compare/v1.1.0...v1.2.0) (2026-11-27)

### Новое

* лупа стала отдельной частью панели и по умолчанию стоит сразу после ника ([3184d99](https://github.com/notcodemikenovum/NotNowShell/commit/3184d99920799b4b53c3d60eb9ee94e217667ccf))

## [1.1.0](https://github.com/notcodemikenovum/NotNowShell/compare/v1.0.2...v1.1.0) (2026-11-27)

### Новое

* кнопка NotNow на панели заменена на иконку лупы ([#13](https://github.com/notcodemikenovum/NotNowShell/issues/13)) ([97a502e](https://github.com/notcodemikenovum/NotNowShell/commit/97a502e1eb2cca1781a83f82492e207a38f71292))

## [1.0.2](https://github.com/notcodemikenovum/NotNowShell/compare/v1.0.1...v1.0.2) (2026-11-26)

### Исправления

* убраны кнопки «Готово», «Отмена» и сброс с панели при открытых настройках ([#9](https://github.com/notcodemikenovum/NotNowShell/issues/9)) ([dd56005](https://github.com/notcodemikenovum/NotNowShell/commit/dd560058a232d6fdbb0878521fbff981d61a91e5))

## [1.0.1](https://github.com/notcodemikenovum/NotNowShell/compare/v1.0.0...v1.0.1) (2026-11-26)

### Исправления

* исправлено закрытие контекстного меню при нажатии на раскрывающийся пункт ([#3](https://github.com/notcodemikenovum/NotNowShell/issues/3)) ([d8bb596](https://github.com/notcodemikenovum/NotNowShell/commit/d8bb59670f9f34fd31bd2835508a063bcaf117ac))
