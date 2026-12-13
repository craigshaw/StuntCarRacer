"""Exercise the real viewer's edit / drive / return loop with a disposable draft."""
import ctypes
from ctypes import wintypes
import csv
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def run(viewer, pack, folder):
    draft = folder / 'editor test.txt'
    draft.write_text('little-ramp-v1\ncrest-steps 2\nlanding-steps 0\n')
    report = folder / 'report.json'
    drives = folder / 'drives'
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    process = subprocess.Popen([viewer, '--asset-pack', pack, '--track-draft', draft,
                                '--trace', folder / 'trace.csv', '--report', report,
                                '--recordings-dir', drives], startupinfo=startup)
    user = ctypes.WinDLL('user32', use_last_error=True)
    user.FindWindowExW.argtypes = [wintypes.HWND, wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR]
    user.FindWindowExW.restype = wintypes.HWND
    user.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    user.SendMessageTimeoutW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM,
                                        wintypes.UINT, wintypes.UINT, ctypes.POINTER(ctypes.c_size_t)]
    user.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    window = None

    def send(message, key=0, value=0):
        result = ctypes.c_size_t()
        if not user.SendMessageTimeoutW(window, message, key, value, 2, 3000, ctypes.byref(result)):
            raise RuntimeError(f'Viewer did not handle message {message:#x}')

    def press(key):
        send(0x100, key)  # WM_KEYDOWN
        send(0x101, key)

    def click(x, y):
        point = x | (y << 16)
        send(0x201, 1, point)
        send(0x202, 0, point)

    def drag_profile(*steps):
        x = (403 + bounds.right - 32) // 2
        points = [x | ((bounds.bottom - 124 - step * 6) << 16) for step in steps]
        send(0x201, 1, points[0])
        for point in points[1:]:
            send(0x200, 1, point)
        send(0x202, 0, points[-1])
        send(0x000f)

    def check_drive(crest, landing, attempts):
        assert draft.read_text().splitlines() == [
            'little-ramp-v1', f'crest-steps {crest}', f'landing-steps {landing}']
        assert len(list(drives.glob('*-controls.csv'))) == attempts, 'Expected a fresh Practice run'

    def check_jump(previous):
        created = set(drives.glob('*-native.csv')) - previous
        assert len(created) == 1, 'Expected one new approach recording'
        with created.pop().open(newline='') as stream:
            rows = list(csv.DictReader(stream))
        # A hidden viewer never has foreground input. The trace ends at handoff.
        assert len(rows) == 273 and rows[-1]['segment'] == '31'
        assert int(rows[-1]['speed']) > 15000 and rows[-1]['off_track'] == '0'
        assert rows[-1]['restarts'] == '0' and rows[-1]['lap_counter'] == '1'
        recording = Path(__file__).parents[1] / 'replays/laps/little-ramp-raised.csv'
        with recording.open(newline='') as stream:
            expected = list(csv.DictReader(stream))[:len(rows)]
        assert [row['controls'] for row in rows] == [row['controls'] for row in expected]
        return rows

    try:
        # Match the owned process even if another viewer is running on this desktop.
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline and process.poll() is None:
            after = None
            while True:
                after = user.FindWindowExW(None, after, 'StuntCarRacerNativeReplay', None)
                if not after:
                    break
                owner = wintypes.DWORD()
                user.GetWindowThreadProcessId(after, ctypes.byref(owner))
                if owner.value == process.pid:
                    window = after
                    break
            if window:
                break
            time.sleep(0.05)
        if not window:
            raise RuntimeError('The test viewer did not open')
        # Hidden windows do not receive ordinary visible paint requests.
        send(0x000f)
        bounds = wintypes.RECT()
        assert user.GetClientRect(window, ctypes.byref(bounds))
        click(405, bounds.bottom - 43)  # Edit Draft
        send(0x000f)
        cell = min((bounds.right - 88) * 46 // 100 // 16, (bounds.bottom - 312) // 16)
        top = 104 + (bounds.bottom - 310 - 16 * cell) // 2

        def select_cell(column, row):
            click(32 + column * cell + cell // 2, top + row * cell + cell // 2)
            send(0x000f)

        select_cell(8, 5)  # Landing
        click(360, bounds.bottom - 127)  # Raise
        click(90, bounds.bottom - 65)    # Test Drive
        check_drive(2, 1, 2)
        press(0x1b)  # Return directly from the drive, still on Landing.
        press(0x27)
        press(0x0d)
        check_drive(2, 2, 3)
        press(ord('E'))
        press(0x26)  # Takeoff
        for _ in range(4):
            press(0x25)
        press(0x0d)
        check_drive(0, 2, 4)
        press(0x1b)
        press(0x27)  # Discard a pending takeoff edit and resume the paused scene.
        press(0x1b)
        check_drive(0, 2, 4)
        press(ord('E'))
        press(0x28)  # Landing
        for _ in range(5):
            press(0x27)
        press(0x0d)
        check_drive(0, 4, 5)
        press(0x1b)
        send(0x000f)
        select_cell(6, 7)  # Takeoff
        press(0x27)
        select_cell(0, 0)  # Empty cell preserves the selection.
        press(0x27)
        select_cell(15, 14)  # Banked bend, read-only
        press(0x27)
        click(360, bounds.bottom - 127)
        previous = set(drives.glob('*-native.csv'))
        click(230, bounds.bottom - 65)  # Test Jump
        check_drive(2, 4, 6)
        first_jump = check_jump(previous)
        previous = set(drives.glob('*-native.csv'))
        press(ord('R'))
        assert check_jump(previous) == first_jump, 'Retry changed the rolling start'
        press(0x1b)
        press(0x25)  # Still read-only after returning from the jump.
        press(0x26)
        press(0x22)  # Page Down to the gap
        press(0x25)
        press(0x22)  # Page Down to Landing
        press(0x25)
        previous = set(drives.glob('*-native.csv'))
        press(ord('J'))
        check_drive(2, 3, 8)
        check_jump(previous)
        press(0x1b)
        press(0x25)  # Still on Landing
        press(0x0d)
        check_drive(2, 2, 9)
        # Every allowed combination should give the same run-up. Stop the
        # recording at handoff so changes after the approach are unrestricted.
        for crest in range(5):
            for landing in range(5):
                press(0x1b)
                for shortcut, height in ((0x26, crest), (0x28, landing)):
                    press(shortcut)
                    for _ in range(4):
                        press(0x25)
                    for _ in range(height):
                        press(0x27)
                previous = set(drives.glob('*-native.csv'))
                press(ord('J'))
                check_drive(crest, landing, len(previous) + 1)
                assert check_jump(previous) == first_jump, (crest, landing)
        press(0x1b)
        press(0x0d)  # Full drive after a rolling start must still start at zero.
        press(0x1b)
        send(0x000f)
        select_cell(7, 15)  # H16, piece 20
        drag_profile(0, 1, 2, 3)
        select_cell(10, 3)  # K4, diagonal straight
        press(0x25)
        previous = set(drives.glob('*-native.csv'))
        press(ord('J'))  # The recorded driver needs the stock run-up, even with a new hill at H16.
        assert check_jump(previous) == first_jump
        hills = ['little-ramp-v2', 'crest-steps 4', 'landing-steps 4', 'straight 20 3', 'straight 38 -1']
        assert draft.read_text().splitlines() == hills
        previous = set(drives.glob('*-native.csv'))
        press(ord('R'))
        assert check_jump(previous) == first_jump
        press(0x1b)
        press(0x0d)
        press(ord('R'))  # Reload the combined draft from disk
        press(0x1b)
        press(0x25)  # Return to the diagonal and lower again
        press(0x0d)
        assert draft.read_text().splitlines() == hills[:-1] + ['straight 38 -2']
        press(0x1b)
        send(0x000f)
        click(bounds.right - 90, 30)  # Reset piece
        press(0x0d)
        assert draft.read_text().splitlines() == hills[:-1]
        press(0x1b)
        send(0x000f)
        click(bounds.right - 290, 30)  # Undo reset
        press(ord('Z'))  # Undo the second keypress
        press(ord('Z'))  # Undo the first keypress
        press(ord('Z'))  # Undo the entire drag at once
        press(0x0d)
        assert draft.read_text().splitlines() == ['little-ramp-v1', 'crest-steps 4', 'landing-steps 4']
        press(0x1b)
        send(0x000f)
        click(bounds.right - 200, 30)  # Redo the drag
        press(0x0d)
        assert draft.read_text().splitlines() == hills[:-1]
        press(0x1b)
        press(ord('R'))  # Reset the selected straight, discarding redo history
        press(ord('Y'))
        press(0x0d)
        assert draft.read_text().splitlines() == ['little-ramp-v1', 'crest-steps 4', 'landing-steps 4']
        send(0x10)  # WM_CLOSE
        assert process.wait(timeout=5) == 0
        result = json.loads(report.read_text())
        assert result['status'] == 'passed' and result['ticks'] == 0
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


if __name__ == '__main__':
    executable, asset_pack, output = map(Path, sys.argv[1:])
    if not asset_pack.is_file():
        print('Missing local asset pack')
        sys.exit(77)
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as scratch:
        run(executable, asset_pack, Path(scratch))
