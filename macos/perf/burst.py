"""Alternate complete first-open runs. Every process has its own AppKit and Metal state."""
import csv
import math
import os
from pathlib import Path
import platform
import re
import statistics
import subprocess
import sys
import tempfile

from run import navigation_roll, summarize


def capture(exe, roll, scratch):
    result = subprocess.run([exe, "nav", roll, scratch], stdout=subprocess.PIPE,
                            text=True, timeout=90, check=True)
    metrics, trace, buffers = {}, [], []
    adapter, phases = None, None
    for line in result.stdout.splitlines():
        if line.startswith("Adapter "):
            adapter = line
        elif line.startswith("METRIC,"):
            _, name, index, value = line.split(",")
            series = metrics.setdefault(name, [])
            if len(series) != int(index):
                raise ValueError(line)
            series.append(float(value))
        elif line.startswith("Longest key "):
            # Capture the shipping driver's phase totals without adding any
            # callbacks or logging to the timed loop.
            phases = re.fullmatch(r"Longest key (\d+): queue ([\d.]+), input ([\d.]+), "
                                  r"waiting ([\d.]+), draw ([\d.]+) ms", line)
            print(line)
        elif line.startswith("BUFFER "):
            buffers.append(line.split()[1:])
        elif line.startswith("TRACE "):
            trace.append(line.split()[1:])
        else:
            print(line)
    keys = metrics["key_ms"]
    if not adapter or len(keys) != 140 or not all(0 < k <= 5000 for k in keys):
        raise ValueError("incomplete navigation or invalid latency")
    summary = summarize(metrics)
    if (not all(math.isfinite(v) for v in summary.values()) or summary["submissions"] < 141
            or not 0 < summary["first_photo_ms"] <= summary["initial_ms"]
            or summary["elapsed_ms"] < sum(keys) - 0.001):
        raise ValueError("inconsistent timing or missing frame")
    if phases is None or not 1 <= int(phases[1]) <= len(keys):
        raise ValueError("missing longest-key phases")
    # The driver starts the first key one interval after initial submission.
    summary["initial_plus_burst_ms"] = summary["initial_ms"] + summary["elapsed_ms"]
    summary.update(over50=sum(k > 50 for k in keys), over100=sum(k > 100 for k in keys),
                   slowest=keys.index(max(keys))+1, first10=max(keys[:10]),
                   second=keys[1], third=keys[2], key23=max(keys[1:3]),
                   over250=sum(k > 250 for k in keys), over500=sum(k > 500 for k in keys),
                   phase_key=int(phases[1]), queue_ms=float(phases[2]), input_ms=float(phases[3]),
                   waiting_ms=float(phases[4]), draw_ms=float(phases[5]))
    return adapter, summary, keys, trace, buffers


def report_pair(rows, base):
    """Keep a single long hitch visible even when it is outside P99."""
    before, after = rows["baseline"], rows["optimized"]
    if len(before) != len(after) or not before:
        raise ValueError("unpaired benchmark")
    head = os.environ.get("GITHUB_SHA", "local")
    table = ["### Apple Silicon navigation", "",
             f"Reference `{base[:12] or 'local'}` · current `{head[:12]}` · {len(before)} pairs, 140 keys per process",
             "", "| Median in ms | Reference | Current | Change | Lower in pairs |",
             "| --- | ---: | ---: | ---: | ---: |"]
    for key, title in [("first_photo_ms", "First correct photo"), ("initial_ms", "Scan complete and submitted"),
                       ("second", "Key 2"), ("third", "Key 3"),
                       ("key23", "Slower of keys 2 and 3"), ("key_p50", "P50"), ("key_p95", "P95"),
                       ("key_p99", "P99"), ("key_p100", "Slowest key"), ("first10", "Slowest in first ten"),
                       ("elapsed_ms", "140 keys"), ("initial_plus_burst_ms", "Initial + 140 keys")]:
        a, b = [statistics.median(r[key] for r in group) for group in (before, after)]
        count = sum(y[key] < x[key] for x, y in zip(before, after))
        table.append(f"| {title} | {a:.2f} | {b:.2f} | {(b/a - 1):+.1%} | {count}/{len(before)} |")
    table.append("")
    for label, group in [("Reference", before), ("Current", after)]:
        trial, peak = max(enumerate(group, 1), key=lambda row: row[1]['key_p100'])
        table.append(f"- {label} · worst {peak['key_p100']:.2f} ms "
                     f"(round {trial}, key {peak['slowest']}) · "
                     f"{sum(r['key23'] > 250 for r in group)} rounds with key 2 or 3 >250 ms · "
                     f"{sum(r['over50'] for r in group)} keys >50 ms · "
                     f"{sum(r['over100'] for r in group)} keys >100 ms · "
                     f"{sum(r['over250'] for r in group)} keys >250 ms · "
                     f"{sum(r['over500'] for r in group)} keys >500 ms")
    table.extend(["", "First photo is timed from before application initialization to the first correct image "
                  "submission, including any startup work. Navigation still waits for scan completion. "
                  "Key latency ends at submission of the correct image. "
                  "P99 is the 139th ordered key in each process. Initial + 140 keys excludes the starting interval. "
                  "See `burst-arm64` for all raw measurements."])
    return "\n".join(table) + "\n"


