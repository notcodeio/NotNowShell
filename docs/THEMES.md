# Theme packs

A theme pack is a folder of plain files. It changes colours, a few looks of the panel and the windows, and nothing else: a theme never contains code and NotNow Shell never runs anything from it.

## Where packs live
- Shipped with the program: `themes\` next to `NotNow.exe` (source: `config\themes\`).
- Yours: `themes\` next to your `notnow.ini` (`%APPDATA%\NotNow\themes` for the Steam version). Settings > Themes > "Open the themes folder" creates and opens it.
- A pack in your folder replaces a shipped pack with the same folder name.

## A pack
```
themes\
  my-theme\
    theme.ini       the theme (required)
    preview.png     picture for the gallery (optional, at most 2 MB and 4096 px a side, shown at 160x90)
    logo.png        the panel logo named in theme.ini (optional; .png .jpg .bmp, at most 2 MB)
```
A single `name.ini` file in `themes\` (colours only, no folder) also works.

## theme.ini, format 2 (13.11.2026; what the program writes)
The keys are grouped by the part of the screen they change. `format=2` in `[theme]` says so; a file without it is read as format 1 (below), so every older theme keeps working.
```ini
[theme]
format=2
name=Aurora                      ; + name.ru, author, description, description.ru (as in format 1)
version=1.2                      ; the version of the theme itself
tags=dark,glass,round            ; words for the gallery and the Workshop (lower case, at most 12)
license=CC BY 4.0                ; optional, shown in the gallery; none = the Steam Workshop agreement applies
requires=0.9                     ; optional: the oldest NotNow that understands it; older ones show "needs NotNow 0.9 or newer"

[colors]    palette background foreground accent muted danger warning accentFrom=theme|wallpaper ; wallpaper: any palette, the accent takes the wallpaper hue
[fonts]     ui mono panel                    ; panel: the font of the panel and the tray on it (empty = ui)
[surfaces]  popupOpacity settingsOpacity radius=8   ; radius 0-16: corners of cards, buttons, menus and our windows (0 square)
[panel]     position height margin radius opacity length lengthPercent align order hidden zones islands
            titleWidth titleColor logoText logoPos logoIcon logoImage=logo.png clockSeconds clockDate clockColor clock12Hour
            spaces=numbers|dots|pills|labels  spaceLabels=W,C,一   ; how the desktops look on the bar; labels: up to 2 characters each
            clockDateFormat=ddd d MMM          ; the date line of the clock, a Windows date picture (d M y g, 'quoted words'); the clock widens to fit
            background=1B1030 text=FFE3F2      ; the bar's own colours (empty = the theme's); its text still reads at 4.5:1
            border=0-3 borderColor=FF5FA2 shadow=0-100   ; the edge in px (0 = the hairline; colour empty = accent), a soft shadow
[launcher]  width iconShape iconRadius
[windows]   corners inactiveOpacity gap border borderWidth
            borderColor=FF2D95 borderColor2=27C8FF borderAngle=45   ; frame of the window in front: own colour (empty = accent), a gradient, its direction (0 left to right, 90 top to bottom)
[motion]    speed=calm|normal|snappy           ; every animation and the tiling glide (x1.35 / x1 / x0.7); "no animations" stays the user's
```
Every name stands for one key of format 1 (`[panel] height` = `[appearance] panelHeight`, `[windows] border` = `[windows] activeBorder`, `[panel] clockSeconds` = `[clock] seconds`; the full table is `themepack::v2Keys()` in `src/theme_pack.hpp`) and is checked by the same rules. In a format 2 file the format 1 sections (`[appearance]`...) are ignored. The blur key `glass` ([appearance] / [surfaces]) is gone since 18.11.2026: a pack that still names it is applied without it.

`logoImage` names a picture inside the pack: applying sets `panelLogoIcon=1` and `panelLogoImage=<that file>`, and the panel shows it instead of the diamond. The user's own `panel-logo.png` is never overwritten: picking or removing a picture in Edit panel drops the theme's logo again.

## Locks: what a theme leaves alone
Under the theme list in Settings > Appearance: "Themes keep my panel", "Themes keep my fonts" (`[appearance] themeKeepPanel`, `themeKeepFont`; the user's own settings, never keys of a pack). With one on, applying a theme, "Default look" and "Go back" skip those keys: every `panel...` key and the clock, `font` and `monoFont`. A theme still shows "✓ applied" when everything it is allowed to change matches.

## theme.ini, format 1
```ini
[theme]
name=My theme
name.ru=Моя тема                 ; optional, shown when the interface is Russian
author=You
description=One short line
description.ru=Одна короткая строка

