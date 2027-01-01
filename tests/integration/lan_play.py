"""Drive two hidden Computer Link windows through a loopback fault relay (Windows)."""
import argparse
import ctypes as ct
from ctypes import wintypes as w
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import socket
import subprocess
import threading
import time

from lan_session import ADDRESS, HEADER, check, read_exact

user = ct.WinDLL("user32", use_last_error=True)
user.FindWindowExW.argtypes = [w.HWND, w.HWND, w.LPCWSTR, w.LPCWSTR]
user.FindWindowExW.restype = w.HWND
user.GetWindowThreadProcessId.argtypes = [w.HWND, ct.POINTER(w.DWORD)]
user.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
user.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, ct.c_int]


def wait(test, message, limit=8):
    until = time.monotonic() + limit
    while time.monotonic() < until:
        value = test()
        if value:
            return value
        time.sleep(.02)
    raise RuntimeError(message)


def start(stack, args, role, port, pack, name):
    info = subprocess.STARTUPINFO()
    info.dwFlags = subprocess.STARTF_USESHOWWINDOW
    info.wShowWindow = subprocess.SW_HIDE
    child = stack.enter_context(subprocess.Popen(
        [args.exe, role, ADDRESS, str(port), pack, "original", "--setup", name],
        startupinfo=info, creationflags=subprocess.CREATE_NO_WINDOW, stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True))
    stack.callback(child.kill)
    return child


def window(child):
    def find():
        handle = None
        while True:
            handle = user.FindWindowExW(None, handle, "ScrLanSetup", None)
            if not handle:
                return None
            pid = w.DWORD()
            user.GetWindowThreadProcessId(handle, ct.byref(pid))
            if pid.value == child.pid:
                return handle
    return wait(find, f"No window for {child.pid}")


def title(hwnd):
    text = ct.create_unicode_buffer(250)
    user.GetWindowTextW(hwnd, text, len(text))
    return text.value


def key(hwnd, code):
    check(user.PostMessageW(hwnd, 0x100, code, 1), "Key down failed")
    check(user.PostMessageW(hwnd, 0x101, code, 0xc0000001), "Key up failed")
    time.sleep(.20)


def paint_hidden(stopped, peers):
    # Windows skips invalidated hidden windows. Exercise the real paint
    # handler at a nominal 60 Hz without showing or activating either game.
    while not stopped.wait(1 / 60):
        for child, handle in peers:
            pid = w.DWORD()
            user.GetWindowThreadProcessId(handle, ct.byref(pid))
            if pid.value == child.pid:
                user.PostMessageW(handle, 15, 0, 0)


class Link:
    """Two independent directions. Delay whole TCP messages without changing OS settings."""
    def __init__(self, case):
        self.case = case
        self.blocked = threading.Event()
        self.release = threading.Event()
        self.error = None
        self.stopped = threading.Event()
        self.polls = []

    def forward(self, source, target):
        try:
            while not self.stopped.is_set():
                header = read_exact(source, HEADER.size)
                magic, version, kind, size, _ = HEADER.unpack(header)
                check((magic, version) == (b"SCRL", 5) and size <= 120, "Unexpected frame")
                body = read_exact(source, size)
                if kind in (8, 14, 15):
                    n = int.from_bytes(body[4:8], "little")
                    if self.case == "jitter":
                        time.sleep((.003, .011, .006, .017)[n % 4])
                    if kind == 8:
                        self.polls.append(n)
                        if n == 6 and self.case == "late":
                            time.sleep(.155)
                        if n == 6 and self.case in ("stall", "timeout", "cancel") and not self.blocked.is_set():
                            target.sendall(header[:7])
                            self.blocked.set()
                            self.release.wait(10)
                            header = header[7:]
                    if self.case == "drift" and kind == 15 and n == 6:
                        body[16] ^= 1
                if self.case == "drop" and kind == 18:
                    # A valid result was proposed and echoed, but never committed.
                    target.shutdown(socket.SHUT_WR)
                    source.shutdown(socket.SHUT_WR)
                    return
                target.sendall(header + body)
        except (OSError, RuntimeError) as exc:
            if not self.stopped.is_set() and str(exc) != "Unexpected disconnect":
                self.error = str(exc)
        finally:
            try:
                if self.case != "timeout":
                    target.shutdown(socket.SHUT_WR)
            except OSError:
                pass

    def close(self):
        self.stopped.set()
        self.release.set()


