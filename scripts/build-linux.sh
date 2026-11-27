#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
mode="${1:-release}"
case "$mode" in release) opposite=debug;; debug) opposite=release;; *) echo 'Use release or debug' >&2; exit 2;; esac
if command -v qmake6 >/dev/null 2>&1; then qmake_bin=qmake6; else qmake_bin=qmake; fi
mkdir -p "$root/build/$mode"
cd "$root/build/$mode"
"$qmake_bin" "$root/ParallelLab.pro" "CONFIG+=$mode" "CONFIG-=$opposite"
make -j"$(getconf _NPROCESSORS_ONLN)"
