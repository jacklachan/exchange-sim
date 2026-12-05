cmake_minimum_required(VERSION 3.20)
project(exchange_sim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(ES_INVARIANTS "Check section-8 invariants (ES_ASSERT + per-event checks) in this build" ON)
option(ES_TSAN "Build with -fsanitize=thread (Linux GCC/Clang; not available on MinGW)" OFF)

# Engine: header-heavy library. The matching core uses no threads/OS calls so it can
# later be compiled to WebAssembly; threads live only in engine/market/threaded_gateway.hpp.
file(GLOB ES_ENGINE_SOURCES CONFIGURE_DEPENDS engine/*/*.cpp)
if(ES_ENGINE_SOURCES)
  add_library(es_engine STATIC ${ES_ENGINE_SOURCES})
  target_include_directories(es_engine PUBLIC ${CMAKE_SOURCE_DIR})
  set(ES_ENGINE_SCOPE PUBLIC)
else()
  add_library(es_engine INTERFACE)
  target_include_directories(es_engine INTERFACE ${CMAKE_SOURCE_DIR})
  set(ES_ENGINE_SCOPE INTERFACE)
endif()
target_compile_options(es_engine ${ES_ENGINE_SCOPE} -Wall -Wextra)
if(ES_INVARIANTS)
  target_compile_definitions(es_engine ${ES_ENGINE_SCOPE} ES_INVARIANTS=1)
endif()
if(ES_TSAN)
  target_compile_options(es_engine ${ES_ENGINE_SCOPE} -fsanitize=thread -g)
  target_link_options(es_engine ${ES_ENGINE_SCOPE} -fsanitize=thread)
endif()

file(GLOB ES_TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)
add_executable(es_tests ${ES_TEST_SOURCES})
target_link_libraries(es_tests PRIVATE es_engine)
find_package(Threads REQUIRED)
target_link_libraries(es_tests PRIVATE Threads::Threads)

# Compile-time variants of the engine (engine/book/order_book.hpp: DefaultLevels / BookTrace):
# skip-list levels, flat-array levels, and structure tracing on. Each reruns the book
# differential tests and the scenario golden-hash tests, so all variants must behave identically.
foreach(variant LEVELS_SKIPLIST LEVELS_FLAT TRACE)
  string(TOLOWER ${variant} v)
  string(REPLACE "levels_" "" v ${v})
  add_executable(es_tests_${v} tests/test_main.cpp tests/test_differential.cpp tests/test_differential_all_types.cpp
                 tests/test_scenarios.cpp ${ES_ENGINE_SOURCES})
  target_include_directories(es_tests_${v} PRIVATE ${CMAKE_SOURCE_DIR})
  target_compile_options(es_tests_${v} PRIVATE -Wall -Wextra)
  target_compile_definitions(es_tests_${v} PRIVATE ES_${variant}=1)
  if(ES_INVARIANTS)
    target_compile_definitions(es_tests_${v} PRIVATE ES_INVARIANTS=1)
  endif()
endforeach()

add_subdirectory(bench)
