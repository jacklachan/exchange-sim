# Phase-9 benchmarks: header-only engine book, no invariant sweeps, Release flags.
# es_bench_nopool swaps the object pool for new/delete (ES_NO_POOL) for the pool comparison.
foreach(t es_bench es_bench_nopool)
  add_executable(${t} ${CMAKE_CURRENT_SOURCE_DIR}/bench.cpp)
  target_include_directories(${t} PRIVATE ${CMAKE_SOURCE_DIR})
  target_compile_options(${t} PRIVATE -Wall -Wextra)
endforeach()
target_compile_definitions(es_bench_nopool PRIVATE ES_NO_POOL=1)
