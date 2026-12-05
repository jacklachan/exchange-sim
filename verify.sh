#!/usr/bin/env bash
# Builds everything and runs every gate check so far. Exits non-zero on any failure.
# Env: SKIP_WEB=1 skips the npm build; BUILD_DIR overrides build/verify.
set -euo pipefail
cd "$(dirname "$0")"
BUILD_DIR=${BUILD_DIR:-build/verify}
start=$(date +%s)
step() { echo; echo "=== $* ==="; }

step "Container / determinism ban under engine/"
banned='std::(map|set|multimap|multiset|priority_queue|unordered_map|unordered_set|list|deque)\b|#include *<(map|set|unordered_map|unordered_set|list|deque|queue|random)>'
if grep -rnE "$banned" engine/; then echo "FAIL: banned standard container in engine/"; exit 1; fi
# No wall clock / unseeded randomness in the engine.
if grep -rnE 'random_device|system_clock|steady_clock|high_resolution_clock|\brand\(|\bsrand\(|\btime\(' engine/; then
  echo "FAIL: wall-clock or unseeded randomness in engine/"; exit 1; fi
# Threads only in the native gateway (keeps the matching core WASM-friendly).
if grep -rlE '#include *<thread>' engine/ | grep -v 'engine/market/threaded_gateway.hpp'; then
  echo "FAIL: <thread> outside engine/market/threaded_gateway.hpp"; exit 1; fi
echo "ok"

step "Configure + build (Release, -O2, invariants ON)"
GEN=()
if command -v ninja >/dev/null; then GEN=(-G Ninja); else GEN=(-G "MinGW Makefiles"); fi
cmake -S . -B "$BUILD_DIR" "${GEN[@]}" -DCMAKE_BUILD_TYPE=Release -DES_INVARIANTS=ON >/dev/null
cmake --build "$BUILD_DIR" -j

step "Unit / oracle / golden / differential / exchange tests"
"$BUILD_DIR/es_tests"

step "Engine variants: skip-list levels, flat-array levels, tracing on (differential + scenario hashes)"
for v in skiplist flat trace; do echo "--- es_tests_$v"; "$BUILD_DIR/es_tests_$v" | grep -vF "[ OK ]"; done

step "Benchmark harness smoke run (1/1000 size; the real run is bench/run.sh)"
"$BUILD_DIR/bench/es_bench" --smoke 2>/dev/null && "$BUILD_DIR/bench/es_bench_nopool" --smoke 2>/dev/null && echo "ok"

if [[ "${SKIP_WEB:-0}" != "1" ]]; then
  step "Web app shell (npm install + build)"
  ( cd web && { [[ -d node_modules ]] || npm install --no-audit --no-fund; } && npm run build )
fi

echo; echo "verify.sh: ALL GREEN in $(( $(date +%s) - start )) s"
