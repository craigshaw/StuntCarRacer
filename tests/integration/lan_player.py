"""Exercise Computer Link through two installed Windows players on loopback."""
import argparse
from contextlib import ExitStack
import ctypes as ct
from ctypes import wintypes as w
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import threading
import time

from lan_play import Link, check, key, paint_hidden, title, user, wait


def click_resume(hwnd):
    # Four rows on the competitive pause menu. First drag off the button,
    # then click the same row to resume through the real window procedure.
    user.GetClientRect.argtypes = [w.HWND, ct.POINTER(w.RECT)]
    client = w.RECT()
    check(user.GetClientRect(hwnd, ct.byref(client)), "No client area")
    width, height = client.right, client.bottom
    scale = max(.3, min(1.5, width / 800, height / 344))
    y = (height - round(320 * scale)) // 2 + round(77 * scale)
    point = (y << 16) | (width // 2)
    for release in (0, point):
        check(user.PostMessageW(hwnd, 0x200, 0, point), "Mouse hover failed")
        check(user.PostMessageW(hwnd, 0x201, 1, point), "Mouse down failed")
        check(user.PostMessageW(hwnd, 0x202, 0, release), "Mouse up failed")
        if not release:
            time.sleep(.2)
            check("Paused" in title(hwnd), "Dragging off Resume activated it")


def launch(stack, exe, data, pack):
    (data / "assets").mkdir(parents=True)
    shutil.copyfile(pack, data / "assets" / "stunt-car-racer.scr-assets")
    info = subprocess.STARTUPINFO()
    info.dwFlags = subprocess.STARTF_USESHOWWINDOW
    info.wShowWindow = subprocess.SW_HIDE
    child = stack.enter_context(subprocess.Popen(
        [exe, "--play", "--windowed", "--data-dir", data], startupinfo=info))
    stack.callback(child.kill)

    def find():
        handle = None
        while True:
            handle = user.FindWindowExW(None, handle, None, None)
            if not handle:
                return None
            pid = w.DWORD()
            user.GetWindowThreadProcessId(handle, ct.byref(pid))
            if pid.value == child.pid and title(handle).startswith("Stunt Car Racer"):
                return handle

    return child, wait(find, "Missing game window")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--pack", required=True, type=Path)
    parser.add_argument("--alternate", type=Path)
    args = parser.parse_args()
    with ExitStack() as stack:
        root = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        peers = [launch(stack, args.exe, root / "host", args.pack),
                 launch(stack, args.exe, root / "guest", args.alternate or args.pack)]
        stop = threading.Event()
        painter = threading.Thread(target=paint_hidden, args=(stop, peers), daemon=True)
        painter.start()
        stack.callback(painter.join)
        stack.callback(stop.set)
        host, guest = [hwnd for _, hwnd in peers]

        def expect(first, second=None):
            try:
                wait(lambda: first in title(host) and (second or first) in title(guest),
                     f"Expected {first} and {second or first}")
            except RuntimeError:
                print(title(host), title(guest), sep="\n")
                raise
            print(first, second or first, flush=True)

        enter, left, down, escape = 13, 37, 40, 27
        wait(lambda: all("Esc / Start" in title(h) for h in (host, guest)), "No mode screen")
        # Hidden windows receive no real focus when the second process starts.
        for _, h in peers:
            check(user.PostMessageW(h, 0x1C, 1, 0), "Cannot activate hidden player")
        time.sleep(.3)
        for code in (ord("2"), enter, ord("3"), enter):
            for _, h in peers:
                key(h, code)
            time.sleep(.5)
        expect("Host or join")
        for h in (host, guest):
            key(h, left)  # Last adapter is always loopback.
        key(host, enter)
        key(host, enter)
        key(guest, down)
        key(guest, enter)
        expect("Hosting", "Join Game")
        time.sleep(2.2)
        key(guest, enter)
        expect("Gameplay")
        key(host, enter)
        expect("Single Race")
        key(host, enter)
        expect("Review single race")
        key(guest, left)
        key(guest, enter)
        expect("Review single race", "Ready")
        key(host, enter)
        expect("P1 Host", "P2 Guest")
        key(host, escape)
        expect("Paused", "Waiting for other driver")
        click_resume(host)
        expect("P1 Host", "P2 Guest")
        key(guest, ord("R"))
        expect("Results")
        key(host, enter)
        key(guest, enter)
        expect("Single Race")
        key(host, left)
        key(host, enter)
        expect("Review single race")
        key(host, enter)
        key(guest, enter)
        expect("P1 Host", "P2 Guest")
        key(host, ord("R"))
        expect("Results")
        key(guest, down)
        key(guest, enter)  # End Session
        expect("Peer left", "Host or join")
        key(host, enter)
        expect("Host or join")
        # Reconnect by typing an address. Delay a partial TCP message at
        # the relay without changing firewall rules or networking settings.
        listener = stack.enter_context(socket.socket())
        listener.bind(("127.0.0.2", 28600))
        listener.listen(1)
        listener.settimeout(5)
        key(host, enter)
        key(host, enter)
        key(guest, enter)
        key(guest, enter)
        expect("Hosting", "Host IP address")
        for char in "127.0.0.2":
            key(guest, 190 if char == "." else ord(char))
        key(guest, enter)
        guest_socket = stack.enter_context(listener.accept()[0])
        host_socket = stack.enter_context(socket.create_connection(("127.0.0.1", 28600), timeout=5))
        link = Link("stall")
        for stream in (host_socket, guest_socket):
            stream.settimeout(12)
            stream.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        for route in ((host_socket, guest_socket), (guest_socket, host_socket)):
            threading.Thread(target=link.forward, args=route, daemon=True).start()
        stack.callback(link.close)
        expect("Gameplay")
        key(host, enter)
        expect("Single Race")
        key(host, enter)
        expect("Review single race")
        key(host, enter)
        key(guest, enter)
        check(link.blocked.wait(4), "No race input at the relay")
        expect("Waiting for connection")
        key(guest, ord("R"))
        link.release.set()
        expect("Paused")
        key(host, ord("P"))
        wait(lambda: "Paused" not in title(host), "Host did not resume")
        expect("Waiting for other driver", "Paused")
        key(guest, ord("P"))
        expect("P1 Host", "P2 Guest")
        key(host, escape)
        expect("Paused", "Waiting for other driver")
        link.close()
        guest_socket.shutdown(socket.SHUT_RDWR)
        host_socket.shutdown(socket.SHUT_RDWR)
        expect("Connection lost")
        check("Paused" not in title(host), "Disconnect hidden by Pause menu")
        for child, h in peers:
            check(user.PostMessageW(h, 16, 0, 0), "Window close failed")
            check(child.wait(timeout=5) == 0, "Player failed to exit")


if __name__ == "__main__":
    main()
