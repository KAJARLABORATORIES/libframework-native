#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 2 ]]; then
  echo "Usage: $0 <win-x64|linux-x64|osx-arm64> <binary-path> [header-path]" >&2
  exit 1
fi

rid="$1"
binary="$2"
repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
header="${3:-$repo_root/src/kl_audio/kl_audio.h}"

if [[ ! -f "$binary" ]]; then
  echo "ERROR: Binary not found: $binary" >&2
  exit 1
fi

if [[ ! -f "$header" ]]; then
  echo "ERROR: Header not found: $header" >&2
  exit 1
fi

expected_file="$(mktemp)"
actual_file="$(mktemp)"
all_exported_file="$(mktemp)"
trap 'rm -f "$expected_file" "$actual_file" "$all_exported_file"' EXIT

# Extract canonical exported KL_AUDIO_API function names from kl_audio.h (POSIX ERE compatible with GNU and BSD sed).
grep -E '^KL_AUDIO_API[[:space:]]+' "$header" \
  | sed -E 's/^KL_AUDIO_API[[:space:]]+.*[[:space:]\*](kl_audio_[a-zA-Z0-9_]+)\(.*/\1/' \
  | sort -u > "$expected_file"

expected_count="$(wc -l < "$expected_file" | tr -d '[:space:]')"
if [[ "$expected_count" -eq 0 ]]; then
  echo "ERROR: Failed to extract any KL_AUDIO_API symbols from $header" >&2
  exit 1
fi

case "$rid" in
  win-x64)
    dumpbin_exe=""
    if command -v dumpbin >/dev/null 2>&1; then
      dumpbin_exe="$(command -v dumpbin)"
    elif [[ -x "/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe" ]]; then
      vs_path="$("/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe" -latest -products '*' -property installationPath | tr -d '\r')"
      if [[ -n "$vs_path" ]]; then
        vs_unix="$(cygpath -u "$vs_path" 2>/dev/null || echo "$vs_path")"
        dumpbin_exe="$(find "$vs_unix/VC/Tools/MSVC" -path "*/Hostx64/x64/dumpbin.exe" 2>/dev/null | head -n 1 || true)"
      fi
    fi

    if [[ -z "$dumpbin_exe" ]]; then
      echo "ERROR: dumpbin.exe not found; run from a Visual Studio developer environment." >&2
      exit 1
    fi

    binary_win="$(cygpath -w "$binary" 2>/dev/null || echo "$binary")"
    "$dumpbin_exe" //EXPORTS "$binary_win" \
      | tr -d '\r' \
      | awk '/^[[:space:]]+[0-9]+[[:space:]]+[0-9A-Fa-f]+[[:space:]]+[0-9A-Fa-f]+[[:space:]]+[A-Za-z_]/ { print $4 }' \
      | sort -u > "$all_exported_file"
    ;;

  linux-x64)
    nm -D --defined-only "$binary" \
      | awk '$2 ~ /^[A-Z]$/ { print $3 }' \
      | sed 's/@.*$//' \
      | sort -u > "$all_exported_file"
    ;;

  osx-arm64)
    archs="$(lipo -archs "$binary")"
    if [[ " $archs " != *" arm64 "* ]]; then
      echo "ERROR: Expected arm64 architecture in $binary, found: $archs" >&2
      exit 1
    fi

    nm -gU "$binary" \
      | awk '$2 ~ /^[A-Z]$/ { print $3 }' \
      | sed 's/^_//' \
      | sort -u > "$all_exported_file"
    ;;

  *)
    echo "ERROR: Unsupported RID: $rid" >&2
    exit 1
    ;;
esac

# Check for leaked third-party symbols.
leaked="$(grep -E '^(ma_|stb_vorbis_)' "$all_exported_file" || true)"
if [[ -n "$leaked" ]]; then
  echo "ERROR: Third-party symbols leaked into exported ABI of $binary:" >&2
  echo "$leaked" | head -n 25 >&2
  exit 1
fi

# Extract kl_audio_* exported symbols and compare strictly against kl_audio.h.
grep -E '^kl_audio_' "$all_exported_file" | sort -u > "$actual_file" || true

if ! diff -u "$expected_file" "$actual_file"; then
  echo "ERROR: Exported kl_audio_* symbol set in $binary does not match $header" >&2
  exit 1
fi

echo "Verified $expected_count exported kl_audio_* symbols and 0 leaked third-party symbols in $binary ($rid)."
