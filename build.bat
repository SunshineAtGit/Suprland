@echo off
setlocal

if exist suprctl.exe (
    suprctl.exe exit >nul 2>&1
    ping 127.0.0.1 -n 2 >nul
)

tasklist /FI "IMAGENAME eq suprland.exe" 2>nul | find /I "suprland.exe" >nul
if not errorlevel 1 (
    echo [ERROR] suprland.exe is still running. Exit cleanly with Alt+Shift+E or "suprctl exit" before rebuilding so hidden windows are restored.
    exit /b 1
)

rc /nologo /I src /fo suprland.res src\suprland.rc || exit /b 1
cl /nologo /W4 /std:c++20 /EHsc /O2 /MT /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\main.cpp suprland.res /Fe:suprland.exe user32.lib gdi32.lib dwmapi.lib d3d11.lib d3dcompiler.lib dxgi.lib d2d1.lib dwrite.lib dcomp.lib shell32.lib ws2_32.lib bcrypt.lib advapi32.lib || exit /b 1
cl /nologo /W4 /std:c++20 /EHsc /O2 /MT /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\suprctl.cpp /Fe:suprctl.exe ws2_32.lib bcrypt.lib || exit /b 1
rc /nologo /I . /I src /fo installer.res src\installer.rc || exit /b 1
cl /nologo /W4 /std:c++20 /EHsc /O2 /MT /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX src\installer.cpp installer.res /Fe:Suprland-Setup.exe user32.lib advapi32.lib shell32.lib ole32.lib uuid.lib || exit /b 1
echo Build complete: suprland.exe, suprctl.exe, and Suprland-Setup.exe are all synced.