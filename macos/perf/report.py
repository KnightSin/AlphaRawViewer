"""Verify and combine downloaded perf-* artifacts. No dependencies beyond Python 3."""
import csv
from pathlib import Path
from statistics import median
import sys
from run import summarize


def read_run(path, variants):
    source = Path(path)
    print((source / "host.txt").read_text(encoding="utf8").strip())
    values = {}
    with (source / "values.csv").open() as f:
        for row in csv.DictReader(f):
            point = (row["variant"], int(row["round"]), row["mode"])
            group = values.setdefault(point, {}).setdefault(row["metric"], [])
            if len(group) != int(row["index"]):
                raise ValueError(f"Unexpected index at {point}")
            group.append(float(row["value"]))
    recorded = {}
    with (source / "trials.csv").open() as f:
        for row in csv.DictReader(f):
            point = (row["variant"], int(row["round"]), row["mode"])
            recorded.setdefault(point, {})[row["metric"]] = float(row["value"])
    modes = {"nav": ("key_ms", 140), "decode": ("decode_ms", 36)}
    if "local320" not in variants:
        modes.update({"raw": ("scan_ms", 1), "jpeg": ("scan_ms", 1)})
    expected = {(v, r, m) for v in variants for r in range(1, 7) for m in modes}
    if values.keys() != expected or recorded.keys() != expected:
        raise ValueError(f"Incomplete workload in {source}")
    for point, data in values.items():
        name, n = modes[point[-1]]
        if len(data[name]) != n or any(t <= 0 for t in data[name]) or summarize(data) != recorded[point]:
            raise ValueError(f"Inconsistent results at {point}")
    return recorded, values


def combine(output, inputs):
    rows, series = [], []
    for system, path, variants in inputs:
        recorded, data = read_run(path, variants)
        for label in variants:
            summary = []
            for trial in range(1, 7):
                row = {"system": system, "variant": label, "round": trial}
                for mode in ("nav", "decode", "raw", "jpeg"):
                    point = (label, trial, mode)
                    if point not in recorded:
                        continue
                    for key, value in recorded[point].items():
                        row[f"{mode}_{key}"] = value
                    if mode in ("nav", "decode"):
                        series.append([system, label, trial, mode,
                                       *data[point]["key_ms" if mode == "nav" else "decode_ms"]])
                rows.append(row)
                summary.append(row)
            print(system, label, {k: round(median(row[k] for row in summary), 3)
                                  for k in summary[0] if k not in ("system", "variant", "round")})
    dest = Path(output)
    dest.mkdir(parents=True, exist_ok=True)
    with (dest / "trials.csv").open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0]), lineterminator="\n")
        w.writeheader()
        w.writerows(rows)
    for mode, count in (("nav", 140), ("decode", 36)):
        with (dest / (mode + ".csv")).open("w", newline="") as f:
            writer = csv.writer(f, lineterminator="\n")
            writer.writerow(["system", "variant", "round", *[f"ms{i}" for i in range(1, count + 1)]])
            writer.writerows(row[:3] + row[4:] for row in series if row[3] == mode)


if __name__ == "__main__":
    if len(sys.argv) not in (5, 6):
        sys.exit("report.py OUTPUT ARM_DIR INTEL_DIR WINDOWS_DIR [LOCAL_WINDOWS_DIR]")
    inputs = [("apple", sys.argv[2], ["baseline", "optimized"]),
              ("intel", sys.argv[3], ["baseline", "optimized"]),
              ("windows", sys.argv[4], ["win320"])]
    if len(sys.argv) == 6:
        inputs.append(("desktop", sys.argv[5], ["local320"]))
    combine(sys.argv[1], inputs)
