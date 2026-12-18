"""Launch a disposable loopback daemon under test, optionally via qemu-user."""
from contextlib import contextmanager
import os
import shlex
import socket
import subprocess
import time

from .client import HOST, status

DAEMON = shlex.split(os.getenv("DAHD", "build/dahd"))


def free_port():
    with socket.socket() as sock:
        sock.bind((HOST, 0))
        return sock.getsockname()[1]


@contextmanager
def running(port=None, trace=None):
    port = port or free_port()
    cmd = [*DAEMON, str(port)] + ([str(trace)] if trace else [])
    with subprocess.Popen(cmd) as proc:
        try:
            for _ in range(100):
                if proc.poll() is not None:
                    raise RuntimeError(f"daemon startup failed ({proc.returncode})")
                try:
                    status(port, timeout=0.1)
                    break
                except OSError:
                    time.sleep(0.025)
            else:
                raise TimeoutError("daemon not ready")
            yield port, proc
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    rc = proc.wait(5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    raise
                if rc:
                    raise RuntimeError(f"daemon exited with {rc}")
