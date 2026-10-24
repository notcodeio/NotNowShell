# Panel customisation — batch 2 (24.10.2026)

Текущее поведение в `codex/batch2-2026-10-24`, ещё не перенесено в рабочую программу:

- Правой кнопкой → «Редактировать панель» (Direct2D). Перетаскивания, сброс и размер меняют черновик. «Готово» сохраняет порядок и высоту одной транзакцией. «Отмена» возвращает состояние на входе без записи INI. Undo: до 20 шагов, включая порядок окон и сброс.
- Capture loss, смена конфигурации/мониторов, уничтожение и остановка отменяют сеанс. Обычное отпускание мыши оставляет черновик.
- Tab/Shift+Tab выбирают блок; стрелки вдоль панели переставляют; Ctrl+Z отменяет шаг; Enter сохраняет; Esc отменяет. Только редактор временно активирует свою панель, без глобального hook. После выхода фокус возвращается лишь пока он ещё у панели. Анимаций редактора нет.
- При тесноте: сжатие задач, затем пространств до 24 dp, затем логотипа. Подтверждённое владельцем дополнение: оставшиеся задачи и блоки в «Ещё». Трей сохраняет открытие приложения и контекстное меню. Done/Cancel/Reset внутри при 320 dp; пригодная прежняя геометрия неизменна.
- Форма панели (длина, место, скругление, скрытые части; коммиты 600aac2, 5fb0124) тоже часть черновика: меняется через правый клик в режиме редактирования, откатывается Отменой и Undo, пишется по Готово только то, что изменено. Скрытые части не занимают места ни в обычной, ни в сжатой раскладке.
- Ошибка записи: «Не удалось сохранить» рядом с панелью на 5 с, запись в журнал. Черновик остаётся, можно повторить «Готово» или отменить. Другие модули обновляются после успешного сохранения.

Проверки: `tests/batch2_layout.cpp`, `batch2_edit.cpp`, `batch2_save.cpp`; снимки собственного fixture в `docs/codex-batch2-shots/`. Остаются одобрение владельца, физическая клавиатура, смешанный DPI и живой takeover трея. Перетаскивание края и новые анимации отложены.

## История до партии 2 (поведение записи и редактора ниже устарело)

Goal: the owner shapes the panel: its size, and the order of what sits on it.

## Stage 1 — size (done, uncommitted)
`[appearance] panelHeight` (28..90, Settings) already existed but only added empty space: cells stayed 30 dp, icons 20 dp.
Now `panel::pillSize` (panel_layout.hpp) grows the cells with the bar (thickness - 12 dp, never below 30 dp), and task icons are 2/3 of the cell (panel.cpp).
Up to the default 42 dp bar nothing changes. Unit checks in tests/unit.cpp. Not yet scaled: the wordmark, workspace digits, clock text, tray (tray.cpp) and the GDI fallback icons (20 px).

## Stage 2 — reorder window icons by dragging (code done 24.10.2026, compiled, not yet seen live)
Done as: mouse capture on the pressed icon, 5 dp threshold, the icon swaps places with the nearest neighbour while the pointer moves (no glide yet), a drop does not activate the window. The default order (EnumWindows, changes with focus) stays until the first drag; after it the order is fixed and new windows go to the end.
Task order today = EnumWindows order. Plan: per-panel list of HWNDs in the user's order (new windows appended), drag in WM_MOUSEMOVE/WM_LBUTTONUP (panel.cpp) with a drag threshold so a plain click still activates; the icon follows the pointer, neighbours glide (motion tokens, reduced motion respected). Order lives in memory only (windows are transient).

## Stage 3 — DONE in code 24.10.2026, seen live except the tray block
Right click on the bar -> "Edit panel". In edit mode every part (logo, workspaces, window icons, tiling badge, tray, clock) has a frame and is dragged by the pointer; window icons still reorder inside their area; a "Done" button ends it. Right click in edit mode: Done / Default order / Bigger panel / Smaller panel (height +-6, 28..90, written to `[appearance] panelHeight` and reloaded). Order = `[appearance] panelOrder=logo,spaces,tasks,mode,tray,clock` (key deleted when default). Geometry: one `panel::compute` for both directions (panel_layout.hpp), pure and unit-tested for all 720 orders. The tray window is hidden in edit mode (the bar draws a labelled frame) and follows its slot afterwards: the panel publishes the slot in the window property `Shellarchy.TrayAt`, tray.cpp `position()` reads it. Not done: glide animation, dragging the panel edge, GDI fallback has no edit frames. Live tray placement not seen (tray module is a takeover of the taskbar; covered by the integration suite only).

(original plan text)
## Stage 3 — reorder the other blocks (logo, workspaces, tasks, mode, tray, clock)
Edit mode ("Edit panel" in the panel menu): blocks can be dragged, order saved to `[appearance] panelOrder=` (INI via writeConfigValue), "Reset" button. Needs `panel::compute` to take an order, and the tray window (tray.cpp, separate DLL laid over the bar) to follow its slot instead of the fixed spot (`trayInset*`). Largest part; owner decides which blocks are fixed.

## Stage 4 (optional) — drag the panel edge to resize
Writes `panelHeight`; must go through ConfigTransaction and re-place the work area (windows.cpp, tray.cpp read the same value on EV_CONFIG).