def measure_opens(dest, roll, scratch, variants, adapters):
    """Open a file or folder without Navigation's prior metadata reads."""
    results = {}
    sources = [("NEF", roll/"p00000.NEF"), ("CR3", roll/"p00001.CR3"), ("folder", roll)]
    with (dest/"open.csv").open("w", newline="") as f:
        out = csv.writer(f)
        out.writerow(["input", "round", "variant", "first_photo_ms", "initial_ms"])
        for n in range(10):
            for name, path in (sources if n % 2 == 0 else reversed(sources)):
                for label, exe in (variants if n % 2 == 0 else reversed(variants)):
                    result = subprocess.run([exe, "open", path, scratch], stdout=subprocess.PIPE,
                                            text=True, timeout=60, check=True)
                    times = {}
                    adapter = None
                    for line in result.stdout.splitlines():
                        if line.startswith("Adapter "):
                            adapter = line
                        elif line.startswith("METRIC,"):
                            _, key, index, raw = line.split(",")
                            if key in times or index != "0":
                                raise ValueError(line)
                            times[key] = float(raw)
                    first, gate = times["first_photo_ms"], times["initial_ms"]
                    if adapter not in adapters or not 0 < first <= gate < 45000:
                        raise ValueError("invalid direct open")
                    results.setdefault((name, label), []).append(first)
                    out.writerow([name, n+1, label, first, gate])
                    f.flush()
    summary = ["### First correct preview without prior metadata inspection by the test process", "",
               "| Open · 10 pairs | Reference median (ms) | Current median (ms) | Change | Lower in pairs |",
               "| --- | ---: | ---: | ---: | ---: |"]
    for name, _ in sources:
        x, y = [results[name, k] for k in ("baseline", "optimized")]
        a, b = statistics.median(x), statistics.median(y)
        wins = sum(new < old for old, new in zip(x, y))
        summary.append(f"| {name} | {a:.2f} | {b:.2f} | {(b/a-1):+.1%} | {wins}/10 |")
    summary.extend(["", "Fresh processes, shared system caches, same 36-file roll. See open.csv."])
    return "\n".join(summary) + "\n"


def main():
    trace_pair = len(sys.argv) == 6 and sys.argv[-1] == "--trace-pair"
    if len(sys.argv) not in (4, 5) and not trace_pair:
        sys.exit("burst.py SAMPLES OUTPUT CURRENT [BASELINE [--trace-pair]]")
    samples, dest, current = map(Path, sys.argv[1:4])
    single = len(sys.argv) == 4
    probes = single or trace_pair
    variants = [("trace", current)] if single else [("baseline", Path(sys.argv[4])), ("optimized", current)]
    base = os.environ.get("ALPHA_BURST_BASE", "")
    rounds = 8
    if single:
        variants = [(case,current) for case in ["trace","shader","mips","shader-once","once","later","shader-later","shader-layer","layer","shader-flush"]]
    if trace_pair:
        rounds = 8
    elif not probes:
        rounds = {"31591490eda1c34c71264285dbeb6837267edafb": 20,
                  "88d86b531e79f43648cdf871559d2a29859131db": 12}.get(base, 6)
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
            order = variants
            if single:
                shift = (n // 2) % len(variants)
                order = variants[shift:] + variants[:shift]
            for label, exe in (order if n % 2 == 0 else reversed(order)):
                if single:
                    os.environ['ALPHA_FIRST_TEST'] = label
                adapter, summary, keys, trace, buffers = capture(exe, roll, scratch)
                adapters.add(adapter)
                if writer is None:
                    writer = csv.DictWriter(g, fieldnames=["variant", "round", *summary])
                    writer.writeheader()
                if probes:
                    if platform.machine() == "arm64" and not (
                            0 < summary.get("warmup_start_ms", -1) < summary["initial_ms"]
                            and summary.get("warmup_done_ms", -1) > 0):
                        raise ValueError("missing or failed offscreen render pass")
                    if (len(trace) != 141 or any(len(row) != len(trace[0]) or row[0] != str(i)
                                                 for i, row in enumerate(trace[1:], 1))):
                        raise ValueError("incomplete or unordered key trace")
                    folder = dest/label if trace_pair else dest
                    folder.mkdir(exist_ok=True)
                    with (folder/f"trace-{n+1}.csv").open("w", newline="") as t:
                        csv.writer(t).writerows(trace)
                    if (len(buffers) != 17 or
                            any(len(row) != len(buffers[0]) or row[0] != str(i) or row[-1] != "1"
                                for i, row in enumerate(buffers[1:], 1))):
                        raise ValueError("incomplete startup command or GPU error")
                    with (folder/f"buffers-{n+1}.csv").open("w", newline="") as t:
                        csv.writer(t).writerows(buffers)
                    print("Worst phases", dict(zip(trace[0], trace[summary["slowest"]])))
                print(label, n+1, {k: round(v, 2) for k, v in summary.items()}, flush=True)
                results[label].append(summary)
                writer.writerow({"variant": label, "round": n+1, **summary})
                points.writerow([label, n+1, *keys])
                f.flush()
                g.flush()
    if len(adapters) != 1:
        raise ValueError("different adapters or window sizes")
    environment = [host, *adapters, os.environ.get("GITHUB_SHA", "local")]
    if base and not single:
        environment.append("baseline " + base)
    (dest/"host.txt").write_text("\n".join(environment)+"\n")
    if not probes:
        report = report_pair(results, base)
        if base == "31591490eda1c34c71264285dbeb6837267edafb":
            report += "\n" + measure_opens(dest, roll, scratch, variants, adapters)
        (dest/"summary.md").write_text(report, encoding="utf-8")
        if "GITHUB_STEP_SUMMARY" in os.environ:
            with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as out:
                out.write(report)
    for label, rows in results.items():
        print("MEDIAN", label, {k: round(statistics.median(r[k] for r in rows), 2)
              for k in ("first_photo_ms", "initial_ms", "key_p50", "key_p95", "key_p99",
                        "key_p100", "first10", "key23", "elapsed_ms")})


if __name__ == "__main__":
    main()
