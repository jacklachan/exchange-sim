#!/usr/bin/env bash
# Gate 9: build the benchmarks (Release), run them, write bench/results.json (+ the web copy)
# and bench/plots/*.svg. Takes a few minutes. Close other heavy programs first.
set -euo pipefail
cd "$(dirname "$0")/.."
B=build/bench
GEN=()
if command -v ninja >/dev/null; then GEN=(-G Ninja); else GEN=(-G "MinGW Makefiles"); fi
cmake -S . -B "$B" "${GEN[@]}" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$B" -j --target es_bench es_bench_nopool
start=$(date +%s)
"$B/bench/es_bench" --out "$B/raw-main.json"
"$B/bench/es_bench_nopool" --out "$B/raw-nopool.json"
echo "benchmarks took $(( $(date +%s) - start )) s"
python bench/make_results.py "$B/raw-main.json" "$B/raw-nopool.json"
