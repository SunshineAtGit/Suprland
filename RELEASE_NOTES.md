### What's New
- **Christmas (XMAS) Theme Preset:** New built-in `xmas` preset (`Crimson → Champagne Gold → Pine Emerald`) available via `theme = xmas` in `suprland.conf` and the system tray **Theme (Live) → Christmas (XMAS)** submenu.
- **Gift-Wrapper Borders & Window Bows:** Animated diagonal Pine Emerald, Candy Crimson, Champagne Gold, and Ivory gift-wrap borders (`xmas_gift_wrap = 1`, auto-enabled by `theme = xmas`) plus a crisp Direct2D satin bow perched on top of every visible window. Top-edge clamping keeps bows unclipped on maximized/monocle windows.
- **Flying Santa Shortcut (`Alt+X` / `suprctl santa`):** Summon Santa, his sleigh, wrapped gifts, sparkling stardust trail, `"Ho! Ho! Ho!"` badge, and 3 reindeer led by Rudolph across your active monitor with zero idle overhead when finished.
- **Landing Page Holiday Update:** Added the `xmas` theme as default with subtle snowfall, matte wrapping-paper preview windows with SVG bows, and an `Alt+C` / `Fly Santa (Alt+C)` shortcut (separate from WM `Alt+X`).

### Fixes
- **Christmas Borders with Inactive Off:** Gift-wrap borders and bows render on all visible windows in the `xmas` theme even when `inactive_borders` is disabled.
