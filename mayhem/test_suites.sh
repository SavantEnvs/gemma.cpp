# mayhem/test_suites.sh — sourced by mayhem/build.sh (builds them) and mayhem/test.sh (runs them).
# Every upstream GEMMA_TEST_FILES suite that runs without model weights. Left out, with reasons:
#   gemma_test, paligemma_test — need real weights/tokenizer files (GemmaEnv), not in the repo.
#   bench_matmul               — a benchmark, not a test.
#   dot_test                   — does not compile upstream at this commit: ops/dot_test.cc:944 and
#                                :1134 construct the aggregate PackedSpan<T> with (ptr, num) parens.
#   nuq_test                   — 0 tests: every case is under #if GEMMA_ENABLE_NUQ
#                                (compression/nuq_test.cc:518), off in upstream's default build.
#   threading_test             — does not link with upstream's CMake: it calls hwy::Stats::ToString,
#                                but highway 2a16a50's CMakeLists.txt does not compile hwy/stats.cc.
GEMMA_ORACLE_SUITES=(
  compress_test distortion_test sfp_test
  flash_attention_test tensor_info_test
  blob_store_test fields_test
  matmul_test ops_test
  image_test
  basics_test
)
