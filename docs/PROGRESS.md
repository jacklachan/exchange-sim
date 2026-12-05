# PROGRESS

Build log against SPEC.pdf section 7. A gate is green only when `./verify.sh` passes with it included.

## Gate status

| Gate | Scope | Status |
|------|-------|--------|
| 0 | Scaffold: CMake, in-repo test framework, verify.sh with container ban, Vite shell | green |

## Deviations and decisions

- **Test framework is written in-repo** (`tests/framework/test.hpp`, ~100 lines: `TEST_CASE`,
  `CHECK`/`REQUIRE`/`CHECK_EQ`, runner with counts and per-test timings) instead of vendoring
  doctest/Catch2, so the build needs no downloads.
- **verify.sh ban list** covers the containers named in the spec plus `std::list`, `std::deque`,
  `std::unordered_set`, `std::multiset/multimap` and the headers `<map> <set> <unordered_*> <list>
  <deque> <queue> <random>`. It also rejects wall-clock / unseeded randomness in `engine/` and
  `<thread>` anywhere in `engine/` except `engine/market/threaded_gateway.hpp` (keeps the
  matching core WASM-compilable).
- **Web shell** is hand-written (package.json, vite.config.ts, tsconfig.json, index.html,
  src/main.tsx): React 19 + TypeScript + Vite 7. `SKIP_WEB=1 ./verify.sh` skips the npm step.
