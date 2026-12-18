"""Run five independent virtual peers or one asynchronous model observation."""
import argparse
import json
import multiprocessing as mp
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from .client import (Client, PLATFORMS, FIXTURE, ROOT, HEARTBEAT, DECISION,
                     REVIEW, micros, status)


def simulate(port, slot, seconds, tcp):
    client = Client(port, slot, tcp)
    if status(port, slot)["state"] != "INIT":
        raise RuntimeError("start with a fresh session; recovery requires separate review")
    end = time.monotonic() + seconds
    refresh = 0
    first = True
    while time.monotonic() < end:
        response = client.send(HEARTBEAT)
        if time.monotonic() >= refresh:
            # A new synthetic observation is created on each fixture tick.
            response = client.send(DECISION, FIXTURE)
            refresh = time.monotonic() + 0.5
        if first:
            response = client.send(REVIEW)
            first = False
        if response.get("state") != "NORMAL" or response["hardware_io_enabled"]:
            raise RuntimeError(response)
        time.sleep(0.1)
    print(PLATFORMS[slot], "completed", flush=True)


def fleet(port, seconds, tcp=False):
    ctx = mp.get_context("spawn")
    peers = [ctx.Process(target=simulate, args=(port, i, seconds, tcp)) for i in range(5)]
    try:
        for p in peers:
            p.start()
        for p in peers:
            p.join(seconds + 5)
            if p.exitcode != 0:
                raise RuntimeError(f"virtual peer {p.pid} failed: {p.exitcode}")
    finally:
        for p in peers:
            if p.is_alive():
                p.terminate()
                p.join()


def observe(client, observation, worker=None):
    """One new observation. Track its age across startup, cache lookup and inference."""
    with tempfile.TemporaryDirectory() as directory:
        dest = Path(directory) / "decision.json"
        args = worker or [sys.executable, "-m", "LLM_run.run_llm", "--input",
                          str(observation.resolve()), "--output", str(dest),
                          "--cache-dir", str(ROOT / "runtime/llm_cache")]
        started = micros()
        with subprocess.Popen(args, cwd=ROOT) as child:
            try:
                while child.poll() is None and micros() - started < 2_000_000:
                    client.send(HEARTBEAT)
                    time.sleep(0.08)
                if child.poll() is None:
                    child.kill()
                    child.wait()
                data = dest.read_bytes() if child.returncode == 0 and dest.is_file() else b""
                # Empty, oversized or expired results are rejected by the same gate.
                return client.send(DECISION, data if len(data) <= 4096 else b"", sent=started)
            finally:
                if child.poll() is None:
                    child.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=9200)
    parser.add_argument("--seconds", type=int, default=5)
    parser.add_argument("--tcp", action="store_true")
    parser.add_argument("--slot", type=int, choices=range(5), default=0)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--observation", type=Path)
    mode.add_argument("--review", action="store_true")
    mode.add_argument("--recover-fixture", action="store_true",
                      help="submit fresh synthetic evidence and explicitly review a held slot")
    args = parser.parse_args()
    if args.seconds <= 0:
        parser.error("positive duration required")
    if args.review or args.observation or args.recover_fixture:
        client = Client(args.port, args.slot, args.tcp)
        if args.recover_fixture:
            if status(args.port, args.slot)["state"] != "SAFE_FALLBACK":
                parser.error("recovery requires SAFE_FALLBACK")
            response = client.start_fixture()
        else:
            response = client.send(REVIEW) if args.review else observe(client, args.observation)
        print(json.dumps(response))
        if response["result"] != "OK":
            raise SystemExit(1)
    else:
        fleet(args.port, args.seconds, args.tcp)


if __name__ == "__main__":
    main()
