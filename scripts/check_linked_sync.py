"""Compare two isolated native races with a pipe relay or direct LAN inputs."""
import argparse
import csv
import hashlib
import json
import shutil
import subprocess
import tempfile
import threading
from contextlib import ExitStack, contextmanager
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/windows"
ASSETS = ROOT / "analysis/assets"
DOMAINS = ("match", "P1 memory", "P1 driver", "P2 memory", "P2 driver")
RESULT = ("exit", "outcome", "winner", "fastest", "points1", "points2", "contacts",
          "restarts1", "updates1", "restarts2", "updates2", "draws")


class Fault(NamedTuple):
    exchange: int
    sender: int
    domain: str


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def replay(name, count):
    path = ROOT / "tests/replays/link" / (name + ".csv")
    with path.open(newline="", encoding="ascii") as stream:
        reader = csv.reader(stream)
        if next(reader) != ["exchange", "first", "second"]:
            raise ValueError(f"Unexpected header in {path}")
        rows = []
        for n, row in enumerate(reader):
            index, first, second = map(int, row)
            if index != n or not (0 <= first <= 31 and 0 <= second <= 31):
                raise ValueError(f"Invalid controls in {path} at {n}")
            rows.append((first, second))
        if len(rows) != count:
            raise ValueError(f"Expected {count} exchanges in {path}")
        return rows


@contextmanager
def peer(executable, pack, root, seat, track, rows, port):
    assets = root / "assets"
    assets.mkdir(parents=True)
    shutil.copyfile(pack, assets / "stunt-car-racer.scr-assets")
    (root / "controls.txt").write_text(
        "".join(f"{n} {row[seat]}\n" for n, row in enumerate(rows)), encoding="ascii")
    # LAN guests learn the circuit solely through the shared menu.
    command = [str(executable), str(seat), str(0 if port is not None and seat else track)]
    if port is not None:
        command.append(str(port))
    with subprocess.Popen(command, cwd=root,
                          stdin=subprocess.DEVNULL if port is not None else subprocess.PIPE,
                          stdout=subprocess.PIPE, text=True,
                          encoding="ascii", creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)) as child:
        timeout = threading.Timer(240, child.kill)
        timeout.start()
        try:
            yield child
        finally:
            timeout.cancel()
            if child.poll() is None:
                child.kill()


def read(child, count, stage):
    parts = child.stdout.readline().split()
    if len(parts) != count:
        raise RuntimeError(f"PID {child.pid} at {stage}: expected {count} fields, got {parts}")
    return parts


