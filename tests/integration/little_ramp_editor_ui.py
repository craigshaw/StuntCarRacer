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

    def send(message, key=0, value=0, target=None):
        result = ctypes.c_size_t()
        if not user.SendMessageTimeoutW(target or window, message, key, value, 2, 3000, ctypes.byref(result)):
            raise RuntimeError(f'Viewer did not handle message {message:#x}')

    def press(key):
        send(0x100, key)  # WM_KEYDOWN
        send(0x101, key)

    def click(x, y):
        point = x | (y << 16)
        send(0x201, 1, point)
        send(0x202, 0, point)

    def point_at(index, height, last=8):
        # A stretch uses the full panel width and adds a piece label row.
        left, baseline = (41, 125) if last > 11 else (412, 142)
        x = left + round((bounds.right - 41 - left) * index / last)
        return x | ((bounds.bottom - baseline - height * 2) << 16)

    def drag_profile(index, *heights, last=8, shift=False):
        points = [point_at(index, h, last) for h in heights]
        flags = 5 if shift else 1
        send(0x201, flags, points[0])
        for point in points[1:]:
            send(0x200, flags, point)
        send(0x202, flags & 4, points[-1])
        send(0x000f)

    def check_drive(crest, landing, attempts):
        assert draft.read_text().splitlines() == [
            'little-ramp-v1', f'crest-steps {crest}', f'landing-steps {landing}']
        assert len(list(drives.glob('*-controls.csv'))) == attempts, 'Expected a fresh Practice run'

    def check_jump(previous, shortened=0, ticks=273, segment=31):
        created = set(drives.glob('*-native.csv')) - previous
        assert len(created) == 1, 'Expected one new approach recording'
        with created.pop().open(newline='') as stream:
            rows = list(csv.DictReader(stream))
        # A hidden viewer never has foreground input. The trace ends at handoff.
        assert (len(rows), rows[-1]['segment']) == (ticks, str(segment))
        assert int(rows[-1]['speed']) > 15000 and rows[-1]['off_track'] == '0'
        assert rows[-1]['restarts'] == '0' and rows[-1]['lap_counter'] == '1'
        recording = Path(__file__).parents[1] / 'replays/laps/little-ramp-raised.csv'
        with recording.open(newline='') as stream:
            expected = list(csv.DictReader(stream))
        if shortened:
            del expected[202 - 8 * shortened:202]
        expected = expected[:len(rows)]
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
        cell = min((bounds.right - 88) * 46 // 100 // 16, (bounds.bottom - 348) // 16)
        top = 104 + (bounds.bottom - 346 - 16 * cell) // 2

        def cell_at(column, row):
            return (32 + column * cell + cell // 2) | ((top + row * cell + cell // 2) << 16)

        def select_cell(column, row, shift=False):
            point = cell_at(column, row)
            send(0x201, 5 if shift else 1, point)  # MK_SHIFT | MK_LBUTTON
            send(0x202, 4 if shift else 0, point)
            send(0x000f)

        def drag_cells(start, end):
            send(0x201, 1, cell_at(*start))
            send(0x200, 1, cell_at(*end))
            send(0x202, 0, cell_at(*end))
            send(0x000f)

        def test_section(launch, segment=None, return_key=0x1b):
            saved = draft.read_bytes()
            before = set(drives.glob('*-native.csv'))
            launch()
            send(0x000f)
            traces = set(drives.glob('*-native.csv')) - before
            assert len(traces) == 1, 'Expected a single section run'
            trace = traces.pop()
            with trace.open(newline='') as stream:
                rows = list(csv.DictReader(stream))
            handoff = rows[-1]
            if segment is not None:
                assert int(handoff['segment']) == segment, handoff
            assert 0 < int(handoff['speed']) < 32768 and handoff['off_track'] == '0'
            assert handoff['restarts'] == '0' and handoff['damage'] == '0'
            assert draft.read_bytes() == saved
            before.add(trace)
            press(ord('R'))
            retry = set(drives.glob('*-native.csv')) - before
            assert len(retry) == 1 and retry.pop().read_bytes() == trace.read_bytes()
            press(return_key)
            send(0x000f)
            assert draft.read_bytes() == saved, 'Test Section saved the draft'
            return rows

        # Hover and click at both ends of the ramp profiles. The marker
        # must stay on solid road and these graphs must remain read-only.
        for ramp in ((6, 7), (8, 5)):
            select_cell(*ramp)
            for edge in (0, 8):
                point = point_at(edge, 0)
                send(0x200, 0, point)
                send(0x000f)
                send(0x201, 1, point)
                send(0x202, 0, point)
        select_cell(8, 5)  # Landing
        click(360, bounds.bottom - 157)  # Raise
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
        select_cell(7, 6)  # H7 jump gap, read-only
        before = set(drives.glob('*-native.csv'))
        press(ord('T'))
        assert set(drives.glob('*-native.csv')) == before
        press(0x27)
        click(360, bounds.bottom - 157)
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
        drag_profile(4, 0, 5, 10, 15)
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
        press(0x1b)
        send(0x000f)
        select_cell(7, 15)  # H16 runs right to left, so point 3 is third from the right
        drag_profile(6, 0, 8, 12)
        drag_profile(0, 0, 3, 7)
        press(0x0d)
        shape = ['little-ramp-v3', 'crest-steps 4', 'landing-steps 4', 'point 20 3 12', 'point 21 1 7']
        assert draft.read_text().splitlines() == shape
        press(0x1b)
        press(0x27)  # Still at the exit after the drive
        press(0x22)  # G16, the following piece
        send(0x000f)
        drag_profile(8, 12, 8, 4, 9)  # Same join on G16's right
        press(0x0d)
        assert draft.read_text().splitlines() == shape[:-1] + ['point 21 1 9']
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text().splitlines() == shape[:-1] + ['point 21 1 12']
        press(0x1b)
        press(ord('R'))  # Reset clears the shared join but leaves H16's peak
        press(0x0d)
        assert draft.read_text().splitlines() == shape[:-1]
        press(0x1b)
        press(ord('Z'))
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text().splitlines() == shape
        press(ord('R'))  # Reload v3
        press(0x1b)
        send(0x000f)
        select_cell(7, 15)
        send(0x204, 2, point_at(6, 12))  # Right-click to release just one point
        send(0x205, 0, point_at(6, 12))
        select_cell(10, 3)  # K4, 12 points
        drag_profile(9, 0, -8, -12, last=11)
        drag_profile(11, 0, 5, last=11)
        press(0x0d)
        diagonal = shape[:3] + ['point 21 1 7', 'point 38 10 -12', 'point 39 1 5']
        assert draft.read_text().splitlines() == diagonal
        press(0x1b)
        press(0xdd)  # ] wraps from exit to entry
        press(0xdb)  # [ wraps back to exit
        press(0x2e)  # Delete clears only the shared height
        send(0x000f)
        select_cell(3, 10)  # D11, immediately before the jump handoff
        drag_profile(11, 0, -10, -20, last=11)
        previous = set(drives.glob('*-native.csv'))
        press(ord('J'))
        assert check_jump(previous) == first_jump
        assert draft.read_text().splitlines() == diagonal[:4] + ['point 32 1 -20', 'point 38 10 -12']
        press(0x1b)
        send(0x000f)
        select_cell(9, 15)  # Piece 18, J16. Its left end faces 19.
        drag_profile(0, 0, -11)
        press(0x0d)
        assert 'point 19 1 -11' in draft.read_text().splitlines(), draft.read_text()
        press(0x1b)
        send(0x000f)
        select_cell(8, 15)  # Piece 19, I16. Its right end faces 18.
        drag_profile(8, -11, -8)
        press(0xdb)  # [ moves one point to the left on the graph
        press(0x27)  # Raise by 5 from the interpolated height of -7
        press(0xdd)  # ] moves right to the join again
        press(0x25)  # Lower it by 5
        press(0x0d)  # Resume a full drive on the saved road
        assert draft.read_text().splitlines() == diagonal[:3] + [
            'point 19 1 -13', 'point 19 2 -2', 'point 21 1 7', 'point 32 1 -20', 'point 38 10 -12'], draft.read_text()
        press(0x1b)
        send(0x000f)
        drag_cells((9, 15), (5, 15))  # J16 to F16: pieces 18..22, right to left
        press(ord('R'))  # Clear the stretch, keeping both diagonals
        outside = ['point 32 1 -20', 'point 38 10 -12']
        drag_profile(20, 0, -10, 6, 15, last=40, shift=True)  # One hill across all five pieces
        test_section(lambda: click(320, bounds.bottom - 50), segment=15)
        press(0x0d)
        assert draft.read_text().splitlines() == diagonal[:3] + [
            'point 19 1 6', 'point 20 1 12', 'point 20 5 15', 'point 21 1 12', 'point 22 1 6'] + outside
        press(0x1b)
        press(ord('Z'))  # One undo removes the whole hill
        send(0x000f)
        drag_profile(32, 0, 5, last=40)
        drag_profile(24, 0, 10, last=40)
        drag_profile(21, 6, 11, 13, last=40)  # Move by 7 from 6.25, keeping the fractional part
        drag_profile(16, 0, 4, 7, last=40)
        test_section(lambda: press(ord('T')), segment=15, return_key=ord('E'))
        press(0x0d)
        precise = ['little-ramp-v6'] + diagonal[1:3]
        climb = ['point 19 1 5', 'point 20 1 10', 'point 20 4 13.25', 'point 21 1 7']
        assert draft.read_text().splitlines() == precise + climb + outside, draft.read_text()
        press(0x1b)
        press(0xdd)  # From the shared join, one step right enters piece 20
        press(0x27)
        press(0x0d)
        assert 'point 20 8 13.25' in draft.read_text().splitlines(), draft.read_text()
        press(0x1b)
        press(ord('Z'))
        send(0x000f)
        click(bounds.right - 90, 30)  # Reset stretch after returning from the drive
        press(0x0d)
        assert draft.read_text().splitlines() == diagonal[:3] + outside
        press(0x1b)
        send(0x000f)
        select_cell(10, 3)  # Start a separate selection
        press(ord('Z'))  # Undo restores all five pieces and the graph selection
        press(ord('Y'))
        press(ord('Z'))
        send(0x000f)
        select_cell(7, 6, shift=True)  # Cannot extend into the jump gap
        send(0x204, 2, point_at(24, 10, 40))
        send(0x205, 0, point_at(24, 10, 40))
        press(0x0d)
        assert draft.read_text().splitlines() == precise + [climb[0]] + climb[2:] + outside
        press(0x1b)
        send(0x000f)
        select_cell(4, 9)  # E10 to C12, selected in reverse
        select_cell(2, 11, shift=True)
        drag_profile(11, 0, 9, last=33)
        drag_profile(22, -20, -15, last=33)
        drag_cells((15, 9), (15, 10))  # P10 to P11, top to bottom
        drag_profile(8, 0, -8, last=16)
        press(0x0d)
        assert draft.read_text().splitlines() == precise + ['point 8 1 -8', climb[0]] + climb[2:] + [
            'point 31 1 9', 'point 32 1 -15', 'point 38 10 -12'], draft.read_text()
        before = diagonal[:3] + ['point 8 1 -8']
        after = ['point 31 1 9', 'point 32 1 -15', 'point 38 10 -12']
        press(0x1b)
        send(0x000f)
        drag_cells((9, 15), (5, 15))
        press(ord('R'))
        send(0x000f)
        # Pull beyond the original graph. The active gesture keeps its starting scale.
        drag_profile(20, 0, 10, 20, 60, last=40, shift=True)
        press(0x0d)
        tall = ['point 19 1 56', 'point 20 1 112', 'point 20 5 140', 'point 21 1 112', 'point 22 1 56']
        assert draft.read_text().splitlines() == before + tall + after, draft.read_text()
        press(0x1b)
        send(0x000f)
        click(bounds.right - 480, 30)  # Unpin the peak, leaving the four shared joins
        press(0x0d)
        assert draft.read_text().splitlines() == before + tall[:2] + tall[3:] + after
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text().splitlines() == before + tall + after
        press(0x1b)
        press(ord('R'))
        send(0x000f)
        drag_profile(32, 0, 10, last=40)
        drag_profile(28, 5, 13, last=40)
        drag_profile(12, 0, -7, last=40)
        click(bounds.right - 390, 30)  # Unpin all on pieces 18..22
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 19 1 10'] + after, draft.read_text()
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 19 1 10', 'point 19 5 13', 'point 21 5 -7'] + after
        press(0x1b)
        press(ord('U'))
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 19 1 10'] + after
        press(0x1b)
        press(ord('R'))
        send(0x000f)
        select_cell(7, 15)
        drag_profile(4, 0, 20, 160)  # Hit the physical ceiling, height 1,000
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 20 5 960'] + after, draft.read_text()
        press(ord('R'))
        press(0x1b)
        send(0x000f)
        drag_profile(4, 16, 16)  # Click the rescaled handle without rounding its height
        press(0x25)
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 20 5 955'] + after
        press(0x1b)
        press(ord('R'))
        send(0x000f)
        drag_profile(4, 0, -60)  # Down to ground level, height 16
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 20 5 -24'] + after
        press(0x1b)
        send(0x000f)
        drag_cells((9, 15), (5, 15))
        press(ord('R'))
        send(0x000f)
        drag_profile(20, 0, 20, last=40)
        drag_profile(32, 0, -4, last=40)
        split = 56 + 16 * cell
        slot_width = (bounds.right - 32 - split + 8) // 4
        tools_y = top + 16 * cell - 20
        click(split + slot_width // 2, tools_y)  # Smooth through the peak
        press(0x0d)
        smooth = draft.read_text().splitlines()
        curve = ['point 19 1 7.03125', 'point 20 1 17.90625', 'point 20 5 20',
                 'point 21 1 17.90625', 'point 22 1 7.03125']
        assert [line for line in smooth if not line.startswith('auto ')] == (
            ['little-ramp-v6'] + before[1:] + curve + after), smooth
        assert 'auto 18 5 2.09375' in smooth
        press(ord('R'))  # Reload from disk and resume at the same stretch
        press(0x1b)
        press(ord('Z'))  # Undo the entire curve
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 19 1 -4', 'point 20 5 20'] + after
        press(0x1b)
        press(ord('S'))
        press(0x0d)
        assert draft.read_text().splitlines() == smooth
        press(0x1b)
        send(0x000f)
        click(split + 3 * slot_width // 2, tools_y)  # Flatten all five pieces
        press(0x0d)
        assert draft.read_text().splitlines() == before + after
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text().splitlines() == smooth
        press(0x1b)
        press(ord('Y'))
        send(0x000f)
        select_cell(7, 15)
        drag_profile(0, 0, 16)
        drag_profile(5, 6, 12)
        press(ord('F'))  # One piece, unequal ends
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 21 1 16'] + after
        press(0x1b)
        send(0x000f)
        select_cell(6, 7)  # Neither tool should touch the takeoff
        press(ord('S'))
        press(ord('F'))
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 21 1 16'] + after
        press(0x1b)
        send(0x000f)
        drag_cells((3, 15), (2, 11))  # D16 around the bank to C12
        press(ord('R'))
        send(0x000f)
        drag_profile(37, 0, 20, last=66, shift=True)  # A15 with D16 anchored on the right
        previous = set(drives.glob('*-native.csv'))
        press(ord('J'))
        assert check_jump(previous) == first_jump
        base = ['little-ramp-v5'] + before[1:]
        start = base + ['point 21 1 16']
        bend = ['point 25 1 5.53125', 'point 26 1 11.03125', 'point 27 1 17.25', 'point 27 5 20',
                'point 28 1 17.3125', 'point 29 1 12.96875', 'point 30 1 5.9375']
        assert draft.read_text().splitlines() == ['little-ramp-v6'] + start[1:] + bend + after[1:], draft.read_text()
        press(0x1b)
        press(ord('S'))
        press(0x0d)
        curved = draft.read_text().splitlines()
        assert 'point 27 5 20' in curved and any(row.startswith('auto 26 ') for row in curved)
        press(ord('R'))
        press(0x1b)
        send(0x000f)
        select_cell(2, 11)  # Same selection in reverse
        select_cell(3, 15, shift=True)
        press(ord('F'))
        press(0x0d)
        assert draft.read_text().splitlines() == before + ['point 21 1 16'] + after[1:]
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text().splitlines() == curved
        press(0x1b)
        press(ord('R'))
        send(0x000f)
        drag_profile(25, 0, 10, last=66)  # B16 to A15, one shared handle
        press(0x0d)
        assert draft.read_text().splitlines() == start + ['point 27 1 10'] + after[1:]
        press(0x1b)
        send(0x000f)
        select_cell(0, 14)  # A15 alone, stock banking is 19 units on each side
        press(0x25)
        press(0x25)
        press(0x25)
        press(0x0d)
        assert draft.read_text().splitlines() == start + ['point 27 1 10', 'point 27 6 -5'] + after[1:]
        press(0x1b)
        send(0x000f)
        drag_cells((9, 15), (3, 15))  # J16 to D16
        select_cell(1, 12, shift=True)  # Extend to B13, keeping J16 on the right
        for index in (103, 99, 47, 26, 0):
            send(0x200, 0, point_at(index, 0, 103))  # Hover the road without selecting or editing it
            send(0x000f)
        press(0x27)  # Raise the selected centre of B13, even with the mouse at its exit
        send(0x2a3)  # WM_MOUSELEAVE
        drag_profile(99, 0, 12, last=103)
        press(0x0d)
        kept = ['point 21 1 16', 'point 27 1 10', 'point 27 6 -5', 'point 29 8 5'] + after[1:]
        assert draft.read_text().splitlines() == base + ['point 18 5 12'] + kept
        press(0x1b)
        send(0x000f)
        drag_cells((1, 12), (9, 15))  # A fresh selection from B13 places J16 on the left
        drag_profile(4, 12, 8, last=103)
        press(0x0d)
        assert draft.read_text().splitlines() == base + ['point 18 5 8'] + kept

        # Apply Gradient edits both absolute heights in driving order. The
        # focused field follows the graph even when it runs right to left.
        user.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
        user.GetDlgItem.restype = wintypes.HWND

        def height_field(index, value=None):
            handle = user.GetDlgItem(window, 101 + index)
            assert handle, 'Missing gradient height field'
            if value is not None:
                data = ctypes.create_unicode_buffer(value)
                send(0x0c, 0, ctypes.addressof(data), handle)  # WM_SETTEXT
            data = ctypes.create_unicode_buffer(32)
            send(0x0d, len(data), ctypes.addressof(data), handle)  # WM_GETTEXT
            return data.value

        original = draft.read_text()
        press(0x1b)
        send(0x000f)
        select_cell(6, 7)  # Takeoff is not a freeform road piece
        press(ord('G'))
        assert not user.GetDlgItem(window, 101)
        drag_cells((10, 15), (4, 9))  # K16 to E10, including the bank
        click(bounds.right - 100, tools_y)
        send(0x000f)
        assert height_field(0) == '40' and height_field(1) == '40'
        height_field(0, '43')
        height_field(1, '70')
        press(ord('S'))
        press(0x1b)  # Cancel the preview
        press(0x0d)
        assert draft.read_text() == original
        press(0x1b)
        press(ord('G'))
        send(0x000f)
        height_field(0, '43')
        height_field(1, '1001')
        press(0x0d)  # Out of bounds, stay in the tool
        assert height_field(1) == '1001'
        height_field(1, '69')
        click(200, bounds.bottom - 50)  # Left-hand + belongs to End
        assert height_field(1) == '70' and height_field(0) == '43'
        send(0x000f)
        click(bounds.right - 100, 32)
        assert not user.GetDlgItem(window, 101) and draft.read_text() == original
        press(0x0d)  # Only Test Drive saves the new slope
        straight = draft.read_text()
        assert 'point 17 1 3\n' in straight and 'point 32 12 30\n' in straight
        assert 'point 27 1 18.1875\n' in straight and 'auto ' not in straight
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == original
        press(0x1b)
        press(ord('Y'))
        send(0x000f)
        drag_cells((4, 9), (10, 15))  # Same road selected in reverse
        press(ord('G'))
        send(0x000f)
        assert height_field(0) == '43' and height_field(1) == '70'
        click(bounds.right - 100, tools_y)  # Smooth transition
        press(0x0d)
        press(0x0d)
        eased = draft.read_text()
        assert 'point 17 1 3\n' in eased and 'point 32 12 30\n' in eased
        assert 'auto 17 ' in eased and eased != straight
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == straight

        # P12 starts at 234 and its penultimate handle sits at 233.
        press(0x1b)
        send(0x000f)
        select_cell(15, 11)
        drag_profile(7, -1, 4)
        press(0x0d)
        assert 'point 9 8 5\n' in draft.read_text()
        press(0x1b)
        send(0x000f)
        drag_cells((15, 9), (4, 9))  # P10 through both bends to E10
        press(ord('G'))
        send(0x000f)
        assert height_field(0) == '234' and height_field(1) == '70'
        height_field(0, '239.75')
        height_field(1, '70.25')
        press(0x0d)
        press(0x0d)
        descent = draft.read_text()
        assert descent.startswith('little-ramp-v7\n') and 'point 9 8 ' not in descent
        assert 'point 12 1 36.75\n' in descent and 'point 13 1 66\n' in descent
        assert 'point 17 1 138.25\n' in descent and 'point 32 12 30.25\n' in descent
        press(ord('R'))  # Reload the file, then return to the full stretch.
        press(0x1b)
        press(ord('G'))
        send(0x000f)
        assert height_field(0) == '239.75' and height_field(1) == '70.25'
        press(ord('S'))
        press(0x0d)
        previous = set(drives.glob('*-native.csv'))
        press(ord('J'))
        check_jump(previous)
        assert 'auto 12 ' in draft.read_text()
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == descent

        # The long way around the jump crosses the 44 / 1 numbering boundary.
        press(0x1b)
        send(0x000f)
        select_cell(9, 4)  # J5, immediately after the landing
        select_cell(5, 8, shift=True)  # F9, immediately before the takeoff
        press(ord('G'))
        send(0x000f)
        assert height_field(0) == '50' and height_field(1) == '85'
        height_field(0, '55.25')
        height_field(1, '100.875')
        press(0x0d)
        press(0x0d)
        whole = draft.read_text()
        assert whole.startswith('little-ramp-v8\n') and 'point 1 1 25.25\n' in whole
        assert 'point 37 1 5.25\n' in whole and 'point 33 12 15.875\n' in whole
        assert 'point 44 9 ' not in whole
        press(ord('R'))
        press(0x1b)
        send(0x000f)
        select_cell(15, 2)  # P3, piece 44
        for _ in range(4):
            press(0xdd)  # From the centre to the exit
        press(0x27)
        send(0x000f)
        select_cell(15, 3)  # P4, piece 1
        press(ord('G'))
        send(0x000f)
        assert height_field(0) == '70.25'
        press(0x1b)
        press(ord('Z'))
        send(0x000f)
        drag_cells((5, 8), (9, 4))  # Full road, selected in reverse
        press(ord('G'))
        send(0x000f)
        assert height_field(0) == '55.25' and height_field(1) == '100.875'
        press(ord('S'))
        press(0x0d)
        previous = set(drives.glob('*-native.csv'))
        press(ord('J'))
        check_jump(previous)
        assert 'auto 1 ' in draft.read_text()
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole

        # Move the bottom straight while sitting on D16, one of the
        # omitted cells. Its successor is now D15, still piece 25.
        press(0x1b)
        send(0x000f)
        select_cell(3, 15)
        click(100, top - 20)
        send(0x000f)
        press(ord('G'))
        send(0x000f)
        assert height_field(0) == '89.5' and height_field(1) == '90.5'
        press(0x1b)
        press(0x0d)
        moved = draft.read_text()
        assert moved.splitlines() == ['little-ramp-v9'] + whole.splitlines()[1:3] + ['bottom-row 15'] + whole.splitlines()[3:]
        press(ord('R'))
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole
        press(0x1b)
        press(ord('Y'))
        send(0x000f)
        drag_cells((10, 14), (3, 14))  # K15 to D15, eight pieces
        press(ord('G'))
        send(0x000f)
        assert height_field(0) == '81.5' and height_field(1) == '90.5'
        height_field(1, '89.5')
        press(0x0d)
        previous = set(drives.glob('*-native.csv'))
        press(ord('J'))
        check_jump(previous, shortened=1, ticks=253, segment=28)
        assert 'point 25 1 48.5\n' in draft.read_text()
        press(0x1b)
        press(ord('Z'))
        press(ord('M'))
        press(0x0d)
        assert draft.read_text() == whole
        # The handles sit in the empty squares outside the three bends.
        # Preview two valid positions before dropping outside the targets,
        # then cancel a second drag. Neither may create an undo entry.
        press(0x1b)
        send(0x000f)
        for cancel in (False, True):
            send(0x200, 0, cell_at(15, 15))
            send(0x000f)
            send(0x201, 1, cell_at(15, 15))
            for cell_pos in [(15, 14), (14, 14)]:
                send(0x200, 1, cell_at(*cell_pos))
                send(0x000f)
                assert draft.read_text() == whole
            if cancel:
                press(0x1b)
            send(0x202, 0, cell_at(14, 14) if cancel else cell_at(13, 13))
        press(0x0d)
        assert draft.read_text() == whole

        # Move each bend. Save and restart on the new grid, then return
        # to the same handle. Undo/redo keeps the entire grade intact.
        for start, end, row, column, ticks, segment in [
                ((0, 15), (2, 13), 14, 'P', 233, 25),
                ((15, 0), (13, 2), 16, 'N', 258, 27),
                ((15, 15), (14, 14), 15, 'O', 246, 26),
                ((15, 0), (14, 1), 16, 'O', 266, 29)]:
            press(0x1b)
            send(0x000f)
            drag_cells(start, end)
            press(0x0d)
            saved = ['little-ramp-v10'] + whole.splitlines()[1:3] + [
                f'bottom-row {row}', f'right-column {column}'] + whole.splitlines()[3:]
            assert draft.read_text().splitlines() == saved
            press(ord('R'))
            press(0x1b)
            press(ord('Z'))
            press(0x0d)
            assert draft.read_text() == whole
            press(0x1b)
            press(ord('Y'))
            previous = set(drives.glob('*-native.csv'))
            press(ord('J'))
            check_jump(previous, shortened=16 - row + ord('P') - ord(column), ticks=ticks, segment=segment)
            assert draft.read_text().splitlines() == saved
            press(0x1b)
            send(0x000f)
            drag_cells(end, start)
            press(0x0d)
            assert draft.read_text() == whole
        # A second drag pulls one control point with the ends held fixed.
        # Esc also works while holding the mouse.
        press(0x1b)
        send(0x000f)
        drag_cells((9, 15), (3, 15))
        press(ord('G'))
        send(0x000f)
        fixed_heights = height_field(0), height_field(1)
        press(0x1b)
        send(0x000f)
        send(0x201, 1, cell_at(6, 15))
        send(0x200, 1, cell_at(6, 12))
        send(0x000f)
        press(0x1b)
        send(0x202, 0, cell_at(6, 12))
        send(0x000f)
        drag_cells((6, 15), (6, 12))
        assert draft.read_text() == whole
        press(0x0d)  # Apply shape
        send(0x000f)
        press(ord('G'))
        send(0x000f)
        assert (height_field(0), height_field(1)) == fixed_heights
        press(0x1b)
        press(0x0d)  # Test drive
        pulled = draft.read_text()
        assert pulled.startswith('little-ramp-v13\n') and '\nbank ' in pulled
        assert 'bottom-row 16\nright-column P\n' in pulled
        assert 'to-jump RLlrSRrDD\n' in pulled
        press(ord('R'))
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole

        # Click the blue dot above the middle piece, then try dragging
        # onto the jump. A rejected drop keeps the previous preview.
        press(0x1b)
        press(ord('V'))
        send(0x000f)
        select_cell(6, 12)
        drag_cells((6, 12), (6, 7))
        press(0x0d)
        assert draft.read_text() == whole
        press(0x0d)
        assert draft.read_text() == pulled
        press(0x1b)
        press(ord('Z'))
        press(ord('Y'))
        press(0x0d)
        assert draft.read_text() == pulled
        press(0x1b)
        press(ord('Z'))
        press(ord('V'))
        send(0x000f)
        click(300, bounds.bottom - 50)  # Moving the whole stretch is explicit.
        send(0x000f)
        drag_cells((7, 15), (7, 14))
        press(0x0d)
        press(0x0d)
        assert draft.read_text() == moved
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole

        # Move stretch also works on a bend. The two pieces of the lower
        # left turn move one column right. The builder inserts a straight.
        press(0x1b)
        send(0x000f)
        drag_cells((1, 15), (0, 14))
        click(440, bounds.bottom - 50)
        send(0x000f)
        click(300, bounds.bottom - 50)
        send(0x000f)
        drag_cells((0, 14), (1, 14))
        assert draft.read_text() == whole
        click(bounds.right - 170, 30)
        send(0x000f)
        press(ord('G'))
        send(0x000f)
        bend_heights = height_field(0), height_field(1)
        press(0x1b)
        press(0x0d)
        reshaped = draft.read_text()
        assert 'to-jump SSSSSSSRSrD\n' in reshaped
        press(ord('R'))
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole
        press(0x1b)
        press(ord('Y'))
        press(ord('G'))
        send(0x000f)
        assert (height_field(0), height_field(1)) == bend_heights
        press(0x1b)
        press(0x0d)
        assert draft.read_text() == reshaped
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole

        # Capture the first fit for a precise round-trip check.
        press(0x1b)
        send(0x000f)
        drag_cells((15, 12), (15, 3))
        drag_cells((15, 8), (12, 8))
        press(0x0d)
        press(0x0d)
        first_fit = draft.read_text()
        assert 'to-grid DDrRSSSrllrSRSS\n' in first_fit
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole

        # Pull the existing straight twice, in a single reverse selection.
        # The first drag creates M9. The next must use the new road at O7,
        # while keeping M9 and O12. An interrupted drag preserves the fit.
        press(0x1b)
        send(0x000f)
        drag_cells((15, 12), (15, 3))
        drag_cells((15, 8), (12, 8))
        select_cell(14, 11)
        select_cell(14, 6)
        drag_cells((15, 3), (10, 5))  # The join is fixed.
        send(0x201, 1, cell_at(14, 6))
        send(0x200, 1, cell_at(12, 6))
        send(0x000f)
        press(0x0d)  # Cannot apply a drag in progress.
        send(0x202, 0, cell_at(12, 6))
        send(0x000f)
        send(0x201, 1, cell_at(12, 8))
        send(0x200, 1, cell_at(11, 8))
        send(0x215)  # WM_CAPTURECHANGED
        send(0x202, 0, cell_at(11, 8))
        send(0x000f)
        # Drive the unapplied shape, then use its local history. The
        # reverse selection must approach P4, not P13.
        shape_trace = test_section(lambda: click(bounds.right - 340, 30))
        press(ord('Z'))
        drag_cells((14, 6), (12, 6))
        press(0x0d)  # Apply all changes together.
        assert draft.read_text() == whole
        press(0x0d)
        shaped = draft.read_text()
        assert 'to-grid DDrRSrlSSlrSRSS\n' in shaped and '\nbank ' in shaped
        press(0x1b)
        assert test_section(lambda: press(ord('T'))) == shape_trace
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole
        # Returning a point to its original square must reproduce the
        # previous grade exactly, even after changing the number of pieces.
        press(0x1b)
        send(0x000f)
        drag_cells((15, 8), (12, 8))
        select_cell(14, 11)
        drag_cells((14, 6), (12, 6))
        drag_cells((12, 6), (14, 6))
        press(0x0d)
        press(0x0d)
        assert draft.read_text() == first_fit
        press(0x1b)
        press(ord('Z'))
        press(ord('V'))
        send(0x000f)
        drag_cells((15, 8), (12, 8))
        select_cell(14, 11)
        drag_cells((14, 6), (12, 6))
        press(0x0d)
        press(ord('Z'))
        press(ord('Y'))
        press(0x0d)
        assert draft.read_text() == shaped

        # Start from that saved road. With O12 pinned M8 cannot reach
        # N8. Removing it makes N8 available. Undo and cancel are local.
        press(0x1b)
        press(ord('V'))
        send(0x000f)
        for point in ((14, 4), (14, 11), (12, 7)):
            select_cell(*point)
        drag_cells((12, 7), (13, 7))
        press(0x0d)  # No valid reshape yet.
        drag_cells((12, 7), (11, 7))
        click(450, bounds.bottom - 50)  # Step back to all three points.
        send(0x000f)
        send(0x204, 0, cell_at(14, 11))
        press(ord('Z'))  # Restore O12 and check it still blocks N8.
        drag_cells((12, 7), (13, 7))
        press(0x0d)
        send(0x204, 0, cell_at(14, 11))
        drag_cells((12, 7), (13, 7))
        press(0x1b)
        press(0x0d)
        assert draft.read_text() == shaped
        press(0x1b)
        press(ord('V'))
        send(0x000f)
        select_cell(14, 4)
        select_cell(14, 11)
        send(0x204, 0, cell_at(14, 11))
        drag_cells((12, 7), (13, 7))
        drag_cells((13, 7), (6, 7))  # Invalid drop preserves N8.
        press(0x0d)
        assert draft.read_text() == shaped
        press(0x0d)
        assert 'to-grid DDrRSRLlrSSSSRSS\n' in draft.read_text()
        press(0x1b)
        press(ord('Z'))
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole

        # Draw uses a larger grid. Drag P4-M7-M10-P13, including a
        # backtrack and a pause halfway through the line.
        draw_cell = min(bounds.right - 416, bounds.bottom - 176) // 16

        def square(column, row):
            return (44 + column * draw_cell + draw_cell // 2) | ((102 + row * draw_cell + draw_cell // 2) << 16)

        def paint_line(*cells):
            send(0x201, 1, square(*cells[0]))
            for cell in cells[1:-1]:
                send(0x200, 1, square(*cell))
            send(0x202, 0, square(*cells[-1]))
            send(0x000f)

        press(0x1b)
        send(0x000f)
        click(580, bounds.bottom - 50)  # Draw road
        send(0x000f)
        paint_line((15, 3), (12, 6), (11, 6), (12, 6))
        before = set(drives.glob('*-native.csv'))
        press(ord('T'))  # No temporary drive from an unfinished stroke.
        assert set(drives.glob('*-native.csv')) == before
        press(0x0d)  # An unfinished line cannot be applied.
        send(0x000f)
        paint_line((12, 6), (12, 9), (15, 12))
        assert draft.read_text() == whole
        click(bounds.right - 170, 30)
        send(0x000f)
        press(0x0d)
        drawn = draft.read_text()
        assert 'to-grid DDrRSrlSSlrSRSS\n' in drawn
        assert drawn.startswith('little-ramp-v13\n') and '\nbank ' in drawn
        press(ord('R'))
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole
        press(0x1b)
        press(ord('Y'))
        press(0x0d)
        assert draft.read_text() == drawn
        press(0x1b)
        press(ord('Z'))
        press(0x0d)  # Save the original route again before drawing.
        assert draft.read_text() == whole
        press(0x1b)
        press(ord('D'))
        send(0x000f)
        # Pause at M10 and compare suggested finishes. Clicking P13 must
        # produce the same road as dragging all the way to P13 above.
        send(0x201, 1, square(15, 3))
        for point in ((12, 6), (12, 9)):
            send(0x200, 1, square(*point))
            send(0x000f)
        send(0x202, 0, square(12, 9))
        for row in (11, 12):
            send(0x200, 0, square(15, row))
            send(0x000f)
        press(0x0d)  # Hover alone cannot commit a suggested join.
        send(0x201, 1, square(15, 12))
        send(0x202, 0, square(15, 12))
        send(0x000f)
        assert draft.read_text() == whole
        press(0x0d)
        press(0x0d)
        assert draft.read_text() == drawn
        press(0x1b)
        press(ord('Z'))
        press(ord('D'))
        send(0x000f)
        # Add two fixed points on the preview and one movable point.
        # With O12 held, M8 can move to L8 but cannot move to N8.
        paint_line((15, 3), (12, 6), (12, 9), (15, 12))
        for point in ((14, 4), (14, 11), (12, 7)):
            paint_line(point, point)
        test_section(lambda: press(ord('T')))  # Keep the drawing and all three controls.
        paint_line((15, 3), (10, 5))  # The end square stays fixed.
        paint_line((12, 7), (13, 7))  # Invalid drop leaves M8 in place.
        send(0x201, 1, square(12, 7))
        send(0x200, 1, square(11, 7))
        send(0x000f)
        press(0x0d)  # Cannot apply mid-drag.
        send(0x202, 0, square(11, 7))
        send(0x000f)
        press(0x08)  # Restore M8, including all three control points.
        send(0x204, 0, square(14, 11))  # Release O12 with a right-click.
        send(0x000f)
        paint_line((12, 7), (13, 7))
        assert draft.read_text() == drawn
        press(0x0d)  # Apply the whole refined drawing as one edit.
        assert draft.read_text() == drawn
        press(0x0d)
        refined = draft.read_text()
        assert 'to-grid DDrRSRLlrSSSSRSS\n' in refined and '\nbank ' in refined
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole
        press(0x1b)
        press(ord('D'))
        send(0x000f)
        paint_line((15, 12), (12, 9), (12, 6), (15, 3))
        send(0x201, 1, square(12, 7))  # Pull the road directly, then cancel.
        send(0x200, 1, square(11, 7))
        send(0x000f)
        press(0x1b)
        send(0x202, 0, square(11, 7))
        press(0x0d)
        assert draft.read_text() == whole
        press(0x1b)
        press(ord('D'))
        send(0x000f)
        paint_line((15, 12), (12, 9), (12, 6), (15, 3))
        press(0x08)  # Step back, clear, then cancel during a new stroke.
        press(ord('C'))
        send(0x000f)
        send(0x201, 1, square(9, 15))
        send(0x200, 1, square(6, 12))
        press(0x1b)
        send(0x202, 0, square(3, 15))
        press(0x0d)
        assert draft.read_text() == whole

        # Cut at F16, then let the builder reconnect the four remaining
        # straights to E10. Preview and Cancel must not write the draft.
        press(0x1b)
        send(0x000f)
        select_cell(5, 15)
        click(440, bounds.bottom - 65)
        send(0x000f)
        click(100, bounds.bottom - 50)  # Lay pieces
        send(0x000f)
        select_cell(5, 15)
        press(0x1b)
        press(0x0d)
        assert draft.read_text() == whole
        press(0x1b)
        press(ord('B'))
        send(0x000f)
        select_cell(5, 15)
        press(ord('J'))
        send(0x000f)
        press(0x0d)
        assert draft.read_text() == whole
        press(0x0d)
        custom = draft.read_text()
        assert custom.startswith('little-ramp-v13\n') and 'to-jump SSSSrrr\n' in custom and '\nbank ' in custom
        press(ord('R'))
        press(0x1b)
        press(ord('Z'))
        press(0x0d)
        assert draft.read_text() == whole
        press(0x1b)
        press(ord('Y'))
        previous = set(drives.glob('*-native.csv'))
        press(ord('J'))
        check_jump(previous)
        assert draft.read_text() == custom

        # Lay both types of straight and a bend in a second stretch.
        press(0x1b)
        press(ord('B'))
        press(0x09)  # To grid
        press(ord('C'))
        press(ord('S'))  # Diagonal
        press(0x27)      # Right 45
        press(ord('S'))  # Straight
        press(0x08)
        send(0x000f)
        press(ord('C'))
        press(ord('S'))
        press(ord('S'))
        press(0x27)
        send(0x000f)
        click(bounds.right - 80, bounds.bottom - 160)  # Right 90
        press(ord('S'))
        press(ord('S'))
        press(ord('J'))
        send(0x000f)
        click(bounds.right - 150, 30)  # Apply road
        send(0x000f)
        select_cell(9, 15)
        press(0x27)  # Raise the middle of a newly laid straight.
        press(0x0d)
        combined = draft.read_text()
        assert 'to-jump SSSSrrr\n' in combined and 'to-grid DDrRSS' in combined
        assert 'to-grid DDrRSSSSSSSSSSSSRSS\n' not in combined and '\npoint 45 5 ' in combined
        press(ord('R'))
        press(0x1b)
        press(ord('M'))
        press(0x0d)
        assert draft.read_text() == whole
        # Hidden windows receive no timed driving frames. Repeated key
        # messages and forced repaints must not contribute to the FPS counter.
        send(0x100, 0x26, 1)
        for _ in range(12):
            send(0x100, 0x26, 0x40000001)
            send(0x000f)
        send(0x101, 0x26)
        send(0x10)  # WM_CLOSE
        assert process.wait(timeout=5) == 0
        result = json.loads(report.read_text())
        assert result['status'] == 'passed' and result['ticks'] == 0
        assert result['rendered_frames'] == 0 and result['frame_timing']['intervals'] == 0, result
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
