# sꓵprland + YASB Integration

Drop-in [YASB](https://github.com/amnweb/yasb) custom widget integration using **zero extra Python packages** (stdlib only) over sꓵprland's native WebSocket IPC (`ws://127.0.0.1:6123`).

## Setup (1 minute)

1. Copy the widgets from [`config.yaml`](config.yaml) into `%USERPROFILE%\.config\yasb\config.yaml` under `widgets:`.
2. Update `C:\Path\To\Suprland\yasb\suprland_yasb.py` to your actual path.
3. Add `"suprland_workspaces"` and/or `"suprland_status"` to one of your YASB bar sections (`left`, `center`, or `right`).
4. Reload YASB.

## CLI modes

```powershell
python yasb\suprland_yasb.py --once                    # "[1] 2 3"
python yasb\suprland_yasb.py --once --mode status      # "WS 1 [TILING] Visual Studio Code"
python yasb\suprland_yasb.py --once --raw              # Full JSON state payload
python yasb\suprland_yasb.py --watch                   # Stream live updates (one line per event)
```

## `suprland_state` JSON Contract (`v0.2.0`)

```json
{
  "type": "suprland_state",
  "active": 1,
  "activeMonitor": 0,
  "paused": false,
  "monocle": false,
  "scratchpadCount": 1,
  "scratchpadVisible": false,
  "populated": [1, 2, 3],
  "monitors": [
    { "id": 0, "active": 1, "primary": true, "x": 0, "y": 0, "w": 1920, "h": 1080 }
  ],
  "title": "Windows Terminal"
}
```
