"""Keep the last passing and failing game checks at their original paths."""
from contextlib import contextmanager
import json
import os
import shutil
import stat
import sys


def write_json(path, value):
    temporary = path.with_suffix('.tmp')
    temporary.write_text(json.dumps(value, indent=2) + '\n', encoding='utf-8')
    temporary.replace(path)


def _retry_readonly(operation, path, error):
    # A failed Windows save test can leave a synthetic file marked read-only.
    if os.name == 'nt' and isinstance(error[1], PermissionError) and operation in (os.unlink, os.rmdir):
        flags = os.lstat(path).st_file_attributes
        if flags & stat.FILE_ATTRIBUTE_READONLY and not flags & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            os.chmod(path, stat.S_IWRITE)
            operation(path)
            return
    raise error[1]


@contextmanager
def game_check_output(root, evidence=None):
    if root.resolve() != root:
        raise ValueError(f'Game check scratch directory is redirected: {root}')
    root.mkdir(parents=True, exist_ok=True)
    # The build receipt, CTest fixtures and staged player are shared by all runs.
    # Closing the file releases the OS lock, including after a process crash.
    with (root / 'run.lock').open('a+b') as lock:
        try:
            if os.name == 'nt':
                import msvcrt
                lock.seek(0)
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as exc:
            raise RuntimeError(f'Could not lock the game check directory: {root}') from exc

        if evidence is not None:
            output = evidence.resolve()
            if output.is_relative_to(root) or output.is_relative_to(root.parent / 'Release'):
                raise ValueError('Choose an evidence directory outside rotating game and CTest output')
            output.mkdir(parents=True, exist_ok=True)
            if any(output.iterdir()):
                raise ValueError(f'Evidence directory must be new or empty: {output}')
            print(f'Game check evidence: {output}', file=sys.stderr)
            yield output
            return

        # The third slot is available while both a pass and a failure are retained.
        slots = ('run-1', 'run-2', 'run-3')
        index = root / 'runs.json'
        retained = json.loads(index.read_text(encoding='utf-8')) if index.exists() else {}
        if (not isinstance(retained, dict) or not retained.keys() <= {'passed', 'failed'}
                or any(slot not in slots for slot in retained.values())):
            raise ValueError(f'Invalid game check index: {index}')
        slot = next(name for name in slots if name not in retained.values())
        output = root / slot

        def clear_slot(name):
            path = root / name
            if path.resolve() != path:
                raise ValueError(f'Refusing to clear a redirected game check directory: {path}')
            if path.exists():
                shutil.rmtree(path, onerror=_retry_readonly)

        # A hard stop may have left an unpublished or superseded run on disk.
        for name in slots:
            if name not in retained.values():
                clear_slot(name)
        output.mkdir()
        print(f'Game check output: {output}', file=sys.stderr)
        status = 'failed'
        try:
            yield output
            status = 'passed'
        finally:
            previous = retained.get(status)
            retained[status] = slot
            write_json(index, retained)
            if previous:
                clear_slot(previous)
