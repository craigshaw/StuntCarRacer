"""Exercise the native Host and Join tools on ephemeral loopback ports."""
import argparse
import socket
import struct
import subprocess
import threading
import time
from contextlib import contextmanager
from pathlib import Path

ADDRESS = "127.0.0.1"
HEADER = struct.Struct("<4sIIIQ")


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


@contextmanager
def process(executable, role, port, pack, preset, setup=False, advertise=False):
    args = [executable, role, ADDRESS, str(port), pack, preset]
    if setup:
        args.extend(["--setup", "Alpha" if role == "host" else "Bravo"])
    if advertise:
        args.append("--advertise")
    args.append("--check")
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
def host(args, setup=False, advertise=False):
    with process(args.host, "host", 0, args.pack, "original", setup, advertise) as child:
        line = child.stdout.readline().split()
        check(len(line) == 3 and line[:2] == ["listening", ADDRESS], f"Listen failed: {line}")
        yield child, int(line[2])


def outcome(child, error=None, setup=False):
    output = child.stdout.read().strip()
    status = child.wait(timeout=10)
    if error:
        forbidden = "confirmed " if setup else "connected "
        check(status == 1 and error in output and not any(line.startswith(forbidden) for line in output.splitlines()),
              f"Expected refusal {error!r}, got {status}: {output}")
        return
    if setup:
        check("confirmed 3 0 0 Alpha / Bravo" in output, f"Unexpected fixture: {output}")
        expected = "confirmed 3 0 0 Alpha / Bravo\nscored 3 11\nscored 5 10"
        check(expected in output, f"Unexpected result or rematch: {output}")
        output = output.replace(expected, "")
    fields = output.split()
    check(status == 0 and len(fields) == 6 and fields[0] == "connected"
          and fields[3:] == ["original", "modern", "verified"], f"Failed to pair: {output}")
    return int(fields[1]), fields[2]


def direct(args, setup=False):
    with host(args, setup) as (first, port):
        with process(args.guest, "join", port, args.alternate, "modern", setup) as second:
            session, first_role = outcome(first, setup=setup)
            other, second_role = outcome(second, setup=setup)
            check(session == other and session and (first_role, second_role) == ("P1", "P2"),
                  "Peers did not agree on roles and session")
            return session


def discovery(args):
    with host(args, advertise=True) as (first, port):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
            udp.bind((ADDRESS, 0))
            with subprocess.Popen([args.guest, "find", ADDRESS], stdout=subprocess.PIPE, text=True,
                                  creationflags=subprocess.CREATE_NO_WINDOW) as find:
                # Malformed, obsolete and zero-port adverts must be ignored.
                for _ in range(5):
                    for packet in (b"SCRL", struct.pack("!4sIH", b"SCRL", 4, 1234),
                                   struct.pack("!4sIH", b"SCRL", 5, 0), bytes(11)):
                        udp.sendto(packet, (ADDRESS, 28601))
                    time.sleep(.05)
                output, _ = find.communicate(timeout=5)
                check(find.returncode == 0 and output.strip() == f"found {ADDRESS} {port}",
                      f"Incorrect discovery result {output}")
        with process(args.guest, "join", port, args.alternate, "modern") as second:
            check(outcome(first)[0] == outcome(second)[0], "Advertised session failed verification")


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
    check((magic, version, kind) == (b"SCRL", 5, expected) and length <= 120, f"Bad frame {kind}")
    return header + read_exact(stream, length)


@contextmanager
def relay(args, setup=False):
    with host(args, setup) as (first, port), socket.socket() as listener:
        listener.bind((ADDRESS, 0))
        listener.listen(1)
        listener.settimeout(10)
        with process(args.guest, "join", listener.getsockname()[1], args.alternate, "modern", setup) as second:
            guest, _ = listener.accept()
            with guest, socket.create_connection((ADDRESS, port), timeout=10) as server:
                guest.settimeout(10)
                yield first, second, server, guest


def mismatch(args, phase, offset, error):
    # Relay one handshake between the two real peers, changing a single
    # field in Hello, Offer or Confirm. Both sides must see the refusal.
    with relay(args) as (first, second, server, guest):
        for step in range(1, phase + 1):
            source, target = (guest, server) if step % 2 else (server, guest)
            packet = frame(source, step)
            if step == phase:
                packet[offset] ^= 0x40
            target.sendall(packet[:9])
            target.sendall(packet[9:])
        source.sendall(frame(target, 5))
        target.shutdown(socket.SHUT_WR)
        outcome(first, error)
        outcome(second, error)


def setup_mismatch(args, phase, offset, change, error):
    with relay(args, setup=True) as (first, second, server, guest):
        for step in range(1, 5):
            source, target = (guest, server) if step % 2 else (server, guest)
            target.sendall(frame(source, step))
        # Identity and initial snapshot, then three command/snapshot pairs
        # for Single Race, review, and both Ready. Only the host sends Start.
        for step, kind in enumerate((9, 11, 10, 11, 10, 11, 10, 11, 12)):
            if kind == 12:
                source, target = server, guest
            else:
                source, target = guest, server
                guest.sendall(frame(server, kind))
            packet = frame(source, kind)
            if step == phase:
                packet[HEADER.size + offset] ^= change
            target.sendall(packet)
            if step == phase:
                break
        source.sendall(frame(target, 5))
        outcome(first, error, setup=True)
        outcome(second, error, setup=True)


