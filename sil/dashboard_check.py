"""Smoke-test the actual browser view in CI with synthetic state changes."""
from http.server import HTTPServer
from pathlib import Path
import subprocess
import threading

from .client import Client, HOST, DECISION
from .harness import running
from .monitor import Dashboard


def main():
    with running() as (port, _), HTTPServer((HOST, 0), Dashboard) as http:
        http.port = port
        c = Client(port, 0)
        c.start_fixture()
        c.send(DECISION, b"{}")
        thread = threading.Thread(target=http.serve_forever, daemon=True)
        thread.start()
        try:
            out = Path("runtime/dashboard.png").resolve()
            out.parent.mkdir(exist_ok=True)
            args = ["google-chrome", "--headless", "--disable-gpu", "--window-size=1250,910",
                    "--virtual-time-budget=2500", f"http://{HOST}:{http.server_port}/"]
            page = subprocess.check_output([*args, "--dump-dom"], timeout=30, text=True)
            if not all(s in page for s in ("UgvTracked", "UavLowValue", "INVALID_DECISION")):
                raise RuntimeError("live status did not render")
            subprocess.run([*args, f"--screenshot={out}"], timeout=30, check=True)
            if out.stat().st_size < 2000:
                raise RuntimeError("empty dashboard")
        finally:
            http.shutdown()
            thread.join()


if __name__ == "__main__":
    main()
