<div align="center">

<img src="assets/banner.png" alt="sꓵprland logo" width="460" />

**A modern, Hyprland-inspired tiling window manager for Windows — built for speed, simplicity, and visual polish.**

*Trade manual window dragging for fluid keyboard-driven workflows, single-pass HLSL shader borders, and smooth workspace animations without leaving Windows.*

<p>
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-0078D6?style=for-the-badge&logo=windows11&logoColor=white" alt="Windows 10/11 x64" />
  <img src="https://img.shields.io/badge/C%2B%2B-20-7C3AED?style=for-the-badge&logo=cplusplus&logoColor=white" alt="C++20" />
  <img src="https://img.shields.io/badge/Renderer-D3D11%20HLSL%20%2B%20DComp-D946EF?style=for-the-badge" alt="D3D11 HLSL + DirectComposition" />
  <a href="https://github.com/SunshineAtGit/Suprland/releases/latest">
    <img src="https://img.shields.io/github/v/release/SunshineAtGit/Suprland?style=for-the-badge&color=FF7E5F&label=Release" alt="Latest Release" />
  </a>
  <a href="https://discord.gg/8M2EdkvbPY">
    <img src="https://img.shields.io/badge/Discord-Join%20Community-5865F2?style=for-the-badge&logo=discord&logoColor=white" alt="Discord" />
  </a>
  <a href="https://instagram.com/supr.land">
    <img src="https://img.shields.io/badge/Instagram-%40supr.land-E4405F?style=for-the-badge&logo=instagram&logoColor=white" alt="Instagram @supr.land" />
  </a>
</p>

<p>
  <a href="#-why-sꓵprland">Why sꓵprland</a> •
  <a href="#-features">Features</a> •
  <a href="#-installation">Install</a> •
  <a href="#-themes">Themes</a> •
  <a href="#%EF%B8%8F-default-keybinds">Keybinds</a> •
  <a href="#-configuration">Configuration</a> •
  <a href="#-suprctl-cli">suprctl CLI</a> •
  <a href="#%EF%B8%8F-building-from-source">Build</a>
</p>

</div>

---

<!-- Drop a 10–15s GIF or screenshot of your desktop into assets/preview.gif and uncomment below -->
<!--
<div align="center">
  <img src="assets/preview.gif" alt="sꓵprland Desktop Showcase" width="90%" />
</div>
-->

## ⚡ Why sꓵprland?

| | **sꓵprland** | **GlazeWM** | **Komorebi** |
| :--- | :--- | :--- | :--- |
| **Stack** | Single-file C++20 (Win32) | Rust | Rust |
| **Installer Size** | **~1.2 MB** (zero runtime deps) | Larger installer | Larger + config tooling |
| **Active Borders** | **Single-pass HLSL SDF** conic chase + Gaussian bloom + inner rim | Solid / native frame | Separate border helper |
| **Built-In Micro-FX** | Trails, open/close bursts, drop-zone preview, split-ratio HUD, dim veil | Minimal | Minimal |
| **Workspace Pill HUD** | Built-in frosted DirectWrite OSD with window titles | Via Zebar | Via YASB / bar |
| **Zebar & YASB Integration** | Built-in WebSocket IPC (`ws://127.0.0.1:6123`) + drop-in `yasb/` widget | Native | Supported |
| **Config Format** | Simple Hyprland-style `suprland.conf` (`Alt+R` live reload) | YAML | JSON / YAML |

---

## ✨ Features

