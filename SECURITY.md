# Security Policy

## Why SmartScreen / Antivirus May Warn
`Suprland-Setup.exe` and `suprland.exe` are currently **unsigned** open-source builds compiled publicly from source on GitHub Actions CI.

- `suprland.exe` installs a Win32 low-level keyboard hook (`WH_KEYBOARD_LL`) strictly to intercept the hotkeys defined in your `suprland.conf`. It **never** logs, stores, or transmits keystrokes.
- `suprland.exe` makes **no outbound network requests** and collects **no telemetry**.
- Its local WebSocket IPC server binds exclusively to `127.0.0.1:6123`, requires a per-session random token (`%LOCALAPPDATA%\Suprland\ipc.token`) for privileged commands (`exec`, `reload`, `exit`, `killactive`, etc.), and rejects arbitrary browser `Origin` headers with `HTTP 403`.
- Release SHA-256 hashes are included in every GitHub Release so you can verify downloads against CI output.

## Reporting a Vulnerability
Please report security issues privately through GitHub Security Advisories on this repository (or message the maintainer directly via the [Discord community](https://discord.gg/8M2EdkvbPY)) rather than posting exploit details in a public issue.
