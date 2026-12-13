# sꓵprland

Hyprland-inspired tiling window manager for Windows written in C++20 with Win32, Direct3D 11, Direct2D 1.1, and DirectComposition.

## Features
- Dwindle BSP tiling with configurable gaps and cubic-Bezier animations
- GPU-composited rotating gradient borders and workspace slide transitions (`slide`, `slidefade`, `slidevert`, `fade`)
- Window rules (`float`, `size`, `workspace`, `scratchpad`) and scratchpad overlay
- Native WebSocket IPC (`ws://127.0.0.1:6123`) for Zebar and `suprctl` CLI
- Silent Windows boot autostart (`--install-autostart` / `--silent`)

## Build (MSVC x64 Native Tools)
```cmd
cl /std:c++20 /EHsc /O2 /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\main.cpp /Fe:suprland.exe user32.lib gdi32.lib dwmapi.lib d3d11.lib dxgi.lib d2d1.lib dcomp.lib shell32.lib ws2_32.lib bcrypt.lib advapi32.lib
cl /std:c++20 /EHsc /O2 /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\suprctl.cpp /Fe:suprctl.exe ws2_32.lib