| Capability | What **sꓵprland** Brings to Windows |
| :--- | :--- |
| **Dwindle BSP Tiling** | Automatic recursive window splits with configurable inner/outer gaps and bar margins. |
| **GPU-Composited Borders & Eyecandy** | Single-pass **D3D11 HLSL SDF** border with seamless conic perimeter-chasing gradients, true Gaussian/exponential outer bloom, glass inner rim, motion comet trails, open/close bursts, drag drop-zone previews, split-ratio glowing divider HUD, spotlight/scratchpad dim veils, subtle inactive borders, Win11 DWM border tinting, and a DirectWrite workspace switcher pill HUD (with D2D/WARP fallback & device-lost recovery). |
| **Hyprland Workspace Slides** | 9 workspaces with crash-recoverable window hiding (`SW_HIDE` + `hidden_windows.txt`) and 4 transition styles: `slide`, `slidefade`, `slidevert`, and `fade` with custom cubic-Bezier curves. |
| **Zero-Reflow Performance** | Position-only `SWP_NOSIZE` gliding, cached D2D brushes, dynamic WinEvent hooking, off-thread spawning, and idle sleep when animations/rotation/shimmer are off. |
| **Window Rules & Scratchpads** | Match windows by `proc:`, `class:`, or `title:` (regex supported) to auto-float, resize, route to a workspace, or send to the scratchpad overlay. |
| **Multi-Monitor (Hyprland Shared 1–9 Pool)** | Per-monitor `GpuOverlay` swapchains with mixed-DPI support, spatial left-to-right ordering, hotplug migration on disconnect, drag-to-monitor, and `focusmonitor` / `movetomonitor` binds. |
| **Monocle, Pause & System Tray** | Toggle monocle maximize (`Alt+M`), pause/resume tiling (`Alt+P`), and control sꓵprland from a native Win32 tray icon (live theme switcher, open/reload config, recover hidden windows, exit). |
| **Authenticated WebSocket IPC** | Native RFC 6455 server on `ws://127.0.0.1:6123` with session token auth (`ipc.token`) and Origin checks for **`suprctl`** CLI, **Zebar**, and drop-in **YASB** widgets (`yasb/`). |
| **Self-Contained Setup** | Statically linked installer (`Suprland-Setup.exe`) with zero MSVC runtime dependencies, Start Menu shortcuts, PATH integration, silent boot autostart, and a clean Windows uninstaller. |

---

## 🚀 Installation

### Option 1: One-Click Installer (Recommended)

