"""Compare complete windows and the actual C++ hit rectangles, not mockups."""
import argparse
from collections import defaultdict
import csv
import json
import os
from pathlib import Path
import shutil

from PIL import Image, ImageChops, ImageStat

SCENES = {"single": "单张浏览", "compact": "窄窗口", "wide": "宽屏", "marked": "选片标记",
          "grid": "详细网格", "compare": "双图对比", "filtered": "筛选结果"}
PANELS = ["bar", "tools", "canvas", "sidebar", "film", "filters", "bottom", "viewport", "other", "image", "otherImage"]
# Deliberately different OS caption buttons, unported crop/stack actions and
# the Finder/status area have separate coverage. Report all unmatched actions.
HOST = set("Minimize Maximize Restore Close Fullscreen PinZoom FilterBar ToggleFilters "
           "CropFrame StraightenPreview CropPreview StackSettings".split())
ROOT = Path(__file__).resolve().parents[2]
TOLERANCE = .25


def commands():
    text = (ROOT / "src/workspace.hpp").read_text(encoding="utf-8")
    return text.split("enum class Command {", 1)[1].split("};", 1)[0].replace("\n", "").replace(" ", "").split(",")


def check(ok, message):
    if not ok:
        raise ValueError(message)


def states(folder):
    with (folder / "states.csv").open(encoding="utf-8", newline="") as f:
        records = [row for row in csv.reader(f) if row]
    check(len(records) == len(SCENES) and all(len(r) == 10 for r in records), "invalid states")
    data = {r[0]: r[1:] for r in records}
    check(set(data) == set(SCENES), "missing scene")
    return data


def geometry(folder):
    names = commands()
    regions = defaultdict(dict)
    controls = defaultdict(lambda: defaultdict(list))
    with (folder / "geometry.csv").open(encoding="utf-8", newline="") as f:
        for row in csv.reader(f):
            if not row:
                continue
            name, kind, identifier, arg, *coords, enabled = row
            check(enabled in ("0", "1"), f"invalid enabled state {row}")
            box = tuple(float(x) for x in coords)
            check(name in SCENES and len(box) == 4 and all(-5000 < v < 10000 for v in box),
                  f"invalid geometry {row}")
            if kind == "hit":
                if box[2] > 0 and box[3] > 0:
                    check(0 < int(identifier) < len(names), f"unknown command {identifier}")
                    controls[name][names[int(identifier)], int(arg)].append((*box, int(enabled)))
            else:
                check(kind not in regions[name], "duplicate region")
                regions[name][kind] = box
    for name in SCENES:
        check(set(regions[name]) == set(PANELS) and len(controls[name]) >= 50, f"incomplete {name}")
    return regions, controls


def compare_layout(name, win, mac):
    def delta(a, b):
        return max(abs(x-y) for x, y in zip(a, b))

    regions, hits = win[0][name], win[1][name]
    actual, targets = mac[0][name], mac[1][name]
    worst = max(delta(box, actual[key]) for key, box in regions.items())
    problems = []
    if worst > TOLERANCE:
        problems.append(f"panel drift {worst:.3f}")
    differences = []
    matched, required, state_checks = 0, 0, 0
    disabled = []
    for key in sorted(set(hits) | set(targets)):
        left, right = sorted(hits.get(key, [])), sorted(targets.get(key, []))
        cmd = key[0]
        host = cmd in HOST or (cmd in ("GridLarger", "GridSmaller") and name != "grid")
        if not host:
            required += max(len(left), len(right))
        for i in range(max(len(left), len(right))):
            a = left[i] if i < len(left) else None
            b = right[i] if i < len(right) else None
            d = delta(a[:4], b[:4]) if a and b else None
            if not host and d is not None:
                worst = max(worst, d)
                # Keep geometry checks on unported controls but disclose why
                # the corresponding Mac buttons are disabled.
                if a[4] != b[4]:
                    disabled.append(dict(command=cmd, value=key[1], windows=a[4], mac=b[4]))
                if cmd not in ("Area", "Survey"):
                    state_checks += 1
                    if a[4] != b[4]:
                        problems.append(f"{key} enabled {a[4]} vs {b[4]}")
            if not host and d is not None and d <= TOLERANCE:
                matched += 1
            else:
                differences.append(dict(command=cmd, value=key[1], windows=a, mac=b, host=host))
                if not host:
                    problems.append(f"{key} {a} vs {b}")
    return regions, dict(checked=required, matched=matched, max_delta=worst, issues=problems,
                         enabled_checks=state_checks, enabled_differences=disabled, differences=differences)