[appearance]
background=181B24                ; six hex digits RGB
foreground=C6D0F5
accent=8CAAEE
muted=8B91AD
palette=custom                   ; optional: custom | light | material | clarity | aether (colours without a palette mean custom)
font=Segoe UI
panelOpacity=88                  ; 40-100
popupOpacity=98                  ; 80-100
panelHeight=42                   ; 28-90
panelMargin=8                    ; 0-24
panelRadius=8                    ; 0-32
panelOrder=logo,spaces,tasks,mode,tray,clock ; the order of the parts of the panel (any order of these six names, each once); set by Edit panel (right click on the panel). A theme that does not name it leaves the user's order alone
panelPosition=top                ; top | bottom | left | right
danger=EB5C5C                    ; the red of power buttons, errors and a low battery
warning=FAC24D                   ; the amber of safe mode
monoFont=Cascadia Mono           ; the code font (empty = automatic); an installed font name
panelIslands=1                   ; 0 | 1: the bar is drawn as separate floating plates
panelLogoText=ARC                ; the word beside the logo (at most 14 characters; empty = only the diamond)
panelLogoPos=0                   ; 0-100: where the logo sits in its field (0 left .. 100 right)
settingsOpacity=100              ; 85-100: the Settings window

[clock]
seconds=0                        ; 0 | 1
date=1                           ; 0 | 1
color=0                          ; 0 text colour | 1 accent | 2 muted

[launcher]
width=560                        ; 420-900
iconShape=original               ; original | round | square | custom
iconRadius=25                    ; 0-50 (% of the icon, custom only)

[windows]
corners=round                    ; system | round | small | square: corners of the windows
inactiveOpacity=92               ; 50-100: windows not in front let the wallpaper through (100 = solid)
gap=12                           ; 0-100: space between tiled windows
activeBorder=1                   ; 0 | 1: the frame around the window in front (in the accent colour)
borderWidth=2                    ; 1-4

```
Readability: whatever the colours in a pack, text stays readable. When a theme is loaded, `foreground`, `muted`, `accent`, `danger` and `warning` are moved to at least 4.5:1 against `background` (the WCAG AA level for normal text), and secondary text drawn at 72 % of the text colour is made stronger if it would fall below that. Only the lightness changes; the hue and saturation of every colour stay, so a pack keeps its look. A muted grey that is meant to be barely visible will therefore come out a little lighter (on a dark background) or darker (on a light one) than written.

A look (the `look-*` packs that ship) is a pack that sets colours, the panel and the windows together.

What a theme never changes (owner, 12.11.2026): the text size and row density (`textScale`, `density`: the user's comfort, not a style; a pack that names them is applied without them), and the tray widgets the user pulled out onto the panel (`w-sound`, `w-quick`... in `panelOrder`). A pack's `panelOrder` is read without widgets and its `panelZones` without their letters (only the first seven: logo, spaces, tasks, mode, tray, clock, title). On applying, each widget of the user keeps its place next to the part it stood beside (before the part it preceded when the theme lacks the one it followed, else before the tray) and takes that part's zone; a theme still counts as the current one when only the widgets differ. "Create your own theme" does not write widgets either. Code: `themepack::forCurrent`, `mergePanelOrder`, `mergePanelZones`.
Every key is optional. Only the keys above are read, each one is checked by the same rules as the Settings window; a value that does not pass makes the pack show "Cannot be applied" in the gallery and nothing from it is written. Text may be UTF-8 (with or without BOM), UTF-16 with BOM, or the ANSI code page; the file may be at most 64 KB. Lines starting with `;` or `#` are comments.

## What applying does
Settings > Themes: Enter or a click on a pack writes its keys into your `notnow.ini` (colours without a palette also set `palette=custom`) and the shell reloads at once. A theme only touches the keys it names, so a colours-only theme keeps your panel size and position. "Go back to the look before the themes" restores the values the keys had when you opened the page; "Default look" sets every key a theme can touch back to the program default (including no wallpaper).

## Dark or light Windows with the theme
Settings > Appearance, right under the themes: "Change the Windows mode too (dark / light)" (`[appearance] themeWindowsMode`, off by default). It is the user's own setting and is **not** a key of a pack: a downloaded theme can never change Windows by itself, and "Default look" does not touch it. With it on, applying a theme sets `AppsUseLightTheme` and `SystemUsesLightTheme` (HKCU `...\Themes\Personalize`) and broadcasts `WM_SETTINGCHANGE "ImmersiveColorSet"` from a worker thread, so Explorer and programs repaint without a restart. Which mode: `palette=light` light, `palette=aether` dark, own colours by the lightness of `background`; `material` and `clarity` follow Windows and leave it alone, a theme with no colours (panel only) leaves it alone too.
The mode Windows had is remembered the first time (when the switch is turned on, or at the first change) in `[appearance] windowsModeBefore` (`apps,system`, -1 = the value was missing). "Go back to the look before the themes" and, in "Give Windows back", the row "Give Windows its dark/light mode back" (and "Give everything back and exit") return it and forget it. Code: `src/windows_mode.hpp`; tests in `tests/skin.cpp` write only a test branch (`NOTNOW_FAKE_PERSONALIZE=<subkey of HKCU>`; with it set nothing is broadcast).

