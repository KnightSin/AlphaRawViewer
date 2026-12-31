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
    options=(--fail --show-error --silent --location --proto '=https' --retry 3 --connect-timeout 15 --max-time 120)
    if ! curl "${options[@]}" "$url" -o "$dest/$file"; then
        # The raw content host can be unavailable on a hosted Mac. Resolve
        # the same repository, commit and path through GitHub's Contents API.
        [[ "${url#https://raw.githubusercontent.com/}" =~ ^([^/]+/[^/]+)/([0-9a-f]{40})/(.+)$ ]]
        endpoint="https://api.github.com/repos/${BASH_REMATCH[1]}/contents/${BASH_REMATCH[3]}?ref=${BASH_REMATCH[2]}"
        curl "${options[@]}" -H 'Accept: application/vnd.github.raw+json' "$endpoint" -o "$dest/$file"
    fi
    if command -v shasum >/dev/null; then
        printf '%s  %s\n' "$hash" "$dest/$file" | shasum -a 256 -c -
    else
        printf '%s  %s\n' "$hash" "$dest/$file" | sha256sum -c -
    fi
done
