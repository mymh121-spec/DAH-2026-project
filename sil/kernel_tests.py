"""Run only in the disposable network namespace created by kernel_tests.sh."""
import socket
import struct
import subprocess
import time
from .client import Client, HOST, status, HEARTBEAT
from .harness import running


def check_can():
    # Heartbeat-only bridge. Never opens a physical interface.
    fmt = struct.Struct("=IB3x8s")
    with socket.socket(socket.AF_CAN, socket.SOCK_RAW, socket.CAN_RAW) as rx, \
            socket.socket(socket.AF_CAN, socket.SOCK_RAW, socket.CAN_RAW) as tx, running() as (port, _):
        for s in (rx, tx):
            s.bind(("vcan0",))
            s.settimeout(1)
        client = Client(port, 0)
        client.start_fixture()
        for seq in range(1, 8):
            time.sleep(0.1)
            tx.send(fmt.pack(0x101, 8, seq.to_bytes(8, "big")))
            code, size, data = fmt.unpack(rx.recv(fmt.size))
            assert (code, size, int.from_bytes(data, "big")) == (0x101, 8, seq)
            assert client.send(HEARTBEAT)["state"] == "NORMAL"
        time.sleep(0.6)
        assert status(port)["state"] == "SAFE_FALLBACK"
    print("PASS vcan0 heartbeat and loss")


def netem():
    with running() as (port, _):
        c = Client(port, 0)
        c.start_fixture()
        tc = ["tc", "qdisc"]
        subprocess.run(tc + "add dev lo root netem loss 100%".split(), check=True)
        try:
            for _ in range(7):
                with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
                    sock.sendto(c.packet(HEARTBEAT), (HOST, port))
                time.sleep(0.1)
        finally:
            subprocess.run(tc + "del dev lo root".split(), check=True)
        assert status(port)["reason"] == "HEARTBEAT_TIMEOUT"
        subprocess.run(tc + "add dev lo root netem delay 25ms duplicate 100%".split(), check=True)
        try:
            before = time.monotonic()
            c.send(HEARTBEAT)
            assert time.monotonic() - before >= 0.02
        finally:
            subprocess.run(tc + "del dev lo root".split(), check=True)
        assert status(port)["rejected"] >= 1
        assert status(port)["state"] == "SAFE_FALLBACK"
    print("PASS isolated netem loss, latency and duplication")


if __name__ == "__main__":
    netem()
    check_can()
