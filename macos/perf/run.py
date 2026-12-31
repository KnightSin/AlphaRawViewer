"""Run native Release processes. Retain measurements, never upload the galleries."""
import csv
import hashlib
import math
import os
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import sys
import tempfile


def navigation_roll(root, samples):
    roll = root / "nav"
    roll.mkdir()
    files = []
    with (Path(__file__).resolve().parents[2] / "tools/brand-samples.csv").open(encoding="utf-8-sig") as f:
        sources = {r["name"]: r for r in csv.DictReader(f)}
    for name in ("iss030e122639.NEF", "IMG_0483_craw.CR3"):
        row = sources[name]
        path = samples / name
        if not path.exists():
            subprocess.run(["curl", "--fail", "--location", "--silent", "--show-error",
                            "--retry", "3", "--max-time", "120", "--proto", "=https",
                            row["url"], "-o", path], check=True)
        if hashlib.sha256(path.read_bytes()).hexdigest() != row["sha256"]:
            raise ValueError(name)
        files.append(path)
    copies = []
    for i in range(36):
        src = files[i % 2]
        copies.append(Path(shutil.copyfile(src, roll / f"p{i:05}{src.suffix}")))
    return roll, copies


def galleries(root, samples):
    roll, copies = navigation_roll(root, samples)
    raw, jpeg = root / "raw", root / "jpeg"
    raw.mkdir()
    jpeg.mkdir()
    # First complete JPEG in the hash-verified D3S file. Independent file IDs.
    thumb = copies[0].read_bytes()[11580:11580 + 87245]
    if not (thumb.startswith(b"\xff\xd8") and thumb.endswith(b"\xff\xd9")):
        raise ValueError("unexpected NEF thumbnail")
    for i in range(10000):
        src = copies[i % 20]
        os.link(src, raw / f"p{i:05}{src.suffix}")
        (jpeg / f"p{i:05}.jpg").write_bytes(thumb)
    for folder, suffix in ((raw, "NEF"), (jpeg, "jpg")):
        for i in range(4):
            (folder / f"invalid{i}.{suffix}").write_bytes(b"truncated")
        for i in range(1000):
            (folder / f"ignored{i}.txt").touch()
    return {"nav": roll, "decode": roll, "raw": raw, "jpeg": jpeg}


def summarize(data):
    def q(values, p):
        return sorted(values)[math.ceil(len(values) * p) - 1]

    out = {}
    for name, values in data.items():
        if name in ("key_ms", "decode_ms"):
            groups = {"key": values, "forward": values[:35], "return": values[35:]} if name == "key_ms" else {"decode": values}
            for prefix, series in groups.items():
                for p in (50, 95, 99, 100):
                    out[f"{prefix}_p{p}"] = q(series, p / 100)
            if name == "key_ms":
                out["over_16ms"] = sum(v > 16.667 for v in values)
        else:
            out[name], = values
    return out


def main():
    samples, out = map(Path, sys.argv[1:3])
    binaries = [(key, Path(value).resolve()) for key, value in zip(sys.argv[3::2], sys.argv[4::2])]
    if not binaries or len(sys.argv) % 2 == 0:
        raise ValueError("supply a name and executable for every variant")
    samples.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="alpha-perf-", dir=os.getenv("RUNNER_TEMP")))
    paths = galleries(root, samples)
    host = f"{platform.platform()} {platform.machine()} {os.cpu_count()} logical CPUs"
    print(host, flush=True)
    adapters = set()
    results = {}
    with (out / "trials.csv").open("w", newline="") as f, (out / "values.csv").open("w", newline="") as g:
        trials, values = csv.writer(f), csv.writer(g)
        trials.writerow(["variant", "round", "mode", "metric", "value"])
        values.writerow(["variant", "round", "mode", "metric", "index", "value"])
        for trial in range(1, 7):
            for mode, path in paths.items():
                for label, binary in (binaries if trial % 2 else reversed(binaries)):
                    db = root / f"{label}-{mode}-{trial}"
                    db.mkdir()
                    proc = subprocess.run([binary, mode, path, db], stdout=subprocess.PIPE,
                                          timeout=120, encoding="utf8", errors="replace")
                    metrics = {}
                    for line in proc.stdout.splitlines():
                        if line.startswith("Adapter "):
                            adapters.add(line)
                        if not line.startswith("METRIC,"):
                            print(line)
                            continue
                        _, name, index, value = line.split(",")
                        series = metrics.setdefault(name, [])
                        if len(series) != int(index) or not math.isfinite(float(value)):
                            raise ValueError(line)
                        series.append(float(value))
                        values.writerow([label, trial, mode, name, index, value])
                    proc.check_returncode()
                    key, n = {"nav": ("key_ms", 140), "decode": ("decode_ms", 36)}.get(mode, ("scan_ms", 1))
                    if len(metrics[key]) != n:
                        raise ValueError(f"incomplete {mode}")
                    summary = summarize(metrics)
                    for name, v in summary.items():
                        results.setdefault((label, mode, name), []).append(v)
                        trials.writerow([label, trial, mode, name, v])
                    f.flush()
                    g.flush()
                    print(label, trial, mode, {k: round(v, 3) for k, v in summary.items()}, flush=True)
    with (out / "summary.csv").open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["variant", "mode", "metric", "median", "min", "max"])
        for key, seq in results.items():
            w.writerow([*key, statistics.median(seq), min(seq), max(seq)])
    (out / "host.txt").write_text("\n".join([host, *sorted(adapters), os.environ.get("GITHUB_SHA", "local")]) + "\n")
    for label, binary in binaries:
        if label == "optimized":
            subprocess.run([binary, "check-seed", paths["raw"], root], check=True, timeout=120)
    print("PASS six rounds per binary")


if __name__ == "__main__":
    main()