def pixels(win, mac, regions, name):
    width, height = round(regions["bar"][2]), round(sum(regions["bottom"][1::2]))
    check(win.size == (width, height), f"reference size {name}")
    check(mac.size in ((width, height), (width*2, height*2)), f"macOS backing size {name}: {mac.size}")
    if win.size != mac.size:
        mac = mac.resize(win.size, Image.Resampling.LANCZOS)
    diff = ImageChops.difference(win, mac)
    planes = diff.split()
    peak = ImageChops.lighter(ImageChops.lighter(planes[0], planes[1]), planes[2])
    mae, changed, area = 0, 0, 0
    by_region = {}
    for key in PANELS[:7]:
        x, y, w, h = [round(i) for i in regions[key]]
        if w <= 0 or h <= 0:
            continue
        bounds = x, y, x+w, y+h
        total = sum(ImageStat.Stat(diff.crop(bounds)).sum)/3
        over = sum(peak.crop(bounds).histogram()[17:])
        by_region[key] = {"mae": round(total/(w*h), 3), "over16_pct": round(100*over/(w*h), 2)}
        if key != "canvas" or name == "grid":
            changed += over
            mae += total
            area += w*h
    result = {"width": width, "height": height, "ui_mae": round(mae/area, 3),
              "ui_over16": round(changed*100/area, 2), "by_region": by_region,
              "full_mae": round(sum(ImageStat.Stat(diff).mean)/3, 3)}
    # A blank photo must not disappear into the UI-only score.
    if result["ui_mae"] > 12 or by_region["canvas"]["mae"] > 10:
        result["issues"] = ["large visual difference in UI or photo canvas"]
    return result, diff.point(lambda v: min(255, v*4))


def compare(reference, folder, output, arch):
    target = output / arch
    target.mkdir(parents=True, exist_ok=True)
    expected, observed = states(reference), states(folder)
    win_layout, mac_layout = geometry(reference), geometry(folder)
    records = {}
    for name in SCENES:
        source = name + ".png"
        win = Image.open(reference / source).convert("RGB")
        mac = Image.open(folder / source).convert("RGB")
        boxes, data = compare_layout(name, win_layout, mac_layout)
        data["state"] = observed[name]
        if expected[name] != observed[name]:
            data["issues"].append(f"selection {expected[name]} vs {observed[name]}")
        visual, delta = pixels(win, mac, boxes, name)
        data["issues"].extend(visual.pop("issues", []))
        data.update(visual)
        records[name] = data
        shutil.copyfile(folder / source, target / source)
        delta.save(target / (name + "-diff.png"))
        print(f"{arch} {name} {data['matched']}/{data['checked']} shared hits, "
              f"UI MAE {data['ui_mae']}, over 16 {data['ui_over16']}%, {data['issues']}", flush=True)
    for item in ("states.csv", "geometry.csv"):
        shutil.copyfile(folder / item, target / item)
    return records


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("reference", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--arm64", type=Path)
    parser.add_argument("--x86_64", type=Path)
    args = parser.parse_args()
    report = {"sha": os.environ.get("GITHUB_SHA", "local"), "scenes": SCENES, "results": {}}
    output = args.output
    output.mkdir(exist_ok=True, parents=True)
    original = output / "windows"
    original.mkdir(exist_ok=True)
    for item in ("states.csv", "geometry.csv", *(s+".png" for s in SCENES)):
        shutil.copyfile(args.reference / item, original / item)
    for arch in ("arm64", "x86_64"):
        folder = getattr(args, arch)
        if folder:
            report["results"][arch] = compare(args.reference, folder, output, arch)
    check(report["results"], "no native results")
    raw = json.dumps(report, ensure_ascii=False, indent=2)
    (output / "data.json").write_text(raw, encoding="utf-8")
    template = Path(__file__).with_name("report.html").read_text(encoding="utf-8")
    (output / "index.html").write_text(template.replace("@@DATA@@", raw.replace("<", "\\u003c")), encoding="utf-8")
    lines = ["## Windows v3.2.0 and macOS", "", "| Host | Scene | Hits | UI MAE | >16 | Result |",
             "| --- | --- | ---: | ---: | ---: | --- |"]
    failures = 0
    for arch, results in report["results"].items():
        for name, row in results.items():
            failures += bool(row["issues"])
            status = "FAIL" if row["issues"] else "PASS"
            lines.append(f"| {arch} | {name} | {row['matched']}/{row['checked']} | "
                         f"{row['ui_mae']} | {row['ui_over16']}% | {status} |")
    lines.extend(["", "MAE is the mean absolute RGB error on a 0–255 scale. "
                  "UI excludes the main photo except in grid mode. The full image is checked separately. "
                  "See the ui-comparison artifact for full-resolution images, differences and matching rules."])
    if "GITHUB_STEP_SUMMARY" in os.environ:
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as f:
            print("\n".join(lines), file=f)
    check(not failures, f"{failures} UI comparisons failed")


if __name__ == "__main__":
    main()