def run(args, case):
    link = Link(case)
    with ExitStack() as stack:
        listener = stack.enter_context(socket.socket())
        listener.bind((ADDRESS, 0))
        listener.listen(1)
        listener.settimeout(10)
        host = start(stack, args, "host", 0, args.pack, "Alpha")
        line = host.stdout.readline().split()
        check(line[:2] == ["listening", ADDRESS], f"Failed to start {line}")
        guest = start(stack, args, "join", listener.getsockname()[1], args.alternate, "Bravo")
        b = stack.enter_context(listener.accept()[0])
        a = stack.enter_context(socket.create_connection((ADDRESS, int(line[2])), timeout=10))
        for stream in (a, b):
            stream.settimeout(12)
            stream.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        for source, target in ((a, b), (b, a)):
            threading.Thread(target=link.forward, args=(source, target), daemon=True).start()
        stack.callback(link.close)
        p1, p2 = window(host), window(guest)
        threading.Thread(target=paint_hidden, args=(link.stopped, [(host, p1), (guest, p2)]),
                         daemon=True).start()

        def both(text):
            wait(lambda: text in title(p1) and text in title(p2), f"Expected both {text}")

        try:
            for hwnd in (p1, p1, p1, p2):
                key(hwnd, 13)
            both("P Pause")
            if case == "clean":
                both("Smoothing on")
                key(p1, ord("F"))
                check("Smoothing off" in title(p1) and "Smoothing on" in title(p2),
                      "Host smoothing did not stay local")
                key(p1, ord("F"))
                both("Smoothing on")
                check(user.PostMessageW(p1, 8, 0, 0), "Focus loss failed")
                both("Paused")
                key(p2, ord("P"))
                both("release your pause")
                key(p1, ord("P"))
                wait(lambda: "other driver" in title(p1), "Lost guest pause")
                key(p2, ord("P"))
                both("P Pause")
            key(p1, ord("W"))
            key(p2, ord("S"))
            if case in ("stall", "timeout", "cancel"):
                both("Waiting for connection")
                check(link.blocked.is_set(), "Missed injected stall")
                key(p1, ord("R"))  # Never retire after recovery.
                if case == "stall":
                    link.release.set()
                    both("Link paused")
                    key(p1, ord("P"))
                    wait(lambda: "other driver" in title(p1), "Solo resume")
                    time.sleep(.45)
                    check("Link paused" in title(p2) and len(set(link.polls[-3:])) == 1,
                          "Exchange advanced while one driver was paused")
                    key(p2, ord("P"))
                    both("P Pause")
                elif case == "cancel":
                    start_time = time.monotonic()
                    key(p1, 27)
                    check(host.wait(timeout=1) == 0 and time.monotonic() - start_time < 1,
                          "Esc waited for the socket deadline")
                    link.release.set()
                    wait(lambda: "Connection lost" in title(p2), "Guest did not notice cancellation")
                else:
                    both("Connection lost")
            if case == "drift":
                both("Out of sync")
            success = case in ("clean", "jitter", "late", "stall")
            if success or case == "drop":
                for code in "WASDWASD":
                    key(p1, ord(code))
                    key(p2, ord(code))
                key(p2, ord("R"))
                if case == "drop":
                    both("Connection lost")
                else:
                    wait(lambda: "|" not in title(p1) and "|" not in title(p2), "Missing results")
                    key(p1, 13)
                    key(p2, 13)
                    for hwnd in (p1, p1, p2):
                        key(hwnd, 13)
                    both("P Pause")
                    key(p1, ord("R"))
                    wait(lambda: "|" not in title(p1) and "|" not in title(p2), "Missing rematch result")
                    key(p1, 27)
                    wait(lambda: "Peer left" in title(p2), "Guest missed orderly departure")
            for hwnd, child in ((p1, host), (p2, guest)):
                if child.poll() is None:
                    key(hwnd, 27)
                expected = 0 if success or (case == "cancel" and child == host) else 1
                check(child.wait(timeout=4) == expected, f"Unexpected exit {child.returncode}")
            logs = [child.stdout.read().splitlines() for child in (host, guest)]
            results = [[line for line in log if line.startswith("result ")] for log in logs]
            check(results[0] == results[1] and len(results[0]) == (2 if success else 0), f"Results {logs}")
            if not success:
                check(all(any(line.startswith("partial ") and "refresh_ms" in line for line in log) for log in logs),
                      f"Missing interrupted-race timings {logs}")
            if success:
                check(results[0][0].endswith("3 0") and results[0][1].endswith("0 3"), f"Score {logs}")
                for log in logs:
                    timing = next(line.split() for line in log if line.startswith("timing "))
                    check((int(timing[7]) > 0) == (case == "stall"), f"Incorrect stalls {log}")
                    check((int(timing[5]) > 0) == (case in ("late", "stall")), f"Incorrect missed ticks {log}")
                    check(int(timing[12]) > 0 and int(timing[16]) > 0, f"Missing timing {log}")
                    check(timing[19] == "refresh_ms" and int(timing[20]) > 0 and timing[23] == "over_25ms",
                          f"Missing presentation cadence {log}")
            if case == "drift":
                check(all(any("exchange 6 (P1 memory)" in line for line in log) for log in logs), str(logs))
            if case == "timeout":
                check(all(any("deadline expired" in line for line in log) for log in logs), str(logs))
            return logs
        except Exception:
            print(case, title(p1), title(p2), link.error, link.polls[-10:])
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--pack", required=True, type=Path)
    parser.add_argument("--alternate", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--cases", nargs="+", default=["clean", "jitter", "late", "stall", "cancel", "timeout", "drop", "drift"])
    args = parser.parse_args()
    args.alternate = args.alternate or args.pack
    report = {"executable": hashlib.sha256(args.exe.read_bytes()).hexdigest(), "cases": {}}
    for case in args.cases:
        logs = run(args, case)
        report["cases"][case] = logs
        print(case, *[line for log in logs for line in log if line.startswith("timing ")][:1], flush=True)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