## Preview pictures for the shipped themes
`dev\build-theme-previews.ps1` draws `preview.png` (a small mock desktop in the pack's colours) for every pack in `config\themes`.

## Code
`src/theme_pack.hpp` (scan, parse, validate), `src/theme_preview.hpp` (thumbnails), the Themes page in `src/ui_settings_page.hpp`; tests: `tests/theme_pack_tests.hpp` (format and refusals) and the Themes block of `tests/settings_accessibility.hpp` (apply, undo, broken pack). A theme built from a picture: `src/palette_gen.hpp` (the colours) and `src/wallpaper_theme.hpp` (the file and the wallpaper watch); tests in `tests/palette_gen_tests.hpp`, run with the skin checks.

## Making a theme in the program
Settings > Themes > "Create your own theme from the current look…" opens the editor: a small picture of a desktop at the top follows the colours below it, which are the Appearance fields themselves (so the whole shell restyles while you edit). Fill in a name (author and description are optional), and press "Save as a theme pack". The pack goes to your themes folder (`<name>\theme.ini` and `preview.png`, drawn by the program), and appears in the list at once. Only what makes the look different is written: the four colours (palette=custom) or the name of the built-in palette, plus every other theme key that is not at its default, written in format 2 (text size and density never; the editor no longer lists them). With the logo picture on, the picture the panel shows is copied into the pack as `logo.<ext>`. With a panel background picture set (`[panel] wallpaper=desktop|<file>`, `[panel] wallpaperDim=0-90`), either `desktop` or a pack-local `panel-wallpaper.<ext>` image is saved alongside the theme. The order of the panel parts (`panelOrder`, without the tray widgets) goes in too when it is not the default. If a pack of the same name is already in your folder, Save does not write anything and shows two rows: "replace it" (the old folder is deleted first) or "keep both" (the new pack gets `-2`, `-3`...). Copy the folder to share it (or, later, upload it to the Steam Workshop).

## The shape of the panel (keys a theme may carry)
`panelLength=full|content|percent` (with `panelLengthPercent=30-100`) makes the bar as long as the edge, as long as its parts need, or a share of the edge; `panelAlign=start|center|end` says where a shorter bar sits; `panelHidden=` lists the parts that are not shown (`logo,spaces,tasks,mode,tray,clock`); `panelRadius` goes up to 100 (above half the bar thickness the ends are fully round). The band along the edge stays reserved for the panel as before, so windows never go under the empty sides. Edit mode (right click on the panel > Edit panel) has the same controls in its right-click menu.
`panelZones=` (seven letters `l`, `c` or `r`, one per part in the order logo, spaces, tasks, mode, tray, clock, title) puts each part in the left, middle or right zone of the bar. The left zone starts at the start of the bar, the right one ends at its end, the middle one sits in the middle; the window strip fills the space between its zone and the next. Absent = the classic single run. The part `title` (name of the window in front) is only on the bar when `panelOrder` lists it.

NotNow Shell has no wallpapers of its own since 20.11.2026: a `[wallpapers]` / `[wallpaper]` section in a pack is ignored (old packs still load their colours).

## A theme from a picture
Any picture can become a theme. The picture is reduced to a handful of colours (a median cut in OKLab, the same family of quantiser pywal and wallust use) and those colours are placed on the background, the text, the accent, the muted text, danger, warning and the frame of the window in front. Text is then moved in lightness until it clears the same bar as every other theme: 7:1 for the main text, 4.5:1 for accent, muted, danger and warning (WCAG AA for normal text). The hue stays, so the theme still looks like the picture. A grey picture gets a calm blue accent. The panel, the launcher and the notifications use these colours; the panel's own colours are cleared so the bar follows, unless "Themes keep my panel" is on. The coloured frame is turned on.

Light or dark follows the picture: a bright picture (average luminance at least a half) becomes a light theme, anything darker becomes a dark theme. Settings > Appearance > "Light or dark variant" can force one or the other (`[appearance] wallpaperThemeScheme` = `auto`, `dark` or `light`).

Where to start it, on the theme list:
- "Make a theme from the wallpaper" reads the picture Windows (or Wallpaper Engine) is showing.
- "Make a theme from a picture…" reads a file you pick. Following the desktop is switched off, so the next wallpaper does not replace it.

The result is an ordinary pack, `from-wallpaper` in your themes folder (`theme.ini`, and a preview when the settings window can draw one). It shows in the list. Open it, or "Create your own theme from the current look…", to keep a copy and change it. While "Follow the wallpaper" is on (`[appearance] wallpaperTheme=1`, on the Appearance page), a new wallpaper rebuilds this pack and applies it. The check is cheap: the same path, write time and size the wallpaper hue already watches, and the picture is decoded only when that changes. Applying a different theme, "Default look" or "Go back" turns following off, so that choice stays. These two settings are yours, not keys of a pack.