1. Download **`Suprland-Setup.exe`** from the [**Latest Release**](https://github.com/SunshineAtGit/Suprland/releases/latest).
2. Run **`Suprland-Setup.exe`** — it installs cleanly into `%LOCALAPPDATA%\Suprland` (no administrator prompt required), adds `suprctl` to your `PATH`, creates Start Menu shortcuts, and optionally enables silent Windows boot autostart.
3. Open a new terminal and run `suprctl status` to verify everything is connected.

> [!NOTE]
> **No Visual Studio or VC++ Redistributable required** — all release binaries are statically linked and built publicly via GitHub Actions CI.
> Because `Suprland-Setup.exe` is an unsigned indie build that registers a `WH_KEYBOARD_LL` hotkey hook, Windows SmartScreen may show a prompt on first launch; click **More info → Run anyway**. See [SECURITY.md](SECURITY.md) for details.

### Option 2: Autostart & Silent Flags

If you run `suprland.exe` manually:

```powershell
suprland.exe --silent              # Run in the background with no console window
suprland.exe --install-autostart   # Register silent startup on Windows login
suprland.exe --remove-autostart    # Remove startup registration
suprland.exe --recover             # Restore any windows left hidden after a crash/force-kill
```

`Suprland-Setup.exe` also supports `--silent`, `--uninstall`, and `--uninstall --silent`.

---

## ⌨️ Default Keybinds

| Shortcut | Action |
| :--- | :--- |
| `Alt + Enter` | Launch terminal (`wt.exe` by default) |
| `Alt + H / J / K / L` *(or Arrow keys)* | Move focus left / down / up / right |
| `Alt + Shift + H / J / K / L` *(or Arrow keys)* | Swap focused tile left / down / up / right |
| `Alt + [` / `Alt + ]` | Shrink / grow active split ratio |
| `Alt + 1..9` | Switch to workspace `1`–`9` |
| `Alt + Shift + 1..9` | Move focused window to workspace `1`–`9` & follow |
| `Alt + F` | Toggle floating mode on focused window |
| `Alt + M` | Toggle monocle maximize on active workspace |
| `Alt + P` | Pause / resume tiling |
| `Alt + ,` / `Alt + .` | Focus previous / next monitor |
| `Alt + Shift + ,` / `Alt + Shift + .` | Move focused window to previous / next monitor |
| `Alt + S` | Send / remove focused window to/from scratchpad |
| `Alt + Shift + S` *(or `` Alt + ` ``)* | Toggle scratchpad overlay |
| `Alt + Q` | Close focused window |
| `Alt + R` | Live reload `suprland.conf` |
| `Alt + Shift + E` | Restore all hidden windows & cleanly exit **sꓵprland** |

---

## 🎨 Themes

Pick a built-in preset in `suprland.conf` (and press **`Alt + R`** to reload live):

```ini
theme = peach-neon     # Default — matches the sꓵprland logo
theme = catppuccin     # Pastel mocha
theme = tokyo          # Tokyo Night
theme = cyberpunk      # Teal / pink / neon yellow
theme = nord           # Cool arctic tones
theme = mono           # Minimal monochrome
```

Any explicit `col_active_*`, `col_float_*`, `col_scratchpad_*`, or `col_inactive` lines placed **below** `theme = ...` override the preset.

---

## ⚙️ Configuration

Edit **`suprland.conf`** (located in `%LOCALAPPDATA%\Suprland\suprland.conf` or next to `suprland.exe`) and press **`Alt + R`** (or run `suprctl reload`) to apply changes live:

```ini
# Variables (usable in binds below)
$mod = ALT
$terminal = wt.exe

# Layout & Gaps
gaps_in = 8
gaps_out = 14
bar_top = 0
bar_bottom = 0

# GPU Active Border & Eyecandy
theme = peach-neon           # peach-neon | catppuccin | tokyo | cyberpunk | nord | mono
border_style = conic         # conic (HLSL SDF perimeter chase) | linear
border_size = 3.0
border_radius = 11.0
col_active_1 = FF7E5F        # Peach (overrides theme preset if set below it)
col_active_2 = D946EF        # Magenta
col_active_3 = 7C3AED        # Violet (set to "none" for 2-color gradient)
gradient_speed = 1.6         # Set to 0 with border_shimmer = 0 and glow_breathe = 0 for idle sleep

glow_size = 18.0
glow_intensity = 0.55
glow_breathe = 1
inner_rim = 0.22
border_glide_ms = 170
border_shimmer = 1
border_trail = 1
inactive_borders = 1
border_inactive_size = 1.25
col_inactive = 5B6478
dim_inactive = 0.08
dim_scratchpad = 0.38
window_burst = 1
drop_preview = 1
split_hud = 1
focus_pulse = 1
ws_hud = 1
ws_sweep = 1

# Windows 11 DWM Visuals
dwm_round_corners = 2        # 0=default, 1=square, 2=round, 3=round-small
dwm_border_sync = 1          # Tint Win11 native DWM frame border
dwm_backdrop = none          # none | mica | acrylic | tabbed

# Opacity & Translucent Move
active_opacity = 1.0
inactive_opacity = 1.0
move_opacity = 0.72
move_opacity_on_anim = 1

# Window & Workspace Animations
anim_ms = 230
bezier = 0.05, 0.9, 0.1, 1.05
animate_windows = 1

ws_anim = slide              # slide | slidefade | slidevert | fade | none
ws_anim_ms = 260
ws_bezier = 0.05, 0.9, 0.1, 1.05

# Default Terminal
terminal = wt.exe

# Window Rules (supports proc:, class:, title: with regex or substring)
windowrule = float, title:Calculator
windowrule = size 960 620, proc:WindowsTerminal.exe   # Applied when floating
windowrule = workspace 2, proc:discord.exe
windowrule = scratchpad, proc:Spotify.exe

# Custom Keybinds (bind = MODS, KEY, ACTION[, ARGS])
# Remove all bind lines to fall back to built-in defaults
bind = $mod, ENTER, exec, $terminal
bind = $mod, Q, killactive
bind = $mod, R, reload
bind = $mod+SHIFT, E, exit
```

---

## 💻 `suprctl` CLI

Control **sꓵprland** from any terminal, launcher, or script over its local WebSocket IPC (`127.0.0.1:6123`). Hyprland-style `dispatch` syntax is also supported.

```powershell
suprctl status                     # Dump active workspace, populated workspaces & window title as JSON
suprctl workspace 2                # Switch to workspace 2
suprctl dispatch movetoworkspace 3 # Move active window to workspace 3 & follow
suprctl focus r                    # Focus neighbor (l | r | u | d)
suprctl swap l                     # Swap with neighbor (l | r | u | d)
suprctl splitratio -0.1            # Adjust split ratio (-0.1 shrinks, 0.1 grows)
suprctl togglefloating             # Toggle floating on active window
suprctl togglemonocle              # Toggle monocle maximize on active workspace
suprctl togglepause                # Pause / resume tiling
suprctl focusmonitor next          # Focus monitor (l | r | u | d | next | prev)
suprctl movetomonitor next         # Move active window to another monitor
suprctl movetospecial              # Send/pull active window to/from scratchpad
suprctl togglespecial              # Show/hide scratchpad overlay
suprctl exec notepad.exe           # Launch an application
suprctl reload                     # Reload suprland.conf live
suprctl exit                       # Cleanly shut down sꓵprland
```

---

## 🛠️ Building From Source

<details>
<summary><strong>Click to expand MSVC x64 static build commands</strong></summary>

Open **x64 Native Tools Command Prompt for VS** inside the repository root and run `build.bat` (or run the commands below):

```cmd
:: 1. Build sꓵprland WM (statically linked with /MT)
cl /nologo /W4 /std:c++20 /EHsc /O2 /MT /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\main.cpp /Fe:suprland.exe user32.lib gdi32.lib dwmapi.lib d3d11.lib d3dcompiler.lib dxgi.lib d2d1.lib dwrite.lib dcomp.lib shell32.lib ws2_32.lib bcrypt.lib advapi32.lib

:: 2. Build suprctl CLI
cl /nologo /W4 /std:c++20 /EHsc /O2 /MT /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\suprctl.cpp /Fe:suprctl.exe ws2_32.lib bcrypt.lib

:: 3. Pack self-contained Suprland-Setup.exe installer
rc /nologo /I . /fo installer.res src\installer.rc
cl /nologo /W4 /std:c++20 /EHsc /O2 /MT /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\installer.cpp installer.res /Fe:Suprland-Setup.exe user32.lib advapi32.lib shell32.lib ole32.lib uuid.lib
```

</details>

---

## 🧠 Under the Hood

* **Consolidated C++20 Architecture:** Entire window manager, compositor overlay, rule engine, and WebSocket server live in a single zero-dependency source file (`src/main.cpp`).
* **Native Windows Compositing:** Uses `IDCompositionDevice` + `DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL` for premultiplied transparent overlays with zero GDI flicker.
* **Zebar Ready:** Broadcasts real-time JSON workspace and focus updates over `ws://127.0.0.1:6123` (`suprland hello` / `suprland focus <n>`).

---

<div align="center">

<img src="assets/logo.png" alt="sꓵprland icon" width="56" />

### 💬 Community & Feedback

Got a sick desktop rice, a feature idea, or a bug to report?

[**Join the Discord**](https://discord.gg/8M2EdkvbPY) • [**Instagram @supr.land**](https://instagram.com/supr.land) • [**Open an Issue**](https://github.com/SunshineAtGit/Suprland/issues) • [**Download Latest Release**](https://github.com/SunshineAtGit/Suprland/releases/latest)

</div>
