"""Exercise the native Host and Join tools on ephemeral loopback ports."""
import argparse
import socket
import struct
import subprocess
import threading
from contextlib import contextmanager
from pathlib import Path

ADDRESS = "127.0.0.1"
HEADER = struct.Struct("<4sIIIQ")


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


@contextmanager
def process(executable, role, port, pack, preset):
    args = [executable, role, ADDRESS, str(port), pack, preset, "--check"]
    with subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, text=True,
                          stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW) as child:
        timer = threading.Timer(15, child.kill)
        timer.start()
        try:
            yield child
        finally:
            timer.cancel()
            if child.poll() is None:
                child.kill()


@contextmanager
def host(args):
    with process(args.host, "host", 0, args.pack, "original") as child:
        line = child.stdout.readline().split()
        check(len(line) == 3 and line[:2] == ["listening", ADDRESS], f"Listen failed: {line}")
        yield child, int(line[2])


def outcome(child, error=None):
    output = child.stdout.read().strip()
    status = child.wait(timeout=10)
    if error:
        check(status == 1 and error in output and "connected " not in output,
              f"Expected refusal {error!r}, got {status}: {output}")
        return
    fields = output.split()
    check(status == 0 and len(fields) == 6 and fields[0] == "connected"
          and fields[3:] == ["original", "modern", "verified"], f"Failed to pair: {output}")
    return int(fields[1]), fields[2]


def direct(args):
    with host(args) as (first, port):
        with process(args.guest, "join", port, args.alternate, "modern") as second:
            session, first_role = outcome(first)
            other, second_role = outcome(second)
            check(session == other and session and (first_role, second_role) == ("P1", "P2"),
                  "Peers did not agree on roles and session")
            return session


def read_exact(stream, size):
    data = bytearray()
    while len(data) < size:
        part = stream.recv(size - len(data))
        check(part, "Unexpected disconnect")
        data.extend(part)
    return data


def frame(stream, expected):
    header = read_exact(stream, HEADER.size)
    magic, version, kind, length, session = HEADER.unpack(header)
    check((magic, version, kind) == (b"SCRL", 1, expected) and length <= 108, f"Bad frame {kind}")
    return header + read_exact(stream, length)


def mismatch(args, phase, offset, error):
    # Relay one handshake between the two real peers, changing a single
    # field in Hello, Offer or Confirm. Both sides must see the refusal.
    with host(args) as (first, port), socket.socket() as listener:
        listener.bind((ADDRESS, 0))
        listener.listen(1)
        listener.settimeout(10)
        with process(args.guest, "join", listener.getsockname()[1], args.alternate, "modern") as second:
            guest, _ = listener.accept()
            with guest, socket.create_connection((ADDRESS, port), timeout=10) as server:
                guest.settimeout(10)
                for step in range(1, phase + 1):
                    source, target = (guest, server) if step % 2 else (server, guest)
                    packet = frame(source, step)
                    if step == phase:
                        packet[offset] ^= 0x40
                    # Present header and body in fragments.
                    target.sendall(packet[:9])
                    target.sendall(packet[9:])
                source.sendall(frame(target, 5))
                target.shutdown(socket.SHUT_WR)
                outcome(first, error)
                outcome(second, error)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", required=True, type=Path)
    parser.add_argument("--guest", type=Path)
    parser.add_argument("--pack", required=True, type=Path)
    parser.add_argument("--alternate", type=Path)
    args = parser.parse_args()
    if not args.pack.is_file():
        print("Skipping LAN handshake tests, primary import unavailable")
        return 77
    args.guest = args.guest or args.host
    if not args.alternate or not args.alternate.is_file():
        args.alternate = args.pack

    check(direct(args) != direct(args), "Reused session ID")
    for phase, offset, error in [
        (1, 0, "Invalid LAN frame"), (1, 4, "Incompatible LAN protocol"),
        (1, 8, "Invalid LAN frame"), (1, 15, "Invalid LAN frame"),
        (1, 16, "Invalid session ID"), (1, 24, "Invalid peer role"),
        (1, 28, "Incompatible race rules"), (1, 32, "Incompatible game data"),
        (1, 40, "Invalid control preset"), (2, 24, "Invalid peer role"),
        (2, 28, "Incompatible race rules"), (2, 32, "Incompatible game data"),
        (2, 48, "Different initial race state"), (2, 52, "Different initial race state"),
        (2, 100, "Incompatible race simulation"), (3, 105, "Incompatible race simulation"),
        (3, 16, "Invalid session ID"), (3, 40, "Different initial race state"),
    ]:
        try:
            mismatch(args, phase, offset, error)
        except Exception as exc:
            raise RuntimeError(f"Handshake phase {phase}, byte {offset}, expected {error}") from exc

    with host(args) as (first, port), socket.create_connection((ADDRESS, port), timeout=10) as client:
        client.sendall(b"SCRL")
        client.shutdown(socket.SHUT_WR)
        outcome(first, "Peer disconnected")
    with host(args) as (first, port), socket.create_connection((ADDRESS, port), timeout=10) as client:
        client.sendall(b"SCRL")
        outcome(first, "LAN deadline expired")
    print("Host, Join, fresh sessions, mixed presets, both refusal paths, disconnect and deadline passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
