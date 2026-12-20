### What's New
- **Single-Pass D3D11 HLSL SDF Border:** Seamless conic perimeter-chasing gradients (`border_style = conic | linear`), true Gaussian/exponential outer neon bloom with subtle breathing (`glow_breathe`), crisp 1px glass inner rim (`inner_rim`), and traveling specular shimmer.
- **Hyprland Micro-FX:** Motion comet trail on glides/swaps (`border_trail`), open/close wireframe bursts (`window_burst`), drag-to-swap drop-zone preview (`drop_preview`), and a glowing split-ratio divider + pill on `Alt+[` / `Alt+]` (`split_hud`).
- **Depth, Themes & Polish:** Spotlight dim cutout (`dim_inactive`), scratchpad dim backdrop (`dim_scratchpad`), subtle inactive borders (`inactive_borders`), distinct floating/scratchpad accents, Win11 native DWM border tinting (`dwm_border_sync`), DirectWrite workspace switcher pill HUD with `1–9` digits and active window titles, and 6 built-in `theme` presets (`peach-neon`, `catppuccin`, `tokyo`, `cyberpunk`, `nord`, `mono`).

### Fixes & Performance Improvements
- **Orphaned Tooltip Fix:** Hides lingering `MicrosoftWindowsTooltip` / `tooltips_class32` windows belonging to a process when hiding its window for a workspace or scratchpad switch (e.g., Spotify scratchpad Minimize tooltip).
- **Single-Pass Shader & Caching:** Merged the dim cutout veil and up to 8 inactive borders into the single HLSL shader pass, lowered DXGI compositor frame latency to 1, and cached window geometry, fullscreen checks, DWM frame padding during animations, and DWM border updates on focus changes.
