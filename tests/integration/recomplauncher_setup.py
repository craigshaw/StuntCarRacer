"""Exercise Easy Setup through the GUI executable's actual redirected pipe."""
from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/support'))
from test_paths import temporary_directory


def check(executable, adf, install):
    profile = json.loads((ROOT / 'recomplauncher.json').read_text(encoding='utf-8'))
    setup = profile['prepare']
    player = install / setup['program'][0]
    shutil.copyfile(executable, player)
    data = install / 'test folder ü' / 'recompdata'
    settings = data / 'settings.ini'
    pack = Path(setup['done'][0].replace('{data}', str(data)))
    source = install / 'Disk = 1 車.adf'

    def run(disk=None, success=True):
        args = [arg.replace('{data}', str(data)).replace('{input:game}', str(disk))
                for arg in setup['args'] if disk or '{input:game}' not in arg]
        result = subprocess.run([player, *args], cwd=install, timeout=8, capture_output=True, encoding='utf-8')
        assert (result.returncode == 0) == success, result
        assert not (install / 'data').exists()
        return result.stdout

    original = adf.read_bytes()
    assert any(row['size'] == len(original) and row['crc32'] == f'{zlib.crc32(original):08x}'
               for row in profile['inputs'][0]['dumps'])
    source.write_bytes(original)
    assert 'progress 1 ' in run(source)
    assert source.read_bytes() == original
    content = pack.read_bytes()
    assert json.loads(Path(str(pack) + '.json').read_text())['source']['filename'] == source.name
    lines = settings.read_text().splitlines()
    assert lines[0] == 'SCR display 13'
    values = dict(line.split('=', 1) for line in lines[1:])
    for row in profile['settings']:
        assert row['defaults'] == {row['id']: values[row['id']]}

    source.write_bytes(bytes(len(original)))
    assert 'wrong-input game ' in run(source, False)
    assert pack.read_bytes() == content
    source.unlink()
    settings.write_text('aspect=21x9\ninterpolate=1\ntranslucent-roll-cage=0\n', encoding='utf-8')
    assert 'progress 1 Already built' in run()
    assert 'aspect=21x9\n' in settings.read_text() and 'interpolate=1\n' in settings.read_text()
    assert 'translucent-roll-cage=0\n' in settings.read_text()
    pack.write_bytes(b'damaged')
    assert 'wrong-input' not in run(success=False)
    source.write_bytes(original)
    assert 'progress 1 ' in run(source) and pack.read_bytes() == content

    # Use an unrelated working directory and the real Windows environment.
    other = install / 'different folder 車'
    env = dict(os.environ, RECOMPLAUNCHER_DATA=str(other))
    subprocess.run([player, '--prepare', f'--adf={source}'], env=env, cwd=data,
                   timeout=8, check=True, capture_output=True)
    assert (other / pack.relative_to(data)).read_bytes() == content
    other_settings = other / 'settings.ini'
    other_settings.write_text('aspect=auto\n', encoding='utf-8')
    subprocess.run([player, '--prepare', '--data-dir', data], env=env, cwd=data,
                   timeout=8, check=True, capture_output=True)
    assert other_settings.read_text() == 'aspect=auto\n'
    assert not (install / 'data').exists()


if __name__ == '__main__':
    fixture = Path(sys.argv[2])
    if not fixture.is_file():
        sys.exit(77)
    with temporary_directory('recomplauncher') as folder:
        check(Path(sys.argv[1]), fixture, Path(folder))
