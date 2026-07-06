# cpp-options-pricer — standalone options pricing engine (C++17).
#
# Zero external dependencies: everything builds from the C++ standard
# library alone, so a fresh clone needs nothing but CMake and a compiler.
#
# Targets:
#   pricer_demo      — CLI demo: price one option three ways + Greeks + IV
#   convergence_test — the correctness gate (exits non-zero on any failure)
#   benchmark_main   — timing characteristics of the three methods

cmake_minimum_required(VERSION 3.16)
project(OptionsPricer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default to an optimized build for single-config generators: the pricing
# loops are 10-100x slower unoptimized, which makes tests crawl and
# benchmarks meaningless. (Multi-config generators pick at build time.)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_library(pricer STATIC
  src/BlackScholes.cpp
  src/BinomialTree.cpp
  src/MonteCarlo.cpp
  src/Greeks.cpp
  src/ImpliedVol.cpp
)
target_include_directories(pricer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_executable(pricer_demo src/main.cpp)
add_executable(convergence_test tests/convergence_test.cpp)
add_executable(benchmark_main benchmarks/benchmark_main.cpp)

foreach(tgt IN ITEMS pricer pricer_demo convergence_test benchmark_main)
  if(MSVC)
    target_compile_options(${tgt} PRIVATE /W4 /utf-8)
    # NOMINMAX: keep <windows.h> (if ever pulled in transitively) from
    # defining min/max macros that break std::min/std::max.
    target_compile_definitions(${tgt} PRIVATE NOMINMAX)
  else()
    target_compile_options(${tgt} PRIVATE -Wall -Wextra)
  endif()
endforeach()

foreach(tgt IN ITEMS pricer_demo convergence_test benchmark_main)
  target_link_libraries(${tgt} PRIVATE pricer)
endforeach()

# `ctest` runs the convergence gate.
enable_testing()
add_test(NAME convergence COMMAND convergence_test)
