"""Zero-dependency Python stdlib client for sꓵprland WebSocket IPC (127.0.0.1:6123).

Usage for YASB custom widget:
  python suprland_yasb.py --once          # Print one-line workspace status JSON/text
  python suprland_yasb.py --mode status   # Print status badge (Paused / Monocle / WS)
  python suprland_yasb.py --raw           # Print raw suprland_state JSON from WM
  python suprland_yasb.py --watch         # Stream live updates (one line per event)
"""

import argparse
import base64
import hashlib
import json
import os
import socket
import struct
import sys


HOST = "127.0.0.1"
PORT = 6123
GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


def read_token():
    candidates = []
    local = os.environ.get("LOCALAPPDATA")
    if local:
        candidates.append(os.path.join(local, "Suprland", "ipc.token"))
    candidates.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ipc.token"))
    for path in candidates:
        try:
            with open(path, "r", encoding="utf-8") as f:
                tok = f.read().strip()
                if tok:
                    return tok
        except OSError:
            pass
    return ""


def send_masked_text(sock, text):
    payload = text.encode("utf-8")
    mask = os.urandom(4)
    header = bytearray([0x81])
    length = len(payload)
    if length < 126:
        header.append(0x80 | length)
    elif length < 65536:
        header.append(0x80 | 126)
        header.extend(struct.pack("!H", length))
    else:
        header.append(0x80 | 127)
        header.extend(struct.pack("!Q", length))
    header.extend(mask)
    masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
    sock.sendall(bytes(header) + masked)


def recv_exact(sock, count):
    buf = bytearray()
    while len(buf) < count:
        chunk = sock.recv(count - len(buf))
        if not chunk:
            raise ConnectionError("closed")
        buf.extend(chunk)
    return bytes(buf)


def recv_frame(sock):
    while True:
        b1, b2 = recv_exact(sock, 2)
        opcode = b1 & 0x0F
        masked = (b2 & 0x80) != 0
        length = b2 & 0x7F
        if length == 126:
            length = struct.unpack("!H", recv_exact(sock, 2))[0]
        elif length == 127:
            length = struct.unpack("!Q", recv_exact(sock, 8))[0]
        mask = recv_exact(sock, 4) if masked else None
        payload = recv_exact(sock, length) if length else b""
        if masked and mask:
            payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        if opcode == 0x8:
            raise ConnectionError("ws close")
        if opcode == 0x9:
            # Respond to Ping with Pong
            sock.sendall(bytes([0x8A, 0x80]) + os.urandom(4))
            continue
        if opcode == 0x1:
            return payload.decode("utf-8", errors="replace")


def connect_ws():
    sock = socket.create_connection((HOST, PORT), timeout=3.0)
    key = base64.b64encode(os.urandom(16)).decode("ascii")
    token = read_token()
    headers = [
        "GET / HTTP/1.1",
        f"Host: {HOST}:{PORT}",
        "Upgrade: websocket",
        "Connection: Upgrade",
        f"Sec-WebSocket-Key: {key}",
        "Sec-WebSocket-Version: 13",
        "Origin: http://127.0.0.1:6124",
    ]
    if token:
        headers.append(f"X-Suprland-Token: {token}")
    req = "\r\n".join(headers) + "\r\n\r\n"
    sock.sendall(req.encode("ascii"))

    resp = b""
    while b"\r\n\r\n" not in resp:
        chunk = sock.recv(4096)
        if not chunk:
            raise ConnectionError("handshake failed")
        resp += chunk
    if b"101 " not in resp.split(b"\r\n", 1)[0]:
        raise ConnectionError("rejected: " + resp.split(b"\r\n", 1)[0].decode("ascii", errors="replace"))
    return sock


def format_state(data, mode):
    active = data.get("active", 1)
    populated = set(data.get("populated", []))
    paused = data.get("paused", False)
    monocle = data.get("monocle", False)
    title = data.get("title", "Desktop")

    if mode == "raw":
        return json.dumps(data, ensure_ascii=False)
    if mode == "status":
        flags = []
        if paused:
            flags.append("PAUSED")
        if monocle:
            flags.append("MONOCLE")
        badge = " | ".join(flags) if flags else "TILING"
        return f"WS {active} [{badge}] {title[:32]}"

    # Compact workspace strip showing active [N], occupied N, empty ·
    parts = []
    for ws in range(1, 10):
        if ws == active:
            parts.append(f"[{ws}]")
        elif ws in populated:
            parts.append(str(ws))
    return " ".join(parts) + (" (P)" if paused else "") + (" (M)" if monocle else "")


def main():
    parser = argparse.ArgumentParser(description="sꓵprland YASB IPC bridge")
    parser.add_argument("--once", action="store_true", help="Print one update and exit")
    parser.add_argument("--watch", action="store_true", help="Stream updates live")
    parser.add_argument("--mode", choices=["workspaces", "status", "raw"], default="workspaces")
    parser.add_argument("--raw", action="store_true", help="Shortcut for --mode raw")
    args = parser.parse_args()
    mode = "raw" if args.raw else args.mode

    try:
        sock = connect_ws()
        send_masked_text(sock, "status")
        if args.once or not args.watch:
            msg = recv_frame(sock)
            data = json.loads(msg)
            print(format_state(data, mode), flush=True)
            sock.close()
            return 0

        sock.settimeout(None)
        while True:
            msg = recv_frame(sock)
            try:
                data = json.loads(msg)
            except json.JSONDecodeError:
                continue
            if data.get("type") == "suprland_state":
                print(format_state(data, mode), flush=True)
    except (OSError, ConnectionError):
        if mode == "raw":
            print(json.dumps({"ok": False, "error": "suprland not running"}), flush=True)
        else:
            print("sꓵprland offline", flush=True)
        return 1


if __name__ == "__main__":
    sys.exit(main())
