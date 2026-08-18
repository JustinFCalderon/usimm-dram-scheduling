#!/usr/bin/env bash
# fetch-usimm.sh -- obtain pristine USIMM v1.3 without redistributing it.
#
# USIMM is distributed under the CRAPL v0 beta 1, which grants ONLY a licence
# to use the program to validate published scientific claims, and otherwise
# reserves all rights.  This repository therefore contains no copy of it.
# This script fetches it from the authors and verifies it byte-for-byte.
#
# Usage:
#   ./fetch-usimm.sh                 fetch, verify against the pinned hash, unpack
#   ./fetch-usimm.sh --record        fetch, RECORD the hash (bootstrap; run once)
#   ./fetch-usimm.sh --crosscheck DIR  additionally diff the unpacked tree
#                                      against an existing pristine copy at DIR
 
set -euo pipefail
 
URL="http://www.cs.utah.edu/~rajeev/usimm-v1.3.tar.gz"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TARBALL="$HERE/usimm-v1.3.tar.gz"
TREE="$HERE/usimm-v1.3"
SUMS="$HERE/checksums.txt"
 
RECORD=0
CROSSCHECK=""
while [ $# -gt 0 ]; do
  case "$1" in
    --record)     RECORD=1; shift ;;
    --crosscheck) CROSSCHECK="${2:?--crosscheck needs a directory}"; shift 2 ;;
    *) echo "unknown argument: $1" >&2; exit 2 ;;
  esac
done
 
# --- self-check: refuse to run if this directory is not ignored by git -------
if git -C "$HERE" rev-parse --git-dir >/dev/null 2>&1; then
  if ! git -C "$HERE" check-ignore -q "$TREE/probe"; then
    echo "REFUSING: $TREE is not gitignored. Fix .gitignore first." >&2
    exit 3
  fi
fi
 
# --- fetch (resumable) ------------------------------------------------------
echo "==> fetching $URL"
curl -fL -C - --retry 3 --retry-delay 5 -o "$TARBALL" "$URL"
ACTUAL="$(sha256sum "$TARBALL" | awk '{print $1}')"
echo "==> tarball sha256: $ACTUAL"
echo "==> tarball bytes : $(stat -c%s "$TARBALL")"
 
# --- pin: record once, verify forever --------------------------------------
if [ "$RECORD" -eq 1 ]; then
  {
    echo "# USIMM v1.3 upstream artifact, recorded $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "# source: $URL"
    echo "$ACTUAL  usimm-v1.3.tar.gz"
  } > "$SUMS"
  echo "==> RECORDED pin into $SUMS"
else
  if [ ! -f "$SUMS" ]; then
    echo "FAIL: $SUMS missing. Bootstrap with --record." >&2; exit 4
  fi
  EXPECTED="$(awk '$2=="usimm-v1.3.tar.gz"{print $1}' "$SUMS")"
  if [ "$ACTUAL" != "$EXPECTED" ]; then
    echo "FAIL: tarball hash mismatch." >&2
    echo "  expected $EXPECTED" >&2
    echo "  actual   $ACTUAL"   >&2
    exit 5
  fi
  echo "==> pin VERIFIED against $SUMS"
fi
 
# --- unpack -----------------------------------------------------------------
rm -rf "$TREE"
mkdir -p "$TREE"
echo "==> unpacking"
tar xzf "$TARBALL" -C "$TREE" --strip-components=1
echo "==> unpacked $(find "$TREE" -type f | wc -l) files"
 
# --- per-file manifest ------------------------------------------------------
MANIFEST="$HERE/tree-sha256.txt"
( cd "$TREE" && find . -type f ! -path "./output/*" -print0 \
    | sort -z | xargs -0 sha256sum ) > "$MANIFEST"
echo "==> wrote per-file manifest: $MANIFEST ($(wc -l < "$MANIFEST") files)"
 
# --- optional cross-check against an existing pristine copy -----------------
if [ -n "$CROSSCHECK" ]; then
  echo "==> cross-checking against $CROSSCHECK"
  DIFFS=0
  while read -r sum path; do
    other="$CROSSCHECK/${path#./}"
    if [ ! -f "$other" ]; then
      echo "  MISSING-IN-CROSSCHECK  $path"; DIFFS=$((DIFFS+1)); continue
    fi
    osum="$(sha256sum "$other" | awk '{print $1}')"
    if [ "$osum" != "$sum" ]; then
      echo "  DIFFERS                $path"; DIFFS=$((DIFFS+1))
    fi
  done < "$MANIFEST"
  echo "==> cross-check differences: $DIFFS"
  [ "$DIFFS" -eq 0 ] || exit 6
fi
 
echo "==> OK"