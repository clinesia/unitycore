"""Exercise the Linux open.mp component through TLS on an isolated loopback server."""

import argparse
import json
import os
from pathlib import Path
import re
import socket
import ssl
import subprocess
import time
from concurrent.futures import ThreadPoolExecutor


def eventually(check, timeout=8):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = check()
        if result:
            return result
        time.sleep(0.04)
    raise AssertionError("expected event did not arrive")


def context(pki, identity="client", trust="server", version=ssl.TLSVersion.TLSv1_3):
    ctx = ssl.create_default_context(cafile=str(pki / f"{trust}-ca.pem"))
    ctx.minimum_version = ctx.maximum_version = version
    if identity:
        ctx.load_cert_chain(pki / f"{identity}.pem", pki / f"{identity}.key")
    return ctx


def connect(ctx, port, hostname="unitycore.test"):
    with socket.create_connection(("127.0.0.1", port), timeout=6) as sock:
        return ctx.wrap_socket(sock, server_hostname=hostname)


class Peer:
    def __init__(self, stream):
        self.stream = stream

    def exact(self, length):
        data = bytearray()
        while len(data) < length:
            chunk = self.stream.recv(length - len(data))
            if not chunk:
                raise EOFError("pairing session closed")
            data.extend(chunk)
        return bytes(data)

    def send(self, data):
        self.stream.sendall(len(data).to_bytes(2, "big") + data)

    def reply(self):
        length = int.from_bytes(self.exact(2), "big")
        assert 0 < length <= 16382
        return self.exact(length)

    def open(self):
        self.send(os.urandom(32))
        proof = self.reply()
        assert len(proof) == 96
        assert self.snapshot() == "pending\n"
        return proof[:16], proof[16:32].hex()

    def snapshot(self):
        self.send(b"?")
        return self.reply().decode("ascii")


def expect_closed(operation):
    try:
        operation()
    except (EOFError, ssl.SSLError, ConnectionError):
        return
    raise AssertionError("remote connection unexpectedly remained usable")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("server", type=Path, help="fresh isolated open.mp directory with the NPC regression gamemode")
    parser.add_argument("catalog", type=Path)
    parser.add_argument("session_key", type=Path)
    parser.add_argument("pki", type=Path, help="dedicated server and client test CAs and leaves")
    parser.add_argument("--port", type=int, default=17879)
    args = parser.parse_args()
    run, pki = args.server.resolve(), args.pki.resolve()
    config = json.loads((run / "config.json").read_text())
    assert config["network"]["bind"] == "127.0.0.1"
    assert config["pawn"]["main_scripts"] == ["server_pairing_loopback 1"]
    assert not config["announce"] and not config["rcon"]["enable"]
    assert not config["pawn"].get("side_scripts") and not config["pawn"].get("legacy_plugins")
    for port in (config["network"]["port"], args.port):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM if port == config["network"]["port"] else socket.SOCK_STREAM) as probe:
            probe.bind(("127.0.0.1", port))
    assert args.port != config["network"]["port"]
    env = dict(os.environ, UNITYCORE_DEV_CATALOG=str(args.catalog.resolve()),
               UNITYCORE_DEV_SESSION_KEY=str(args.session_key.resolve()),
               UNITYCORE_DEV_GAME_BIND="127.0.0.1", UNITYCORE_DEV_GAME_PORT=str(config["network"]["port"]),
               UNITYCORE_DEV_REMOTE_BIND="127.0.0.1", UNITYCORE_DEV_REMOTE_PORT=str(args.port),
               UNITYCORE_DEV_TLS_CLIENT_CA=str(pki / "client-ca.pem"),
               UNITYCORE_DEV_TLS_CERT=str(pki / "server.pem"), UNITYCORE_DEV_TLS_KEY=str(pki / "server.key"))
    log = run / "log.txt"
    start = log.stat().st_size if log.exists() else 0
    request = run / "scriptfiles/pairing-test-request.txt"
    assert not request.exists()

    def wait_log(pattern, after=start):
        def check():
            if log.exists():
                return re.search(pattern, log.read_bytes()[after:].decode("utf-8", errors="replace"))
        return eventually(check)

    def pawn(command, expected):
        offset = log.stat().st_size
        temp = request.with_suffix(".staged")
        temp.write_text(command, encoding="ascii")
        temp.replace(request)
        return wait_log(expected, offset)

    with (run / "remote-test-console.log").open("wb") as console:
        server = subprocess.Popen([str(run / "omp-server")], cwd=run, env=env, stdout=console,
                                  stderr=subprocess.STDOUT)
        try:
            wait_log(r"unitycore_pairing ready schema=2")
            for ctx, hostname in [
                (context(pki), "wrong.unitycore.test"),
                (context(pki, trust="wrong"), "unitycore.test"),
                (context(pki, identity=None), "unitycore.test"),
                (context(pki, identity="wrong"), "unitycore.test"),
                (context(pki, version=ssl.TLSVersion.TLSv1_2), "unitycore.test"),
            ]:
                def rejected():
                    with connect(ctx, args.port, hostname) as stream:
                        Peer(stream).open()
                expect_closed(rejected)
            print("PASS wrong name, wrong CA, missing or untrusted client certificate, and TLS 1.2 rejected", flush=True)

            with connect(context(pki), args.port) as expiry_stream, ThreadPoolExecutor(max_workers=1) as executor:
                expiry = Peer(expiry_stream)
                _, expired_code = expiry.open()

                def wait_for_expiry():
                    started = time.monotonic()
                    deadline = started + 65
                    while time.monotonic() < deadline:
                        try:
                            assert expiry.snapshot() == "pending\n"
                        except (EOFError, ssl.SSLError, ConnectionError):
                            assert time.monotonic() - started >= 59, 'pending TLS session closed before expiry'
                            return
                        time.sleep(0.25)
                    raise AssertionError("unpaired TLS connection did not expire")

                expire = executor.submit(wait_for_expiry)
                exercise_pairing(args.port, pki, pawn)
                expire.result(timeout=67)
                pawn("P" + expired_code, r"pair begin=1 accept=0")
                print("PASS pending code expiry over TLS", flush=True)
            temp = request.with_suffix(".staged")
            temp.write_text("X", encoding="ascii")
            temp.replace(request)
            assert server.wait(timeout=8) == 0
        finally:
            if server.poll() is None:
                server.terminate()
                server.wait(timeout=8)


