"""DSIL v1. All peers use the same Linux monotonic clock and network namespace."""
import json
from pathlib import Path
import socket
import struct
import time
import zlib

PLATFORMS = ("UavLowValue", "UavHighValue", "UgvWheeled", "UgvHalfTrack", "UgvTracked")
ROOT = Path(__file__).resolve().parent.parent
FIXTURE = (ROOT / "examples/decision.json").read_bytes()
STATUS, HEARTBEAT, DECISION, REVIEW = range(4)
HEADER = struct.Struct("!4sBBBBQQQHH")
HOST = "127.0.0.1"


def micros():
    return time.monotonic_ns() // 1000


def frame(kind, slot, epoch=0, seq=0, sent=0, ttl=0, data=b""):
    head = HEADER.pack(b"DSIL", 1, kind, slot, 0, epoch, seq, sent, ttl, len(data))
    return head + struct.pack("!I", zlib.crc32(head + data)) + data


def exchange(port, packet, tcp=False, timeout=1):
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM if tcp else socket.SOCK_DGRAM) as sock:
        sock.settimeout(timeout)
        sock.connect((HOST, port))
        sock.sendall(packet)
        if tcp:
            with sock.makefile("rb") as reply:
                return json.loads(reply.readline(1024))
        return json.loads(sock.recv(1024))


def status(port, slot=0, **opts):
    return exchange(port, frame(STATUS, slot), **opts)


class Client:
    """Single sequence writer per platform. Never renegotiate a session on failure."""
    def __init__(self, port, slot, tcp=False):
        self.port, self.slot, self.tcp = port, slot, tcp
        info = status(port, slot, tcp=tcp)
        self.epoch, self.seq = info["epoch"], info["seq"]

    def packet(self, kind, data=b"", *, sent=None, ttl=None):
        self.seq += 1
        ttl = (2000 if kind == DECISION else 500) if ttl is None else ttl
        return frame(kind, self.slot, self.epoch, self.seq,
                     micros() if sent is None else sent, ttl, data)

    def send(self, kind, data=b"", **opts):
        return exchange(self.port, self.packet(kind, data, **opts), self.tcp)

    def start_fixture(self):
        self.send(HEARTBEAT)
        self.send(DECISION, FIXTURE)
        return self.send(REVIEW)