def compare(children, rows, fault, lan):
    transcript = hashlib.sha256()
    for n in range(len(rows) + 1):
        checkpoints = []
        for seat, child in enumerate(children):
            index, mask, *digest = map(int, read(child, 7, n))
            expected = rows[n][seat] if n < len(rows) else -1
            if (index, mask) != (n, expected):
                raise RuntimeError(f"P{seat+1} at {n}: expected input {expected}, got {index} {mask}")
            checkpoints.append((mask, digest))
        left, right = (entry[1] for entry in checkpoints)
        for domain, a, b in zip(DOMAINS, left, right):
            if a != b:
                if fault and (n, domain) == (fault.exchange + 1, fault.domain):
                    return {"detected_after": n, "domain": domain}
                raise RuntimeError(f"After {n} exchanges, {domain} differs: {a:016x} vs {b:016x}")
        transcript.update((" ".join(map(str, [n, *left])) + "\n").encode("ascii"))
        if n == len(rows):
            break
        if lan:
            continue  # The controller observes only. Both input pipes are closed.

        # Forward only the remote driver's numbered input. Neither process
        # receives any state from the other to correct or conceal a mismatch.
        for seat, child in enumerate(children):
            remote = checkpoints[1 - seat][0]
            if fault and n == fault.exchange and seat != fault.sender:
                remote ^= 1
            child.stdin.write(f"{n} {remote}\n")
            child.stdin.flush()
    if fault:
        raise RuntimeError(f"Missed injected divergence at {fault.exchange}")

    results = []
    for child in children:
        tag, *values = read(child, len(RESULT) + 1, "finish")
        if tag != "result":
            raise RuntimeError(f"PID {child.pid} did not finish exactly once")
        results.append(dict(zip(RESULT, map(int, values))))
    draws = [result.pop("draws") for result in results]
    count = len(rows)
    if draws != [count, count - (count + 2) // 3]:
        raise RuntimeError(f"Unexpected presentation counts: {draws}")
    if results[0] != results[1]:
        raise RuntimeError(f"Different finishes: {results}")
    return {"exchanges": count, "checkpoints": count + 1, "trace_sha256": transcript.hexdigest(),
            "draws": draws, "result": results[0]}


def run(output, executables, packs, name, rows, expected=None, track=0, fault=None, cross=False, lan=False):
    with tempfile.TemporaryDirectory(dir=output) as tmp, ExitStack() as stack:
        children = []
        port = 0 if lan else None
        for i, (exe, pack) in enumerate(zip(executables, packs)):
            child = stack.enter_context(peer(exe, pack, Path(tmp) / str(i), i, track, rows, port))
            children.append(child)
            if lan and i == 0:
                tag, number = read(child, 2, "listen")
                if tag != "listening" or not 0 < int(number) <= 65535:
                    raise RuntimeError("Invalid LAN listener")
                port = int(number)
        builds = []
        ids = []
        for seat, child in enumerate(children):
            tag, pid, role, build, *session = read(child, 5 if lan else 4, "startup")
            if (tag, int(pid), int(role)) != ("ready", child.pid, seat):
                raise RuntimeError(f"Invalid peer handshake for seat {seat}")
            builds.append(build)
            if lan:
                ids.append(int(session[0]))
        if lan and (not ids[0] or ids[0] != ids[1]):
            raise RuntimeError(f"LAN session IDs differ: {ids}")
        if children[0].pid == children[1].pid:
            raise RuntimeError("Expected two independent processes")
        if cross and set(builds) != {"Release", "Debug"}:
            raise RuntimeError(f"Expected Release and Debug peers, got {builds}")
        if lan:
            revisions = []
            for attempt in range(2):
                starts = [read(child, 2, "fixture") for child in children]
                if starts[0] != starts[1] or starts[0][0] != "fixture":
                    raise RuntimeError(f"Different fixture IDs: {starts}")
                revisions.append(int(starts[0][1]))
                race = compare(children, rows, None, True)
                if attempt == 0:
                    report = race
                elif race != report or revisions[1] != revisions[0] + 2:  # Track selection, then review
                    raise RuntimeError(f"Rematch differed: {revisions}, {race} vs {report}")
            report.update(session=str(ids[0]), port=port, revisions=revisions, rematch_verified=True)
        else:
            report = compare(children, rows, fault, False)
        if not fault:
            for child in children:
                if child.wait(timeout=10) or child.stdout.read():
                    raise RuntimeError(f"PID {child.pid} did not finish exactly once per race")
        if expected and not expected.items() <= report["result"].items():
            raise RuntimeError(f"{name}: unexpected race result {report['result']}, expected {expected}")
        print(f"{name} ({'/'.join(builds)}) {report}", flush=True)
        return dict(report, builds=builds, pids=[child.pid for child in children],
                    inputs_sha256=hashlib.sha256(bytes(mask for row in rows for mask in row)).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--peer", type=Path, default=BUILD / "Release/native_linked_peer.exe")
    parser.add_argument("--guest", type=Path, help="second executable, defaults to --peer")
    parser.add_argument("--lan", action="store_true", help="exchange controls directly over TCP loopback")
    parser.add_argument("--pack", type=Path, default=ASSETS / "stunt-car-racer.scr-assets")
    parser.add_argument("--alternate", type=Path, default=ASSETS / "stunt-car-racer-woodpecker.scr-assets")
    parser.add_argument("--require-cross", action="store_true",
                        help="require both imports and a Release/Debug pair")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    output = (args.output or BUILD / "test-output" / ("lan-sync" if args.lan else "linked-sync")).resolve()
    output.mkdir(parents=True, exist_ok=True)
    receipt = output / "report.json"
    receipt.write_text('{"status":"incomplete"}\n', encoding="ascii")
    if not args.require_cross and not args.pack.is_file():
        print(f"Skipping linked replay, missing {args.pack}")
        return 77
    if not args.require_cross and not args.alternate.is_file():
        print("Alternate import unavailable, testing the primary import on both peers")
        args.alternate = args.pack

    executables = [path.resolve() for path in (args.peer, args.guest or args.peer)]
    packs = [args.pack, args.alternate]
    peers = [dict(executable_sha256=sha256(exe), pack_sha256=sha256(pack))
             for exe, pack in zip(executables, packs)]
    if args.require_cross and peers[0]["pack_sha256"] == peers[1]["pack_sha256"]:
        raise RuntimeError("Expected two different asset imports")
    finish = replay("little-ramp", 1614)
    races = {}
    for name, rows, track, expected in [
        ("little-ramp", finish, 0, dict(outcome=64, winner=11, fastest=10, points1=2, points2=1,
                                       restarts1=1, restarts2=1, updates1=1612, updates2=1612)),
        ("wreck", replay("wreck", 788), 0, dict(outcome=0, contacts=38, updates1=786, updates2=786)),
        ("draw-bridge", [(5 if n >= 160 else 1, 2) for n in range(444)], 5,
         dict(outcome=0, restarts1=2, restarts2=1, updates1=440, updates2=442)),
    ]:
        races[name] = run(output, executables, packs, name, rows, dict(expected, exit=2), track,
                          cross=args.require_cross, lan=args.lan)
    if args.lan:
        if len({race["session"] for race in races.values()}) != len(races):
            raise RuntimeError("Reused LAN session ID")
    else:
        for fault in (Fault(0, 1, "P2 driver"), Fault(165, 0, "P1 memory")):
            name = f"alter-input-{fault.exchange}"
            races[name] = run(output, executables, packs, name, finish, fault=fault,
                              cross=args.require_cross)
    report = dict(status="passed", transport="tcp" if args.lan else "pipes", peers=peers,
                  script_sha256=sha256(Path(__file__)), races=races)
    receipt.write_text(json.dumps(report, indent=2) + "\n", encoding="ascii")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