def exercise_pairing(port, pki, pawn):
    with connect(context(pki), port) as stream:
        first = Peer(stream)
        first_id, first_code = first.open()
        pawn("A", r"stock=0 unknown=0 kind=0 model=0 vehicle=0 weapon=0")
        pawn("P" + first_code, r"pair begin=1 accept=1")
        assert first.snapshot() == "snapshot 1 0\n"
        pawn("A", r"stock=0 unknown=0 kind=0 model=0 vehicle=1 weapon=1")
        active = first.snapshot()
        assert active.startswith("snapshot 1 2\n") and "variant_a" in active and "weapon_a" in active
        pawn("P" + first_code, r"pair begin=1 accept=0")
        # Leave the TLS socket open and stop polling. The server must revoke the lease.
        time.sleep(5.5)
        pawn("S", r"status paired=0 control=0")
        expect_closed(first.snapshot)

    with connect(context(pki), port) as stream:
        second = Peer(stream)
        second_id, second_code = second.open()
        assert second_id != first_id and second_code != first_code
        pawn("P" + second_code, r"pair begin=1 accept=1")
        assert second.snapshot() == "snapshot 2 0\n"
        pawn("A", r"stock=0 unknown=0 kind=0 model=0 vehicle=1 weapon=1")
        assert second.snapshot().startswith("snapshot 2 2\n")
        pawn("C", r"reconnect old=(\d+) new=\1 paired=0")
        expect_closed(second.snapshot)

    with connect(context(pki), port) as stream:
        third = Peer(stream)
        _, code = third.open()
        pawn("P" + code, r"pair begin=1 accept=1")
        assert third.snapshot() == "snapshot 3 0\n"
    time.sleep(0.3)
    pawn("S", r"status paired=0 control=0")
    print("PASS scoped snapshots, unpaired gating, replay, idle interruption, fresh reconnect and both disconnect directions", flush=True)


if __name__ == "__main__":
    main()
