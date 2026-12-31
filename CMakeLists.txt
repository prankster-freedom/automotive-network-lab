cmake_minimum_required(VERSION 3.30)

# CMake 3.30 以降の新規ポリシー（URL ダウンロード時刻・FetchContent 最適化）を明示
cmake_policy(SET CMP0135 NEW)

project(automotive_network_lab VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ANL_BUILD_TESTS "Build L1/L2 test suites" ON)

# コンパイラフラグ（if(MSVC)）と OS API 定義（if(WIN32)）を厳格分離する（ARC-BUILD-002）。
# clang-cl では WIN32 / MSVC / CMAKE_CXX_COMPILER_ID==Clang が同時に真となり、
# 直接指定時は C++ 例外が既定無効のため /EHsc が必須となる。
function(anl_configure_target target_name)
  if(MSVC)
    target_compile_options(${target_name} PRIVATE /EHsc /utf-8 /W4)
  else()
    target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  if(WIN32)
    target_compile_definitions(${target_name}
      PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
        _WIN32_WINNT=0x0A00
    )
  endif()
endfunction()

find_package(Threads REQUIRED)
find_package(hdr_histogram CONFIG REQUIRED)
find_package(glaze CONFIG REQUIRED)

set(ANL_HDR_HISTOGRAM_TARGET
  $<IF:$<TARGET_EXISTS:hdr_histogram::hdr_histogram>,hdr_histogram::hdr_histogram,hdr_histogram::hdr_histogram_static>
)

# Perfetto C SDK v60.0（公式リリース資産・SHA256 固定）
include(FetchContent)
FetchContent_Declare(
  perfetto_c
  URL "https://github.com/google/perfetto/releases/download/v60.0/perfetto-c-sdk-src.zip"
  URL_HASH SHA256=715e9ef7080690749620a4e39899b1efb57807042110c93175ec5d09d5097002
)
FetchContent_MakeAvailable(perfetto_c)

add_library(perfetto_c_sdk STATIC "${perfetto_c_SOURCE_DIR}/perfetto_c.cc")
target_compile_features(perfetto_c_sdk PRIVATE cxx_std_17)
target_include_directories(perfetto_c_sdk SYSTEM PUBLIC "${perfetto_c_SOURCE_DIR}")
if(MSVC)
  target_compile_options(perfetto_c_sdk PRIVATE /EHsc /utf-8 /w)
else()
  target_compile_options(perfetto_c_sdk PRIVATE -w)
endif()
if(WIN32)
  target_compile_definitions(perfetto_c_sdk
    PRIVATE
      WIN32_LEAN_AND_MEAN
      NOMINMAX
      _CRT_SECURE_NO_WARNINGS
      _WIN32_WINNT=0x0A00
  )
  target_link_libraries(perfetto_c_sdk PUBLIC ws2_32)
else()
  target_link_libraries(perfetto_c_sdk PUBLIC Threads::Threads)
endif()

# ---- engine/core ----
add_library(anl_core STATIC
  engine/core/arena_buffer.cpp
  engine/core/clock_strategy.cpp
  engine/core/process_metrics.cpp
)
target_compile_features(anl_core PUBLIC cxx_std_20)
target_include_directories(anl_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
anl_configure_target(anl_core)
if(WIN32)
  target_link_libraries(anl_core PUBLIC winmm psapi)
endif()

# ---- engine/transport ----
set(ANL_TRANSPORT_SOURCES
  engine/transport/can_transport.cpp
  engine/transport/pcapng_writer.cpp
  engine/transport/virtual_can_broker.cpp
  engine/transport/fault_injection_queue.cpp
)
if(WIN32)
  list(APPEND ANL_TRANSPORT_SOURCES engine/transport/win/winsock_transport.cpp)
else()
  list(APPEND ANL_TRANSPORT_SOURCES engine/transport/posix/posix_socket_transport.cpp)
endif()

add_library(anl_transport STATIC ${ANL_TRANSPORT_SOURCES})
target_compile_features(anl_transport PUBLIC cxx_std_20)
target_include_directories(anl_transport PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(anl_transport PUBLIC anl_core)
if(WIN32)
  target_link_libraries(anl_transport PUBLIC ws2_32)
endif()
anl_configure_target(anl_transport)

# ---- engine/platform ----
add_library(anl_platform STATIC
  engine/platform/platform_stage.cpp
  engine/platform/platform_presets.cpp
)
target_compile_features(anl_platform PUBLIC cxx_std_20)
target_include_directories(anl_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(anl_platform PUBLIC anl_core)
anl_configure_target(anl_platform)

# ---- engine/profiling ----
# glaze 9.1.0 は cxx_std_23 を要求するため、公開ヘッダに glaze を露出させず PRIVATE リンクとする。
add_library(anl_profiling STATIC
  engine/profiling/metrics_aggregator.cpp
  engine/profiling/summary_exporter.cpp
  engine/profiling/perfetto_exporter.cpp
)
target_compile_features(anl_profiling PUBLIC cxx_std_20)
target_include_directories(anl_profiling PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(anl_profiling
  PUBLIC
    anl_core
  PRIVATE
    perfetto_c_sdk
    glaze::glaze
    ${ANL_HDR_HISTOGRAM_TARGET}
    Threads::Threads
)
anl_configure_target(anl_profiling)

# ---- Tests (L1 Unit / L2 Integration) ----
if(ANL_BUILD_TESTS)
  enable_testing()
  find_package(GTest CONFIG REQUIRED)

  function(anl_add_test test_name test_label source_file)
    add_executable(${test_name} ${source_file})
    target_compile_features(${test_name} PRIVATE cxx_std_20)
    target_link_libraries(${test_name} PRIVATE GTest::gtest_main ${ARGN})
    anl_configure_target(${test_name})
    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES LABELS "${test_label}")
  endfunction()

  # L1 単体テスト（doc/ADS.md 7 章 ARC-MAP-001 準拠）
  anl_add_test(core_clock_test     L1 tests/unit/core_clock_test.cpp     anl_core)
  anl_add_test(arena_test          L1 tests/unit/arena_test.cpp          anl_core)
  anl_add_test(vcan_arbiter_test   L1 tests/unit/vcan_arbiter_test.cpp   anl_transport)
  anl_add_test(fault_queue_test    L1 tests/unit/fault_queue_test.cpp    anl_transport)
  anl_add_test(platform_stage_test L1 tests/unit/platform_stage_test.cpp anl_platform)
  anl_add_test(profile_cdf_test    L1 tests/unit/profile_cdf_test.cpp    anl_platform)
  anl_add_test(ring_buffer_test    L1 tests/unit/ring_buffer_test.cpp    anl_profiling)
  anl_add_test(metrics_calc_test   L1 tests/unit/metrics_calc_test.cpp   anl_profiling)

  # L2 結合・契約テスト（doc/ADS.md 7 章 ARC-MAP-001 準拠）
  anl_add_test(clock_diag_test        L2 tests/integration/clock_diag_test.cpp        anl_core)
  anl_add_test(vcan_pcapng_test       L2 tests/integration/vcan_pcapng_test.cpp       anl_transport)
  target_compile_definitions(vcan_pcapng_test
    PRIVATE
      ANL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  anl_add_test(loopback_ip_test       L2 tests/integration/loopback_ip_test.cpp       anl_transport)
  anl_add_test(platform_pipeline_test L2 tests/integration/platform_pipeline_test.cpp anl_platform anl_profiling)
  anl_add_test(perfetto_export_test   L2 tests/integration/perfetto_export_test.cpp   anl_profiling)
  target_compile_definitions(perfetto_export_test
    PRIVATE
      ANL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
endif()
