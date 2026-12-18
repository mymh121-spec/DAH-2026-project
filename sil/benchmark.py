"""Closed-loop loopback RTT, daemon CPU/RSS, watchdog delay and long soak tests."""
import argparse
import json
import math
import os
from pathlib import Path
import platform
import random
import tempfile
import time

from .client import Client, DECISION, FIXTURE, HEARTBEAT, micros, status
from .harness import running


class Samples:
    """Bounded uniform reservoir for percentiles. Rate, mean and max use every sample."""
    def __init__(self, budget):
        self.budget = budget
        self.total = self.count = self.misses = self.maximum = 0
        self.values = []
        self.rng = random.Random(2026)

    def add(self, value):
        self.count += 1
        self.misses += value > self.budget
        self.total += value
        self.maximum = max(self.maximum, value)
        if len(self.values) < 100000:
            self.values.append(value)
        else:
            slot = self.rng.randrange(self.count)
            if slot < len(self.values):
                self.values[slot] = value

    def summary(self):
        data = sorted(self.values)
        def p(q):
            return data[math.ceil(len(data) * q) - 1]
        return dict(count=self.count, mean_us=round(self.total / self.count, 2),
                    p50_us=p(0.50), p99_us=p(0.99), p999_us=p(0.999),
                    max_us=self.maximum, budget_us=self.budget, misses=self.misses,
                    miss_rate=self.misses / self.count, percentile_samples=len(data))


def resources(pid):
    base = Path(f"/proc/{pid}")
    ticks = (base / "stat").read_text().split()
    mem = {k: int(v.split()[0]) for line in (base / "status").read_text().splitlines()
           for k, v in [line.split(":", 1)] if k in {"VmHWM", "VmRSS"}}
    return (int(ticks[13]) + int(ticks[14])) / os.sysconf("SC_CLK_TCK"), mem


def run(seconds, tcp, gap_us, record, budget):
    samples = Samples(budget)
    with tempfile.TemporaryDirectory() as d, running(
            trace=Path(d)/"bench.trace" if record else None) as (port, proc):
        c = Client(port, 0, tcp)
        if c.start_fixture()["state"] != "NORMAL":
            raise RuntimeError("fixture startup failed")
        for _ in range(50):
            c.send(HEARTBEAT)
        cpu0, mem0 = resources(proc.pid)
        start = micros()
        last_hb = start
        while micros() - start < seconds * 1_000_000:
            if micros() - last_hb >= 100000:
                c.send(HEARTBEAT)
                last_hb = micros()
            begin = micros()
            response = c.send(DECISION, FIXTURE)
            samples.add(micros() - begin)
            if response.get("state") != "NORMAL" or response.get("result") != "OK":
                raise RuntimeError(response)
            if gap_us:
                time.sleep(gap_us / 1_000_000)
        elapsed = (micros() - start) / 1_000_000
        cpu1, mem1 = resources(proc.pid)
        # No request during the expiry window. timerfd must do the work.
        c.send(HEARTBEAT)
        time.sleep(0.6)
        final = status(port)
        if final["reason"] != "HEARTBEAT_TIMEOUT" or final["trace_lost"]:
            raise RuntimeError(final)
        return dict(transport="tcp" if tcp else "udp", gap_us=gap_us, trace=record,
                    elapsed_s=elapsed, rps=round(samples.count / elapsed, 2),
                    cpu_one_core_pct=round((cpu1 - cpu0) * 100 / elapsed, 2),
                    peak_rss_kib=mem1["VmHWM"], rss_delta_kib=mem1["VmRSS"] - mem0["VmRSS"],
                    queue_peak=final["queue_peak"], timer_overruns=final["missed_ticks"],
                    max_wakeup_jitter_us=final["jitter_max_us"],
                    fallback_late_us=final["late_us"], **samples.summary())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=3)
    parser.add_argument("--budget-us", type=int, default=5000)
    parser.add_argument("--soak", action="store_true")
    args = parser.parse_args()
    if not 1 <= args.seconds <= 14400 or args.budget_us <= 0:
        parser.error("duration 1..14400, positive budget required")
    cases = [(False, 10000, False)] if args.soak else [
        (False, 10000, True), (False, 0, False), (True, 0, False)]
    if not args.soak and args.seconds > 120:
        parser.error("use --soak for long runs")
    report = dict(kernel=platform.release(), arch=platform.machine(),
                  python=platform.python_version(), commit=os.getenv("GITHUB_SHA"),
                  measurements=[run(args.seconds, *case, args.budget_us) for case in cases])
    path = Path("runtime") / ("soak.json" if args.soak else "benchmark.json")
    path.parent.mkdir(exist_ok=True)
    text = json.dumps(report, indent=2)
    path.write_text(text + "\n")
    print(text)


if __name__ == "__main__":
    main()
