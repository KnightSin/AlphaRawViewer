#!/bin/bash
# Fetch only the public originals exercised by the macOS CI tests.
set -euo pipefail
manifest="$(dirname "$0")/../tools/brand-samples.csv"
dest="${1:?expected destination directory}"
mkdir -p "$dest"
for name in iss030e122639.NEF IMG_0483_craw.CR3; do
    row=$(awk -F, -v name="$name" '$1 == name {sub(/\r$/, ""); print; exit}' "$manifest")
    IFS=, read -r file hash url <<< "$row"
    [[ "$file" == "$name" && "$url" == https://raw.githubusercontent.com/* ]]
    curl --fail --show-error --silent --location --proto '=https' --retry 3 --max-time 120 "$url" -o "$dest/$file"
    printf '%s  %s\n' "$hash" "$dest/$file" | shasum -a 256 -c -
done
# Exercise scrolling and multi-selection without downloading additional files.
mkdir -p "$dest/gallery"
for i in {1..12}; do
    printf -v number '%02d' "$i"
    cp "$dest/iss030e122639.NEF" "$dest/gallery/Nikon-$number.NEF"
    cp "$dest/IMG_0483_craw.CR3" "$dest/gallery/Canon-$number.CR3"
done
