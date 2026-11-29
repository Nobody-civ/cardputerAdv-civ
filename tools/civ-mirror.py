#!/usr/bin/env python3
"""civ-mirror: shows the CardputerZero's Civ Zero screen on your PC and sends your keys to it.

The game keeps running on the CardputerZero (with its real LoRa / Bluetooth / GPS); this is only a window.
Needs: Python 3 with tkinter (included in the normal Windows/macOS installer) and the `ssh` command.

    python civ-mirror.py rk9@192.168.1.189

On the device the app must be running in mirror mode: add the line  mirror = 1  to
~/.config/civ-zero/civ-zero.conf (then it works when started from the launcher too),
or start it from SSH with  /usr/share/APPLaunch/bin/civ-zero --mirror

Keys: N rename / R reset (on screen 4; type a name when asked), Z left, C right, F up, X down (arrow keys too), 1-4 screens, M mute, Enter, Esc, Tab, Q quit.
"""
import argparse
import socket
import subprocess
import sys
import threading
import time

W, H = 320, 170
MAGIC = b"CZFR"
FRAME = W * H * 3
KEYMAP = {"z": b"z", "c": b"c", "f": b"f", "x": b"x", "1": b"1", "2": b"2", "3": b"3", "4": b"4", "m": b"m", "q": b"q",
          "Left": b"z", "Right": b"c", "Up": b"f", "Down": b"x", "Return": b"\n", "KP_Enter": b"\n", "Escape": b"\x1b", "Tab": b"\t", "BackSpace": b"\x7f", "r": b"r", "n": b"n"}


class Client:
    """Talks the civ-zero mirror protocol over a local TCP socket. No GUI code, so it is testable."""

    def __init__(self, port):
        self.port = port
        self.sock = None
        self.lock = threading.Lock()
        self.latest = None          # (counter, rgb bytes)
        self.counter = 0
        self.status = "connecting..."
        self.stop = False

    def run(self):
        while not self.stop:
            try:
                s = socket.create_connection(("127.0.0.1", self.port), timeout=3)
                s.settimeout(None)
                with self.lock:
                    self.sock = s
                self.status = "connected"
                self._read_frames(s)
            except OSError:
                pass
            with self.lock:
                if self.sock:
                    try:
                        self.sock.close()
                    except OSError:
                        pass
                self.sock = None
            if not self.stop:
                self.status = "waiting for the app (is it running with mirror = 1?)"
                time.sleep(1.0)

    def _read_frames(self, s):
        buf = b""
        while not self.stop:
            chunk = s.recv(65536)
            if not chunk:
                return
            buf += chunk
            while True:
                i = buf.find(MAGIC)
                if i < 0:
                    buf = buf[-3:]          # keep a possible partial magic
                    break
                if len(buf) < i + 4 + FRAME:
                    buf = buf[i:]
                    break
                rgb = buf[i + 4:i + 4 + FRAME]
                buf = buf[i + 4 + FRAME:]
                self.counter += 1
                self.latest = (self.counter, rgb)

    def send_key(self, data):
        with self.lock:
            s = self.sock
        if s:
            try:
                s.sendall(data)
            except OSError:
                pass


def main():
    ap = argparse.ArgumentParser(description="Mirror the Civ Zero screen from a CardputerZero")
    ap.add_argument("host", nargs="?", help="user@address of the CardputerZero, e.g. rk9@192.168.1.189")
    ap.add_argument("--port", type=int, default=47890)
    ap.add_argument("--no-tunnel", action="store_true", help="do not start ssh (you made the tunnel yourself)")
    ap.add_argument("--scale", type=int, default=3)
    a = ap.parse_args()
    if not a.host and not a.no_tunnel:
        ap.error("give the device as user@address")

    tunnel = None
    if not a.no_tunnel:
        # -N: no remote command. The mirror only listens on the device's loopback, so SSH is the only way in.
        tunnel = subprocess.Popen(["ssh", "-N", "-o", "ExitOnForwardFailure=yes", "-L", f"{a.port}:127.0.0.1:{a.port}", a.host])

    import tkinter as tk
    cl = Client(a.port)
    threading.Thread(target=cl.run, daemon=True).start()

    root = tk.Tk()
    root.title("Civ Zero (mirror)")
    root.configure(bg="#0e1016")
    label = tk.Label(root, bd=0)
    label.pack()
    status = tk.Label(root, text="", fg="#8a92a8", bg="#0e1016", font=("Consolas", 10))
    status.pack(fill="x")
    shown = {"n": 0, "img": None}

    def on_paste(ev):
        try:
            text = root.clipboard_get()
        except Exception:
            return "break"
        for ch in text[:80]:
            if ch.isalnum() and ord(ch) < 128 or ch in " -":
                cl.send_key(ch.encode())
        return "break"

    def on_key(ev):
        data = KEYMAP.get(ev.keysym) or KEYMAP.get((ev.char or "").lower())
        if not data and ev.char and len(ev.char) == 1 and (ev.char.isalnum() or ev.char in " -'") and ord(ev.char) < 128:
            data = ev.char.encode()          # typing a name
        if data:
            cl.send_key(data)

    def tick():
        lt = cl.latest
        if lt and lt[0] != shown["n"]:
            shown["n"] = lt[0]
            img = tk.PhotoImage(data=b"P6\n%d %d\n255\n" % (W, H) + lt[1], format="PPM")
            shown["img"] = img.zoom(a.scale, a.scale)
            label.configure(image=shown["img"])
        status.configure(text=cl.status if cl.status != "connected" else "Z/C switch screen   F/X scroll   M mute   Q quit")
        if tunnel and tunnel.poll() is not None:
            status.configure(text="SSH tunnel closed - check the address / password, then restart")
        root.after(50, tick)

    root.bind("<Control-v>", on_paste)
    root.bind("<Key>", on_key)
    root.after(50, tick)
    try:
        root.mainloop()
    finally:
        cl.stop = True
        if tunnel:
            tunnel.terminate()


if __name__ == "__main__":
    main()
