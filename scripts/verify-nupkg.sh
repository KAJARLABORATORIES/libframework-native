#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 ]]; then
  echo "Usage: $0 <path-to-nupkg>" >&2
  exit 1
fi

nupkg="$1"
if [[ ! -f "$nupkg" ]]; then
  echo "ERROR: Package not found: $nupkg" >&2
  exit 1
fi

required_entries=(
  "README.md"
  "LICENSE"
  "THIRD-PARTY-NOTICES.md"
  "runtimes/win-x64/native/kl_audio.dll"
  "runtimes/linux-x64/native/libkl_audio.so"
  "runtimes/osx-arm64/native/libkl_audio.dylib"
)

if command -v python3 >/dev/null 2>&1; then
  python3 - "$nupkg" "${required_entries[@]}" <<'PY'
import sys, zipfile

nupkg_path = sys.argv[1]
required = sys.argv[2:]

with zipfile.ZipFile(nupkg_path, 'r') as zf:
    infos = {info.filename: info for info in zf.infolist()}
    missing = [path for path in required if path not in infos]
    empty = [path for path in required if path in infos and infos[path].file_size == 0]

if missing:
    print(f"ERROR: Missing required entries in {nupkg_path}:", file=sys.stderr)
    for item in missing:
        print(f"  - {item}", file=sys.stderr)
    sys.exit(1)

if empty:
    print(f"ERROR: Empty required entries in {nupkg_path}:", file=sys.stderr)
    for item in empty:
        print(f"  - {item}", file=sys.stderr)
    sys.exit(1)

print(f"Verified {len(required)} required entries in {nupkg_path}:")
for item in required:
    print(f"  - {item} ({infos[item].file_size} bytes)")
PY
elif command -v unzip >/dev/null 2>&1; then
  listing="$(unzip -Z1 "$nupkg")"
  for entry in "${required_entries[@]}"; do
    if ! printf '%s\n' "$listing" | grep -Fxq "$entry"; then
      echo "ERROR: Missing required entry in $nupkg: $entry" >&2
      exit 1
    fi
  done
  echo "Verified ${#required_entries[@]} required entries in $nupkg."
else
  echo "ERROR: Neither python3 nor unzip is available to inspect $nupkg." >&2
  exit 1
fi
