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


# Balance all positions and all directed neighbours in each block of six.
# For two executables retain the historical alternating AB/BA order.
def order(variants, n):
    if len(variants) == 3:
        indices = ((0, 1, 2), (2, 1, 0), (1, 2, 0), (0, 2, 1), (2, 0, 1), (1, 0, 2))
        return [variants[i] for i in indices[n % len(indices)]]
    return variants if n % 2 == 0 else list(reversed(variants))


def capture(exe, roll, scratch, mode="nav"):
    result = subprocess.run([exe, mode, roll, scratch], stdout=subprocess.PIPE,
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
    if summary.get("unpaced", 0) != (1 if mode == "unpaced" else 0):
        raise ValueError("wrong navigation pacing mode")
    if (not all(math.isfinite(v) for v in summary.values()) or summary["submissions"] < 141
            or not 0 < summary["first_photo_ms"] <= summary["initial_ms"]
            or summary["elapsed_ms"] < sum(keys) - 0.001):
        raise ValueError("inconsistent timing or missing frame")
    if "app_ready_ms" in summary and not (
            0 <= summary["app_ready_ms"] <= summary["window_ready_ms"] <= summary["viewer_ready_ms"]
            <= summary["open_request_ms"] <= summary["first_photo_ms"]):
        raise ValueError("invalid launch milestones")
    if "first_post_gap_ms" in summary:
        first_post = summary["initial_ms"] + summary["first_post_gap_ms"]
        last = summary["last_submit_ms"]
        if not (first_post >= summary["initial_ms"] and
                first_post < last <= first_post + summary["elapsed_ms"] + 0.001):
            raise ValueError("invalid input or end-to-end timestamps")
    if "key1_queue_ms" in summary:
        for i in (1, 2, 3):
            parts = [summary[f"key{i}_{k}_ms"] for k in ("queue", "input", "waiting", "draw")]
            if min(parts) < 0 or sum(parts) > keys[i-1] + 0.001:
                raise ValueError(f"invalid key {i} phase durations")
        summary["first3_wait_ms"] = max(summary[f"key{i}_waiting_ms"] for i in (1, 2, 3))
    if phases is None or not 1 <= int(phases[1]) <= len(keys):
        raise ValueError("missing longest-key phases")
    # Retain the historical sum alongside the measured launch-to-submit time.
    summary["initial_plus_burst_ms"] = summary["initial_ms"] + summary["elapsed_ms"]
    summary.update(over50=sum(k > 50 for k in keys), over100=sum(k > 100 for k in keys),
                   slowest=keys.index(max(keys))+1, first10=max(keys[:10]),
                   first=keys[0], second=keys[1], third=keys[2], key23=max(keys[1:3]), first3=max(keys[:3]),
                   first3_over100=sum(k > 100 for k in keys[:3]),
                   over250=sum(k > 250 for k in keys), over500=sum(k > 500 for k in keys),
                   phase_key=int(phases[1]), queue_ms=float(phases[2]), input_ms=float(phases[3]),
                   waiting_ms=float(phases[4]), draw_ms=float(phases[5]))
    if "phase_surface_ms" in summary:
        for prefix in ("key1", "key2", "key3", "phase"):
            total = summary["draw_ms" if prefix == "phase" else f"{prefix}_draw_ms"]
            parts = [summary[f"{prefix}_{p}_ms"] for p in ("before_surface", "surface", "after_surface")]
            # The longest key's original console line rounds to 0.01 ms.
            tolerance = 0.00501 if prefix == "phase" else 0.00001
            if min(parts) < 0 or abs(sum(parts) - total) > tolerance:
                raise ValueError(f"inconsistent drawable times for {prefix}")
    if "desktop_ms" in summary:
        count = summary["desktop_calls"]
        if not (0 <= summary["desktop_ms"] <= summary["elapsed_ms"]+.001 and
                0 <= summary["desktop_pre_ms"] <= summary["initial_ms"]+summary["first_post_gap_ms"]+.001
                and count.is_integer() and 0 <= count <= 1024):
            raise ValueError("inconsistent desktop times")
        for prefix in ("key1", "key2", "key3", "phase"):
            for stage in ("queue", "waiting"):
                limit = summary[("" if prefix == "phase" else prefix+"_")+stage+"_ms"]
                if not 0 <= summary[f"{prefix}_{stage}_paint_ms"] <= limit + .00501:
                    raise ValueError("inconsistent desktop overlap")
    if "ack_sum_ms" in summary:
        for label, total in (("{}_sum_ms", "gap_sum_ms"), ("gap_{}_ms", "gap_peak_ms")):
            pieces = [summary[label.format(k)] for k in ("ack", "paced", "late")]
            if min(pieces) < 0 or abs(sum(pieces)-summary[total]) > 0.00001:
                raise ValueError("inconsistent sender intervals")
        if (summary["paced_peak_ms"] > 16.66701 or summary["paced_over50"] or
                (mode == "unpaced" and summary["paced_sum_ms"])):
            raise ValueError("invalid target interval")
    if "gpu_listeners" in summary:
        counts = [summary[k] for k in ("gpu_listeners", "gpu_event_tickets",
                                       "gpu_inline_tickets", "driver_tickets")]
        armed, events, immediate, driver = counts
        if summary["busy_draws"] < 0:
            if counts != [-1]*4:
                raise ValueError("unexpected reference notification counts")
        elif (not all(n >= 0 and n.is_integer() for n in counts)
              or events > armed or max(armed, events+immediate, driver) > summary["submissions"]):
            raise ValueError("invalid notification counts")
    if "surface_misses" in summary:
        markers = summary["busy_draws"] >= 0
        for prefix in ("key1", "key2", "key3", "phase"):
            count, empty, misses, busy, wakes = [
                summary[f"{prefix}_{s}"] for s in ("attempts", "empty", "misses", "busy", "wakes")]
            if not all(v >= 0 and v.is_integer() for v in (count, empty, misses)):
                raise ValueError("invalid draw counts")
            if (markers and not all(v >= 0 and v.is_integer() for v in (busy, wakes))) or (
                    not markers and (busy, wakes) != (-1, -1)):
                raise ValueError("inconsistent preview completion markers")
            wake = summary.get(f"{prefix}_wake_ms", -1)
            after = summary.get(f"{prefix}_after_wake_ms", -1)
            if (wake, after) != (-1, -1) and not (busy > 0 and wakes > 0 and min(wake, after) >= 0
                                                   and wake+after <= summary[f"{prefix}_retry_ms"]+.00001):
                raise ValueError("invalid wake interval")
            failed = summary[f"{prefix}_missed_ms"]
            if (empty+misses+max(0, busy) >= count or not 0 <= failed <= summary[f"{prefix}_retry_ms"]+0.00001
                    or (not misses and failed)):
                raise ValueError(f"inconsistent retries for {prefix}")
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
                       ("first", "Key 1"), ("second", "Key 2"), ("third", "Key 3"),
                       ("first3", "Slowest in first three"), ("first3_wait_ms", "Longest redraw wait in first three"),
                       ("key23", "Slower of keys 2 and 3"), ("key_p50", "P50"), ("key_p95", "P95"),
                       ("key_p99", "P99"), ("key_p100", "Slowest key"), ("first10", "Slowest in first ten"),
                       ("elapsed_ms", "140 keys"), ("initial_plus_burst_ms", "Initial + 140 keys"),
                       ("first_post_gap_ms", "Initial to first key post"),
                       ("last_submit_ms", "Launch to final submission")]:
        if key in ("first3_wait_ms", "first_post_gap_ms", "last_submit_ms") and key not in before[0] and key not in after[0]:
            continue
        a, b = [statistics.median(r[key] for r in group) for group in (before, after)]
        count = sum(y[key] < x[key] for x, y in zip(before, after))
        change = f"{(b/a - 1):+.1%}" if a else "n/a"
        table.append(f"| {title} | {a:.2f} | {b:.2f} | {change} | {count}/{len(before)} |")
    table.append("")
    for label, group in [("Reference", before), ("Current", after)]:
        trial, peak = max(enumerate(group, 1), key=lambda row: row[1]['key_p100'])
        table.append(f"- {label} · worst {peak['key_p100']:.2f} ms "
                     f"(round {trial}, key {peak['slowest']}) · "
                     f"{sum(r['first3_over100'] for r in group)} of first three keys >100 ms · "
                     f"{sum(r['key23'] > 250 for r in group)} rounds with key 2 or 3 >250 ms · "
                     f"{sum(r['over50'] for r in group)} keys >50 ms · "
                     f"{sum(r['over100'] for r in group)} keys >100 ms · "
                     f"{sum(r['over250'] for r in group)} keys >250 ms · "
                     f"{sum(r['over500'] for r in group)} keys >500 ms")
    table.extend(["", "First photo is timed from before application initialization to the first correct image "
                  "submission, including any startup work. Navigation still waits for scan completion. "
                  "Key latency ends at submission of the correct image. "
                  "P99 is the 139th ordered key in each process. Initial + 140 keys excludes the starting interval. "
                  "Launch to final submission includes the actual delay to the first key. "
                  "See `burst-arm64` for all raw measurements."])
    return "\n".join(table) + "\n"


