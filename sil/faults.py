"""End-to-end fault suite. No model, network privileges or physical device required."""
from contextlib import ExitStack
import html
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
import unittest

from .client import (Client, HOST, FIXTURE, STATUS, HEARTBEAT, DECISION,
                     REVIEW, exchange, frame, micros, status)
from .harness import DAEMON, running
from .scenario import observe, fleet


class Faults(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.port, self.proc = stack.enter_context(running())
        self.a = Client(self.port, 0)
        self.assertEqual(status(self.port)["state"], "INIT")
        self.assertFalse(status(self.port)["virtual_control_enabled"])
        self.assertEqual(self.a.start_fixture()["state"], "NORMAL")

    def held(self, response, reason=None):
        self.assertFalse(response["hardware_io_enabled"])
        self.assertFalse(response["virtual_control_enabled"])
        self.assertEqual(response["state"], "SAFE_FALLBACK")
        if reason:
            self.assertEqual(response["reason"], reason)

    def test_FI_001_loss_and_manual_recovery(self):
        time.sleep(0.6)
        self.held(status(self.port), "HEARTBEAT_TIMEOUT")
        self.held(self.a.send(HEARTBEAT))
        self.held(self.a.send(DECISION, FIXTURE))
        self.assertEqual(self.a.send(REVIEW)["state"], "NORMAL")

    def test_FI_002_corruption_and_bad_fields(self):
        raw = self.a.packet(HEARTBEAT)
        self.held(exchange(self.port, raw[:-1] + bytes([raw[-1] ^ 1])), "INVALID_FRAME")
        for body in (b"{", b'{"a":0,"a":1}', b"\xff", FIXTURE.replace(
                b'"priority"', b'"weapon_control":true,"priority"')):
            self.held(self.a.send(DECISION, body), "INVALID_DECISION")
        self.held(self.a.send(DECISION, b" " * 4097), "INVALID_FRAME")
        self.assertEqual(exchange(self.port, b"junk")["result"], "INVALID_FRAME")

    def test_FI_003_duplicate_and_reordering(self):
        earlier, later = self.a.packet(HEARTBEAT), self.a.packet(HEARTBEAT)
        self.assertEqual(exchange(self.port, later)["result"], "OK")
        for packet in [earlier, later]:
            self.assertEqual(exchange(self.port, packet)["result"], "DUPLICATE_OR_REORDERED")
        time.sleep(0.6)
        self.held(status(self.port))

    def test_FI_004_expired_and_future(self):
        self.held(self.a.send(DECISION, FIXTURE, sent=micros()-2_100_000), "STALE_OR_FUTURE")
        self.held(self.a.send(HEARTBEAT, sent=micros()+5_000_000), "STALE_OR_FUTURE")

    def test_FI_005_worker_crash_and_stall(self):
        for code in ["import os,signal; os.kill(os.getpid(),signal.SIGKILL)",
                     "import time; time.sleep(60)"]:
            self.held(observe(self.a, None, [sys.executable, "-c", code]))
            self.assertEqual(status(self.port)["state"], "SAFE_FALLBACK")

    def test_FI_006_tcp_capacity(self):
        with ExitStack() as stack:
            for _ in range(40):
                stack.enter_context(socket.create_connection((HOST, self.port), 2))
            time.sleep(0.05)
            self.assertGreater(status(self.port)["busy"], 0)
        self.assertEqual(status(self.port, tcp=True)["result"], "STATUS")

    def test_FI_007_crash_restart(self):
        old = self.a.packet(HEARTBEAT)
        self.proc.kill()
        self.proc.wait(5)
        with running(self.port):
            self.assertEqual(exchange(self.port, old)["result"], "UNKNOWN_SESSION")
            info = status(self.port)
            self.assertEqual(info["state"], "INIT")
            self.assertNotEqual(info["epoch"], self.a.epoch)
            self.assertFalse(info["virtual_control_enabled"])

    def test_FI_008_isolation(self):
        b = Client(self.port, 1, tcp=True)
        self.assertEqual(b.start_fixture()["state"], "NORMAL")
        self.held(self.a.send(DECISION, b"{}"))
        self.assertEqual(status(self.port, 1)["state"], "NORMAL")

    def test_FI_009_decision_expiry(self):
        self.a.send(DECISION, FIXTURE, ttl=100)
        time.sleep(0.16)
        self.held(self.a.send(HEARTBEAT), "DECISION_EXPIRED")

    def test_FI_010_tcp_fragmentation(self):
        packet = frame(STATUS, 0)
        with socket.create_connection((HOST, self.port), 1) as sock:
            for chunk in (packet[:5], packet[5:17], packet[17:]):
                sock.sendall(chunk)
            with sock.makefile("rb") as reply:
                self.assertEqual(json.loads(reply.readline())["state"], "NORMAL")

    def test_FI_011_replay(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "trace"
            with running(trace=path) as (port, _):
                c = Client(port, 2)
                c.start_fixture()
                time.sleep(0.6)
                self.held(status(port, 2))
                self.held(c.send(DECISION, b"{}"))
            cmd = [*DAEMON, "--replay", str(path)]
            for _ in range(2):
                subprocess.run(cmd, check=True)
            data = path.read_text()
            self.assertIn("HEARTBEAT_TIMEOUT", data)
            for altered in [data.replace("NORMAL", "INIT"), data.split("END ")[0]]:
                path.write_text(altered)
                self.assertNotEqual(subprocess.run(cmd).returncode, 0)

    def test_FI_012_fleet(self):
        with running() as (port, _):
            fleet(port, 2)
            self.assertEqual([status(port, i)["seq"] > 3 for i in range(5)], [True]*5)

    def test_FI_013_policy_veto(self):
        for unsafe in (FIXTURE.replace(b"NOMINAL", b"SAFE_FALLBACK"),
                       FIXTURE.replace(b"1.0", b"0.1"),
                       FIXTURE.replace(b'["CONTINUE"]', b"[]")):
            self.held(self.a.send(DECISION, unsafe), "POLICY_HOLD")

    def test_FI_014_monitor_offline(self):
        from .monitor import snapshot
        rows = snapshot(self.port)
        self.assertEqual([r["state"] for r in rows], ["NORMAL"] + ["INIT"] * 4)
        self.proc.kill()
        self.proc.wait(5)
        self.assertTrue(all(r["state"] == "OFFLINE" for r in snapshot(self.port)))

    def test_FI_015_pre_fault_response(self):
        delayed = micros()
        self.held(self.a.send(DECISION, b"{}"))
        self.a.send(HEARTBEAT)
        stale = self.a.send(DECISION, FIXTURE, sent=delayed)
        self.assertEqual(stale["result"], "PRE_FAULT")
        self.held(stale, "INVALID_DECISION")
        self.assertEqual(self.a.send(REVIEW)["result"], "REVIEW_DENIED")
        self.a.send(DECISION, FIXTURE)
        self.assertEqual(self.a.send(REVIEW)["state"], "NORMAL")


def main():
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(Faults)
    labels = [t.id() for t in suite]
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    failed = {test.id(): msg for test, msg in result.errors + result.failures}
    rows = "".join(f"<tr><td>{html.escape(name)}</td><td><pre>"
                   f"{html.escape(failed.get(name, 'PASS'))}</pre></td></tr>" for name in labels)
    path = Path("runtime/faults.html")
    path.parent.mkdir(exist_ok=True)
    path.write_text('<!doctype html><meta charset="utf-8"><title>SIL faults</title>'
                    '<style>body{font:16px system-ui;margin:3rem}td{border-bottom:1px solid #ccc;padding:6px}</style>'
                    f'<h1>SIL · {result.testsRun - len(failed)}/{len(labels)} passed</h1><table>{rows}</table>',
                    encoding="utf-8")
    if not result.wasSuccessful():
        raise SystemExit(1)


if __name__ == "__main__":
    main()
