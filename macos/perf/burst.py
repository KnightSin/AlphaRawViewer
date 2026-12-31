"""Alternate complete first-open runs. Every process has its own AppKit and Metal state."""
import csv
import os
from pathlib import Path
import platform
import statistics
import subprocess
import sys
import tempfile

from run import navigation_roll, summarize


def capture(exe, roll, scratch):
    result = subprocess.run([exe, "nav", roll, scratch], stdout=subprocess.PIPE,
                            text=True, timeout=90, check=True)
    metrics, trace = {}, []
    adapter = None
    for line in result.stdout.splitlines():
        if line.startswith("Adapter "):
            adapter = line
        elif line.startswith("METRIC,"):
            _, name, index, value = line.split(",")
            series = metrics.setdefault(name, [])
            if len(series) != int(index):
                raise ValueError(line)
            series.append(float(value))
        elif line.startswith("TRACE "):
            trace.append(line.split()[1:])
        else:
            print(line)
    keys = metrics["key_ms"]
    if not adapter or len(keys) != 140 or not all(0 < k <= 5000 for k in keys):
        raise ValueError("incomplete navigation or invalid latency")
    summary = summarize(metrics)
    if summary["submissions"] < 141 or summary["initial_ms"] <= 0 or summary["elapsed_ms"] < sum(keys)-0.001:
        raise ValueError("inconsistent timing or missing frame")
    summary.update(slowest=keys.index(max(keys))+1, first10=max(keys[:10]),
                   over250=sum(k > 250 for k in keys))
    return adapter, summary, keys, trace


def main():
    if len(sys.argv) not in (4, 5):
        sys.exit("burst.py SAMPLES OUTPUT CURRENT [BASELINE]")
    samples, dest, current = map(Path, sys.argv[1:4])
    probes = len(sys.argv) == 4
    variants = [("trace", current)] if probes else [("baseline", Path(sys.argv[4])), ("optimized", current)]
    rounds = 6
    if probes:
        groups = ("review", "no-bar", "short-bare", "taller", "narrower", "blank-bar",
                  "blank-panel", "blank-film", "unchanged", "no-animation")
        variants = [(group, current) for group in groups]
        rounds = 3
    dest.mkdir(parents=True, exist_ok=True)
    scratch = Path(tempfile.mkdtemp(prefix="burst-", dir=os.environ.get("RUNNER_TEMP")))
    roll, _ = navigation_roll(scratch, samples)
    host = f"{platform.platform()} {platform.machine()} {os.cpu_count()} logical CPUs"
    print(host, flush=True)
    adapters = set()
    results = {label: [] for label, _ in variants}
    with (dest/"nav.csv").open("w", newline="") as f, (dest/"trials.csv").open("w", newline="") as g:
        points = csv.writer(f)
        points.writerow(["variant", "round", *[f"ms{i+1}" for i in range(140)]])
        writer = None
        for n in range(rounds):
            for label, exe in (variants if n % 2 == 0 else reversed(variants)):
                if probes:
                    os.environ["ALPHA_REVIEW_TRACE"] = label
                adapter, summary, keys, trace = capture(exe, roll, scratch)
                adapters.add(adapter)
                if probes and n == 0: print("LAYOUT", label, adapter)
                if writer is None:
                    writer = csv.DictWriter(g, fieldnames=["variant", "round", *summary])
                    writer.writeheader()
                if probes:
                    if len(trace) != 141:
                        raise ValueError("incomplete trace")
                    with (dest/f"{label}-{n+1}.csv").open("w", newline="") as t:
                        csv.writer(t).writerows(trace)
                    print("Worst phases", dict(zip(trace[0], trace[summary["slowest"]])))
                print(label, n+1, {k: round(v, 2) for k, v in summary.items()}, flush=True)
                results[label].append(summary)
                writer.writerow({"variant": label, "round": n+1, **summary})
                points.writerow([label, n+1, *keys])
                f.flush()
                g.flush()
    if not probes and len(adapters) != 1:
        raise ValueError("different adapters or window sizes")
    (dest/"host.txt").write_text("\n".join([host, *adapters, os.environ.get("GITHUB_SHA", "local")])+"\n")
    for label, rows in results.items():
        print("MEDIAN", label, {k: round(statistics.median(r[k] for r in rows), 2)
              for k in ("initial_ms", "key_p50", "key_p95", "key_p99", "key_p100", "first10", "elapsed_ms")})


if __name__ == "__main__":
    main()
