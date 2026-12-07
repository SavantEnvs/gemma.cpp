#!/usr/bin/env bash
# mayhem/build.sh — builds gemma.cpp's libgemma (sanitized) + the fuzz harnesses, and upstream's
# own unit tests (normal flags) for mayhem/test.sh. Runs as `mayhem` in /mayhem; re-runnable and
# air-gapped (all FetchContent deps come from /opt/toolchains/deps, see mayhem/Dockerfile).
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH

: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${STANDALONE_FUZZ_MAIN:=/opt/mayhem/StandaloneFuzzTargetMain.c}"
export CC CXX

cd "$SRC"
DEPS=/opt/toolchains/deps
# HWY_COMPILE_ONLY_STATIC: compile Highway's SIMD code for the baseline target only instead of once
# per attainable target (foreach_target). Same code, one copy — it keeps the ASan build in minutes.
HWY_ONE="-DHWY_COMPILE_ONLY_STATIC=1"
CMAKE_COMMON=(
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  -DHWY_ENABLE_TESTS=OFF -DHWY_ENABLE_EXAMPLES=OFF -DHWY_ENABLE_INSTALL=OFF
  -DSPM_ENABLE_SHARED=OFF
  -DFETCHCONTENT_FULLY_DISCONNECTED=ON
  -DFETCHCONTENT_SOURCE_DIR_HIGHWAY=$DEPS/highway-2a16a50ff61071bb25ddef0ce35d92b0e2b9c579/src
  -DFETCHCONTENT_SOURCE_DIR_SENTENCEPIECE=$DEPS/sentencepiece-53de76561cfc149d3c01037f0595669ad32a5e7c/src
  -DFETCHCONTENT_SOURCE_DIR_JSON=$DEPS/json-9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03/src
  -DFETCHCONTENT_SOURCE_DIR_HTTPLIB=$DEPS/httplib-5c1a34e766817cf0865ca8bc5af5edeb0f9b2df4/src
  -DFETCHCONTENT_SOURCE_DIR_BENCHMARK=$DEPS/benchmark-015d1a091af6937488242b70121858bce8fd40e9/src
)

# 1) Sanitized libgemma (the fuzzed code) — build dir is gitignored by upstream's `build-*/`.
FB="$SRC/mayhem/build-fuzz"
# -fsanitize=fuzzer-no-link: SanCov edge instrumentation on the library itself, not just the harness.
F="$SANITIZER_FLAGS -fsanitize=fuzzer-no-link $DEBUG_FLAGS $HWY_ONE"
cmake -S "$SRC" -B "$FB" "${CMAKE_COMMON[@]}" -DCMAKE_C_FLAGS="$F" -DCMAKE_CXX_FLAGS="$F"
cmake --build "$FB" --target libgemma -j"$MAYHEM_JOBS"

SPM_SRC=$DEPS/sentencepiece-53de76561cfc149d3c01037f0595669ad32a5e7c/src
HWY_SRC=$DEPS/highway-2a16a50ff61071bb25ddef0ce35d92b0e2b9c579/src
LIBS=("$FB/libgemma.a" "$FB/_deps/sentencepiece-build/src/libsentencepiece.a"
      "$FB/_deps/highway-build/libhwy_contrib.a" "$FB/_deps/highway-build/libhwy.a" -lpthread)
INC=(-I"$SRC" -I"$HWY_SRC" -I"$SPM_SRC" -I"$SPM_SRC/src" -I"$FB/_deps/sentencepiece-build/src")

# 2) Harnesses: libFuzzer binary + standalone reproducer each, LSan off at build time.
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c "$SRC/mayhem/lsan_off.cc" -o "$FB/lsan_off.o"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o "$FB/standalone_main.o"
for h in fuzz_blob_reader fuzz_model_config fuzz_ppm; do
  $CXX -std=c++17 $SANITIZER_FLAGS -fsanitize=fuzzer-no-link $DEBUG_FLAGS $HWY_ONE "${INC[@]}" -c "$SRC/mayhem/harnesses/$h.cc" -o "$FB/$h.o"
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "$FB/$h.o" "$FB/lsan_off.o" "${LIBS[@]}" -o "$SRC/$h"
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS "$FB/$h.o" "$FB/standalone_main.o" "$FB/lsan_off.o" "${LIBS[@]}" -o "$SRC/$h-standalone"
done

# 3) Upstream's own unit tests (every GEMMA_TEST_FILES suite that needs no model weights), NORMAL
#    flags, separate build tree. Left out: gemma_test and paligemma_test (need real weights files),
#    bench_matmul (a benchmark, not a test). The list is shared with mayhem/test.sh.
source "$SRC/mayhem/test_suites.sh"
TB="$SRC/mayhem/build-tests"
T="$COVERAGE_FLAGS $HWY_ONE"
cmake -S "$SRC" -B "$TB" "${CMAKE_COMMON[@]}" -DGEMMA_ENABLE_TESTS=ON \
  -DCMAKE_PROJECT_gemma_INCLUDE="$SRC/mayhem/find_gtest.cmake" \
  -DCMAKE_C_FLAGS="$T" -DCMAKE_CXX_FLAGS="$T"
cmake --build "$TB" --target "${GEMMA_ORACLE_SUITES[@]}" -j"$MAYHEM_JOBS"