def race_mismatch(args, fault, error):
    """Relay a quick retirement, stopping at the first expected refusal."""
    with relay(args, setup=True) as (first, second, server, guest):
        def both(kind):
            host_packet, guest_packet = frame(server, kind), frame(guest, kind)
            guest.sendall(host_packet)
            server.sendall(guest_packet)

        def refuse(target, packet, scores):
            source = guest if target is server else server
            target.sendall(packet)
            source.sendall(frame(target, 5))
            for child in first, second:
                output = child.stdout.read()
                check(child.wait(timeout=10) == 1 and error in output and output.count("scored ") == scores
                      and "verified" not in output, f"Unexpected outcome for {fault}: {output}")

        for kind in range(1, 5):
            source, target = (guest, server) if kind % 2 else (server, guest)
            target.sendall(frame(source, kind))
        for kind in (9, 11, 10, 11, 10, 11, 10, 11):
            both(kind)
        guest.sendall(frame(server, 12))
        server.sendall(frame(guest, 13))

        first_input = None
        while True:
            command = frame(guest, 8)
            if first_input is None:
                first_input = command
            elif fault == "duplicate input":
                return refuse(server, first_input, 0)
            if fault == "wrong seat":
                command[HEADER.size + 12] ^= 1
                return refuse(server, command, 0)
            server.sendall(command)
            ordered = frame(server, 14)
            if fault == "altered echo":
                ordered[HEADER.size + 16] ^= 1
                return refuse(guest, ordered, 0)
            guest.sendall(ordered)
            local, remote = frame(server, 15), frame(guest, 15)
            server.sendall(remote)
            if fault == "checkpoint":
                local[HEADER.size + 16] ^= 1
                return refuse(guest, local, 0)
            guest.sendall(local)
            if struct.unpack_from("<I", local, HEADER.size + 48)[0]:
                break
        result = frame(server, 16)
        if fault in ("score", "total"):
            result[HEADER.size + (32 if fault == "score" else 48)] ^= 1
            return refuse(guest, result, 0)
        guest.sendall(result)
        ack = frame(guest, 17)
        if fault == "acknowledgement":
            ack[HEADER.size + 8] ^= 1
            return refuse(server, ack, 0)
        server.sendall(ack)
        commit = frame(server, 18)
        if fault == "commit":
            commit[HEADER.size + 16] ^= 1
            return refuse(guest, commit, 0)
        guest.sendall(commit)
        server.sendall(frame(guest, 21))
        guest.sendall(frame(server, 19))
        vote = frame(guest, 19)
        if fault == "duplicate result":
            return refuse(server, commit, 1)
        if fault == "stale vote":
            vote[HEADER.size] ^= 1
            return refuse(server, vote, 1)
        server.sendall(vote)
        both(20)
        both(11)
        for kind in (10, 11, 10, 11):
            both(kind)
        guest.sendall(frame(server, 12))
        server.sendall(frame(guest, 13))
        frame(guest, 8)
        check(fault == "previous race", "Unknown fault")
        refuse(server, first_input, 1)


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

    check(direct(args) != direct(args, setup=True), "Reused session ID")
    discovery(args)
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

    for phase, offset, change, error in [
        (0, 4, 1, "Invalid driver name or seed"),
        (0, 8, 0x40, "Invalid driver name or seed"),
        (2, 12, 5, "Invalid or stale setup command"),  # guest tried to navigate
        (4, 12, 8, "Invalid or stale setup command"),  # Ready before review
        (6, 0, 1, "Invalid or stale setup command"),   # wrong round
        (6, 4, 1, "Invalid or stale setup command"),   # previous settings revision
        (6, 8, 1, "Invalid or stale setup command"),   # wrong seat
        (7, 20, 1, "Different race settings"),         # readiness
        (7, 24, 1, "Different race settings"),         # track
        (7, 28, 1, "Different race settings"),         # league
        (7, 32, 1, "Different race settings"),         # controls
        (7, 36, 1, "Different race settings"),         # damage
        (7, 40, 1, "Different race settings"),         # seed
        (7, 44, 1, "Different race settings"),         # name
        (7, 96, 1, "Different race settings"),         # actual starting grid
        (8, 0, 1, "Unconfirmed race start"),           # wrong start revision
        (8, 4, 1, "Unconfirmed race start"),           # wrong start checksum
    ]:
        try:
            setup_mismatch(args, phase, offset, change, error)
        except Exception as exc:
            raise RuntimeError(f"Setup phase {phase}, offset {offset}, expected {error}") from exc

    for fault, error in [
        ("duplicate input", "Invalid numbered input"), ("wrong seat", "Invalid numbered input"),
        ("altered echo", "Invalid numbered input"), ("checkpoint", "Race state differs"),
        ("score", "Race result differs"), ("acknowledgement", "Race result differs"),
        ("commit", "Race result differs"), ("total", "Race result differs"),
        ("duplicate result", "Invalid LAN frame"), ("stale vote", "Invalid or stale rematch vote"),
        ("previous race", "Invalid numbered input"),
    ]:
        race_mismatch(args, fault, error)

    with host(args) as (first, port), socket.create_connection((ADDRESS, port), timeout=10) as client:
        client.sendall(b"SCRL")
        client.shutdown(socket.SHUT_WR)
        outcome(first, "Peer disconnected")
    with host(args) as (first, port), socket.create_connection((ADDRESS, port), timeout=10) as client:
        client.sendall(b"SCRL")
        outcome(first, "LAN deadline expired")
    print("Host, Join, setup, race checks, results, rematch, refusals, disconnect and deadline passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
