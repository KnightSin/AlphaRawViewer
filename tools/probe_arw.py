"""Inspect Sony RAW previews without writing to the photo. Requires Pillow.

This diagnostic reads trusted, little-endian ARW, SR2, and SRF samples.
All offsets refer to the start of the file.
"""

import argparse
import io
import math
import os
import struct
from pathlib import Path
from time import perf_counter_ns

from PIL import Image, features


def probe(path, runs):
    with path.open("rb") as stream:
        size = os.fstat(stream.fileno()).st_size

        def read(offset, length):
            if offset < 0 or length < 0 or length > min(size - offset, 32 * 1024**2):
                raise ValueError(f"Unexpected offset/length: {offset}, {length}")
            stream.seek(offset)
            data = stream.read(length)
            if len(data) != length:
                raise ValueError("Truncated RAW")
            return data

        def directory(offset):
            count, = struct.unpack("<H", read(offset, 2))
            if not 0 < count <= 2048:
                raise ValueError("Unexpected IFD size")
            entries = read(offset + 2, 12 * count)
            tags = {tag: (fmt, n, v) for tag, fmt, n, v in struct.iter_unpack("<HHII", entries)}
            link, = struct.unpack("<I", read(offset + 2 + len(entries), 4))
            return tags, link

        def scalar(tags, tag):
            fmt, n, v = tags[tag]
            if n != 1 or fmt not in (1, 3, 4):
                raise ValueError(f"Unexpected TIFF tag {tag:#x}")
            return v & {1: 255, 3: 65535, 4: 4294967295}[fmt]

        def focus_data(tags, tag, fmt, count, words):
            if tag not in tags:
                return None
            kind, length, offset = tags[tag]
            if (kind, length) != (fmt, count):
                return None
            return struct.unpack(f"<{words}H", read(offset, words * 2))

        if read(0, 4) != b"II*\0":
            raise ValueError("Expected little-endian TIFF")
        first, = struct.unpack("<I", read(4, 4))
        root, _ = directory(first)
        def ascii_tag(tag):
            kind, length, offset = root[tag]
            if kind != 2 or not 0 < length <= 64:
                raise ValueError("Invalid camera identification")
            data = read(offset, length) if length > 4 else struct.pack("<I", offset)[:length]
            return data.rstrip(b"\0 ").decode("ascii")

        model = ascii_tag(0x0110)
        if ascii_tag(0x010F).upper() != "SONY" or not model or 0xC612 in root:
            raise ValueError("Expected a Sony RAW file")
        orientation = scalar(root, 0x0112) if 0x0112 in root else 1
        print(f"{path.name}: {model}, {size:,} bytes, orientation={orientation}")
        exif, _ = directory(scalar(root, 0x8769))
        if 0x927C in exif and path.suffix.lower() == ".arw":
            offset = exif[0x927C][2]
            if read(offset, 9) == b"SONY DSC ":
                offset += 12
            sony, _ = directory(offset)
            # Sony MakerNotes; raw fields only. A center value may be a fallback.
            print("  FocusLocation:", focus_data(sony, 0x2027, 3, 4, 4))
            print("  FocusFrameSize:", focus_data(sony, 0x2037, 7, 6, 3))
            for tag in (0x201B, 0x2029):
                if tag in sony:
                    print(f"  Sony {tag:#x}:", scalar(sony, tag))

        offset = first
        seen = set()
        while offset:
            if offset in seen or len(seen) >= 16:
                raise ValueError("Circular or excessive IFD chain")
            seen.add(offset)
            tags, offset = directory(offset)
            if not (0x0201 in tags and 0x0202 in tags):
                continue
            start, length = scalar(tags, 0x0201), scalar(tags, 0x0202)
            jpeg = read(start, length)
            with Image.open(io.BytesIO(jpeg), formats=["JPEG"]) as img:
                print(f"  IFD{len(seen)-1} {img.width}x{img.height} at {start:,}, {length:,} bytes")
                img.verify()
            if runs:
                bench(jpeg, runs)


def bench(jpeg, runs):
    """Time one serial in-memory JPEG open + decode, excluding I/O and display."""
    elapsed = []
    for i in range(runs + 5):
        source = io.BytesIO(jpeg)
        t = perf_counter_ns()
        with Image.open(source, formats=["JPEG"]) as img:
            img.load()
            duration = perf_counter_ns() - t
        if i >= 5:
            elapsed.append(duration / 1e6)
    elapsed.sort()
    for p in (50, 95):
        print(f"    p{p}: {elapsed[math.ceil(runs*p/100)-1]:.2f} ms")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", nargs="+", type=Path)
    parser.add_argument("--runs", type=int, default=0, help="number of timed JPEG decodes")
    args = parser.parse_args()
    if args.runs < 0:
        parser.error("--runs must be non-negative")
    print("Pillow", Image.__version__, "libjpeg-turbo", features.version_feature("libjpeg_turbo"))
    for sample in args.samples:
        probe(sample, args.runs)