def measure_opens(dest, roll, scratch, variants, adapters):
    """Open a file or folder without Navigation's prior metadata reads."""
    results = {}
    sources = [("NEF", roll/"p00000.NEF"), ("CR3", roll/"p00001.CR3"), ("folder", roll)]
    with (dest/"open.csv").open("w", newline="") as f:
        out = csv.writer(f)
        out.writerow(["input", "round", "variant", "first_photo_ms", "initial_ms"])
        for n in range(12 if len(variants) == 3 else 10):
            for name, path in (sources if n % 2 == 0 else reversed(sources)):
                for label, exe in order(variants, n):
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
    if len(variants) == 3:
        summary = ["### Direct open · 12 matched triples · medians in ms", "",
                   "| Open | d0af7ae | fedbf29 | Current |", "| --- | ---: | ---: | ---: |"]
        for name, _ in sources:
            values = [statistics.median(results[name, label]) for label, _ in variants]
            summary.append(f"| {name} | " + " | ".join(f"{v:.2f}" for v in values) + " |")
        return "\n".join(summary) + "\n"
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
    unpaced = len(sys.argv) == 7 and sys.argv[-1] == "--unpaced"
    triple = unpaced or (len(sys.argv) == 7 and sys.argv[-1] == "--triple")
    if len(sys.argv) not in (4, 5) and not trace_pair and not triple:
        sys.exit("burst.py SAMPLES OUTPUT CURRENT [BASELINE [--trace-pair | PRIOR (--triple | --unpaced)]]")
    samples, dest, current = map(Path, sys.argv[1:4])
    single = len(sys.argv) == 4
    probes = single or trace_pair
    variants = [("trace", current)] if single else [("baseline", Path(sys.argv[4])), ("optimized", current)]
    base = os.environ.get("ALPHA_BURST_BASE", "")
    if triple:
        prior = os.environ["ALPHA_BURST_PRIOR"]
        if (base != "fedbf293a73bd15baf3a2b49656cb9053f3f1bed" or
                prior != "d0af7ae36077a4ffb8cd15fc5600dde1b2e2083b"):
            raise ValueError("unexpected redraw references")
        variants.insert(0, ("prior", Path(sys.argv[5])))
    first_preview = triple or base in {"31591490eda1c34c71264285dbeb6837267edafb",
                             "d0af7ae36077a4ffb8cd15fc5600dde1b2e2083b"}
    rounds = 6
    if triple:
        rounds = 12 if unpaced else 24
    elif trace_pair:
        rounds = 8
    elif not probes:
        if first_preview:
            rounds = 20
        elif base == "88d86b531e79f43648cdf871559d2a29859131db":
            rounds = 12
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
            for label, exe in order(variants, n):
                mode = "unpaced" if unpaced else "nav"
                adapter, summary, keys, trace, buffers = capture(exe, roll, scratch, mode)
                adapters.add(adapter)
                if probes:
                    # The old reference has one offscreen command. Only
                    # split preparation can report a distinct blit receipt.
                    if "warmup_mips_ms" in summary and summary["warmup_mips_ms"] <= 0:
                        raise ValueError("offscreen mipmap preparation failed")
                    summary.setdefault("warmup_mips_ms", -1)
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
                    if "immediate" in trace[0]:
                        prev = 0
                        for record in trace[1:]:
                            row = dict(zip(trace[0], record))
                            direct = int(row["immediate"])
                            if not prev <= direct <= int(row["signals"]) <= int(row["submitted"]):
                                raise ValueError("invalid incremental progress receipt")
                            prev = direct
                    with (folder/f"trace-{n+1}.csv").open("w", newline="") as t:
                        csv.writer(t).writerows(trace)
                    if (len(buffers) != 17 or
                            any(len(row) != len(buffers[0]) or row[0] != str(i) or row[-1] != "1"
                                for i, row in enumerate(buffers[1:], 1))):
                        raise ValueError("incomplete startup command or GPU error")
                    with (folder/f"buffers-{n+1}.csv").open("w", newline="") as t:
                        csv.writer(t).writerows(buffers)
                    print("Worst phases", dict(zip(trace[0], trace[summary["slowest"]])))
                # Keep the complete record in trials.csv. Print the main
                # metrics and failure counters once per process.
                shown = ("first_photo_ms", "first3", "key_p50", "key_p99", "key_p100", "slowest",
                         "elapsed_ms", "over100", "empty_draws", "surface_misses", "busy_draws",
                         "wake_draws", "phase_retry_ms", "phase_missed_ms")
                print(label, n+1, {k: round(summary[k], 2) for k in shown if k in summary}, flush=True)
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
    if triple:
        environment.append("prior " + prior)
    (dest/"host.txt").write_text("\n".join(environment)+"\n")
    if not probes:
        report = report_pair(results, base)
        if triple:
            pair = {"baseline": results["prior"], "optimized": results["optimized"]}
            title = ("12 unpaced triples · issue the next key after the previous submission" if unpaced
                     else "24 matched triples")
            report = (f"## {title} · same 140 keys · all six orders\n\n"
                      + report_pair(pair, prior) + "\n" + report)
        if first_preview and not unpaced:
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
