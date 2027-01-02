cmake_minimum_required(VERSION 3.30)

# CMake 3.30 以降の新規ポリシー（URL ダウンロード時刻・FetchContent 最適化）を明示
cmake_policy(SET CMP0135 NEW)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg.json" _ANL_VCPKG_MANIFEST_JSON)
string(JSON _ANL_VCPKG_VERSION GET "${_ANL_VCPKG_MANIFEST_JSON}" "version-semver")
project(automotive_network_lab VERSION ${_ANL_VCPKG_VERSION} LANGUAGES C CXX)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

option(ANL_BUILD_TESTS "Build L1/L2 test suites" ON)
option(ANL_ENABLE_ETW "Enable Windows ETW TraceLogging profiling provider" OFF)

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
find_package(Boost CONFIG REQUIRED COMPONENTS filesystem)
find_package(httplib CONFIG REQUIRED)
find_package(ixwebsocket CONFIG REQUIRED)
find_package(fastdds CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(ngtcp2 CONFIG REQUIRED)
find_package(nghttp3 CONFIG REQUIRED)
find_package(PahoMqttCpp CONFIG REQUIRED)
find_package(Protobuf CONFIG REQUIRED)
find_package(gRPC CONFIG REQUIRED)

# 空白・括弧を含む版表記 (build id 等) でも Windows Ninja クォート崩れを防ぐためヘッダ出力する。
if(DEFINED ENV{AUTOMOTIVE_NETWORK_LAB_VERSION_OVERRIDE} AND NOT "$ENV{AUTOMOTIVE_NETWORK_LAB_VERSION_OVERRIDE}" STREQUAL "")
  set(ANL_VERSION_STRING "$ENV{AUTOMOTIVE_NETWORK_LAB_VERSION_OVERRIDE}")
else()
  set(ANL_VERSION_STRING "${PROJECT_VERSION}")
endif()
string(REPLACE "\\" "\\\\" ANL_VERSION_STRING_ESCAPED "${ANL_VERSION_STRING}")
string(REPLACE "\"" "\\\"" ANL_VERSION_STRING_ESCAPED "${ANL_VERSION_STRING_ESCAPED}")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
file(WRITE "${CMAKE_BINARY_DIR}/generated/anl_version.hpp"
  "#pragma once\n"
  "inline constexpr const char* kAnlVersionString = \"${ANL_VERSION_STRING_ESCAPED}\";\n"
)

set(ANL_HDR_HISTOGRAM_TARGET
  $<IF:$<TARGET_EXISTS:hdr_histogram::hdr_histogram>,hdr_histogram::hdr_histogram,hdr_histogram::hdr_histogram_static>
)
set(ANL_NGHTTP3_TARGET
  $<IF:$<TARGET_EXISTS:nghttp3::nghttp3>,nghttp3::nghttp3,nghttp3::nghttp3_static>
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

# ---- 外部 OSS 3 本（Tier 1: iso14229 0.11.0 / Open1722 v0.9.8 / vsomeip 3.8.0） ----
# iso14229 0.11.0: tarball 内の examples/ symlink を回避するため単一ソースを SHA256 固定取得。
set(ANL_ISO14229_DIR "${CMAKE_BINARY_DIR}/_deps/iso14229-src")
file(MAKE_DIRECTORY "${ANL_ISO14229_DIR}")
if(NOT EXISTS "${ANL_ISO14229_DIR}/iso14229.c")
  file(DOWNLOAD
    "https://raw.githubusercontent.com/driftregion/iso14229/0.11.0/iso14229.c"
    "${ANL_ISO14229_DIR}/iso14229.c"
    EXPECTED_HASH SHA256=71a29101552f55ada8f0f7d8d242322bdd18fa8e5dedc0308b764ef81b6cc53d
    TLS_VERIFY ON
  )
endif()
if(NOT EXISTS "${ANL_ISO14229_DIR}/iso14229.h")
  file(DOWNLOAD
    "https://raw.githubusercontent.com/driftregion/iso14229/0.11.0/iso14229.h"
    "${ANL_ISO14229_DIR}/iso14229.h"
    EXPECTED_HASH SHA256=6becb20f11a976ee6e37eaeeb0658add21a7324b3cb9bc8eefb867d4ae3180ef
    TLS_VERIFY ON
  )
endif()
# clang-cl では __pragma(pack(pop)) 位置の構文エラーと __builtin_bswap 再定義を回避する。
if(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND MSVC)
  file(READ "${ANL_ISO14229_DIR}/iso14229.h" _iso_h)
  string(REPLACE
    "#define ISOTP_PACKED_STRUCT(content) __pragma(pack(push, 1)) typedef struct content __pragma(pack(pop))"
    "#define ISOTP_PACKED_STRUCT(content) typedef struct __attribute__((packed)) content"
    _iso_h "${_iso_h}"
  )
  file(WRITE "${ANL_ISO14229_DIR}/iso14229.h" "${_iso_h}")
endif()
add_library(iso14229_c STATIC "${ANL_ISO14229_DIR}/iso14229.c")
target_compile_features(iso14229_c PUBLIC c_std_17)
target_include_directories(iso14229_c SYSTEM PUBLIC "${ANL_ISO14229_DIR}")
target_compile_definitions(iso14229_c PUBLIC UDS_CUSTOM_MILLIS=1 UDS_TP_ISOTP_C=1)
if(MSVC)
  target_compile_options(iso14229_c PRIVATE /utf-8 /w)
else()
  target_compile_options(iso14229_c PRIVATE -w)
endif()

# Open1722 v0.9.8: tarball 内 symlink および上流 CMake の Windows 未対応を回避。
FetchContent_Declare(
  open1722
  GIT_REPOSITORY "https://github.com/COVESA/Open1722.git"
  GIT_TAG "v0.9.8"
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR _skip_upstream_cmake_
)
FetchContent_MakeAvailable(open1722)
add_library(open1722_c STATIC
  "${open1722_SOURCE_DIR}/src/avtp/export/InlineExports.c"
)
target_compile_features(open1722_c PUBLIC c_std_17)
target_include_directories(open1722_c SYSTEM PUBLIC "${open1722_SOURCE_DIR}/include")
if(MSVC)
  target_compile_options(open1722_c PRIVATE /utf-8 /w)
else()
  target_compile_options(open1722_c PRIVATE -w)
endif()

# vsomeip 3.8.0: 上流 CMake のカスタムターゲット衝突・警告汚染を避けて直接構築。
FetchContent_Declare(
  vsomeip
  URL "https://github.com/COVESA/vsomeip/archive/refs/tags/3.8.0.tar.gz"
  URL_HASH SHA256=1eeada559420700e879f217ab3151ed98f29654c48f44b35cf098a464f650545
  SOURCE_SUBDIR _skip_upstream_cmake_
)
FetchContent_MakeAvailable(vsomeip)

set(DEFAULT_CONFIGURATION_FILE "/etc/vsomeip.json")
set(DEFAULT_CONFIGURATION_FOLDER "/etc/vsomeip")
set(VSOMEIP_BASE_PATH "/tmp")
set(VSOMEIP_UNICAST_ADDRESS "127.0.0.1")
set(VSOMEIP_DIAGNOSIS_ADDRESS "0x01")
set(VSOMEIP_ROUTING_READY_MESSAGE "SOME/IP routing ready.")
set(VSOMEIP_INTERNAL_ROUTING_READY_MESSAGE "vSomeIP routing ready.")
set(VSOMEIP_IPC_PORT_WAIT_TIME 100)
set(VSOMEIP_IPC_PORT_MAX_WAIT_TIME 10000)
configure_file(
  "${vsomeip_SOURCE_DIR}/implementation/configuration/include/internal.hpp.in"
  "${CMAKE_BINARY_DIR}/vsomeip_conf/internal.hpp"
  @ONLY
)

file(GLOB ANL_VSOMEIP_SOURCES
  "${vsomeip_SOURCE_DIR}/implementation/configuration/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/endpoints/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/logger/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/tracing/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/message/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/plugin/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/protocol/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/routing/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/runtime/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/security/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/service_discovery/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/utility/src/*.cpp"
  "${vsomeip_SOURCE_DIR}/implementation/thread_manager/src/*.cpp"
)
file(GLOB_RECURSE ANL_VSOMEIP_E2E_SOURCES
  "${vsomeip_SOURCE_DIR}/implementation/e2e_protection/src/*.cpp"
)
list(APPEND ANL_VSOMEIP_SOURCES ${ANL_VSOMEIP_E2E_SOURCES})
if(WIN32)
  list(FILTER ANL_VSOMEIP_SOURCES EXCLUDE REGEX ".*uds.*")
endif()
list(SORT ANL_VSOMEIP_SOURCES)

add_library(vsomeip3 SHARED ${ANL_VSOMEIP_SOURCES})
target_compile_features(vsomeip3 PUBLIC cxx_std_20)
target_include_directories(vsomeip3
  SYSTEM PUBLIC
    "${vsomeip_SOURCE_DIR}/interface"
  PRIVATE
    "${CMAKE_BINARY_DIR}/vsomeip_conf"
    "${vsomeip_SOURCE_DIR}/implementation/logger/include"
)
target_compile_definitions(vsomeip3
  PRIVATE
    VSOMEIP_VERSION="3.8.0"
    VSOMEIP_GIT_COMMIT="3.8.0@tarball"
    VSOMEIP_INTERNAL_SUPPRESS_DEPRECATED
    WITHOUT_SYSTEMD
)
if(MSVC)
  set_target_properties(vsomeip3 PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
  target_compile_definitions(vsomeip3
    PRIVATE
      VSOMEIP_DLL_COMPILATION
      BOOST_ASIO_DISABLE_IOCP
      WIN32
      _WIN32
      _WIN32_WINNT=0x0A00
      _CRT_SECURE_NO_WARNINGS
      _WINSOCK_DEPRECATED_NO_WARNINGS
  )
  target_compile_options(vsomeip3 PRIVATE /EHsc /utf-8 /w)
  target_link_options(vsomeip3 PRIVATE /FORCE:MULTIPLE)
  target_link_libraries(vsomeip3
    PRIVATE
      Boost::filesystem
      ws2_32
      iphlpapi
      bcrypt
      advapi32
      Threads::Threads
  )
else()
  set_target_properties(vsomeip3 PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_compile_options(vsomeip3 PRIVATE -w -pthread)
  target_compile_definitions(vsomeip3 PRIVATE _GLIBCXX_USE_NANOSLEEP)
  target_link_options(vsomeip3
    PRIVATE
      "-Wl,-wrap,socket"
      "-Wl,-wrap,accept"
      "-Wl,-wrap,open"
      "-Wl,-wrap,close"
      "-Wl,-wrap,recvfrom"
      "-Wl,-wrap,recvmsg"
      "-Wl,-wrap,sendto"
      "-Wl,-wrap,sendmsg"
      "-Wl,-wrap,epoll_wait"
      "-Wl,-wrap,epoll_pwait"
  )
  target_link_libraries(vsomeip3
    PRIVATE
      Boost::filesystem
      Threads::Threads
      ${CMAKE_DL_LIBS}
  )
endif()

# ---- 外部 OSS（Tier 2: Eclipse Zenoh 1.10.2 / Vector XCPlite V2.5.0） ----
if(WIN32)
  FetchContent_Declare(
    zenoh_c_bin
    URL "https://github.com/eclipse-zenoh/zenoh-c/releases/download/1.10.2/zenoh-c-1.10.2-x86_64-pc-windows-msvc-standalone.zip"
    URL_HASH SHA256=2ae07b3e42902dbc5381e03e0bc7bbe245af68f50ebf6df702592cd41d634bec
  )
else()
  FetchContent_Declare(
    zenoh_c_bin
    URL "https://github.com/eclipse-zenoh/zenoh-c/releases/download/1.10.2/zenoh-c-1.10.2-x86_64-unknown-linux-gnu-standalone.zip"
  )
endif()
FetchContent_MakeAvailable(zenoh_c_bin)

FetchContent_Declare(
  zenoh_cpp
  GIT_REPOSITORY "https://github.com/eclipse-zenoh/zenoh-cpp.git"
  GIT_TAG "1.10.2"
  GIT_SHALLOW TRUE
  GIT_SUBMODULES ""
  SOURCE_SUBDIR _skip_upstream_cmake_
)
FetchContent_MakeAvailable(zenoh_cpp)
include("${zenoh_c_bin_SOURCE_DIR}/lib/cmake/zenohc/zenohcConfig.cmake")

set(XCPLITE_CONFIGURATION "default")
set(XCPLITE_BUILD_EXAMPLES OFF)
set(XCPLITE_BUILD_TESTS OFF)
set(XCPLITE_BUILD_TOOLS OFF)
set(XCPLITE_INSTALL OFF)
FetchContent_Declare(
  xcplite
  GIT_REPOSITORY "https://github.com/vectorgrp/XCPlite.git"
  GIT_TAG "V2.5.0"
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(xcplite)
if(TARGET xcplite)
  if(MSVC)
    target_compile_options(xcplite PRIVATE /w)
  else()
    target_compile_options(xcplite PRIVATE -w)
  endif()
endif()

# ---- engine/core ----
add_library(anl_core STATIC
  engine/core/arena_buffer.cpp
  engine/core/clock_strategy.cpp
  engine/core/process_metrics.cpp
)
target_compile_features(anl_core PUBLIC cxx_std_20)
target_include_directories(anl_core
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/engine"
    "${CMAKE_BINARY_DIR}/generated"
)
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
  engine/profiling/etw_provider.cpp
  engine/profiling/metrics_aggregator.cpp
  engine/profiling/summary_exporter.cpp
  engine/profiling/report_exporter.cpp
  engine/profiling/perfetto_exporter.cpp
)
target_compile_features(anl_profiling PUBLIC cxx_std_20)
target_include_directories(anl_profiling PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
if(ANL_ENABLE_ETW AND WIN32)
  target_compile_definitions(anl_profiling PRIVATE ANL_ENABLE_ETW=1)
endif()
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

# ---- engine/gateway ----
add_library(anl_gateway STATIC
  engine/gateway/protocol_adapter_registry.cpp
  engine/gateway/gateway_router.cpp
)
target_compile_features(anl_gateway PUBLIC cxx_std_20)
target_include_directories(anl_gateway PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(anl_gateway PUBLIC anl_core anl_platform anl_transport anl_profiling)
anl_configure_target(anl_gateway)

# ---- engine/adapters/can_uds_doip ----
add_library(anl_adapter_can_uds_doip STATIC
  engine/adapters/can_uds_doip/doip_codec.cpp
  engine/adapters/can_uds_doip/uds_isotp_node.cpp
  engine/adapters/can_uds_doip/can_uds_doip_adapters.cpp
)
target_compile_features(anl_adapter_can_uds_doip PUBLIC cxx_std_20)
target_include_directories(anl_adapter_can_uds_doip PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(anl_adapter_can_uds_doip
  PUBLIC
    anl_gateway
    anl_transport
    iso14229_c
)
anl_configure_target(anl_adapter_can_uds_doip)

# ---- engine/adapters/someip_avtp ----
add_library(anl_adapter_someip_avtp STATIC
  engine/adapters/someip_avtp/avtp_acf_codec.cpp
  engine/adapters/someip_avtp/open1722_udp_adapter.cpp
  engine/adapters/someip_avtp/vsomeip_adapter.cpp
)
target_compile_features(anl_adapter_someip_avtp PUBLIC cxx_std_20)
target_include_directories(anl_adapter_someip_avtp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(anl_adapter_someip_avtp
  PUBLIC
    anl_gateway
    anl_transport
  PRIVATE
    open1722_c
    vsomeip3
)
anl_configure_target(anl_adapter_someip_avtp)

# ---- engine/adapters/grpc_vhal (Kuksa/VSS 互換 gRPC + AAOS Remote VHAL) ----
set(ANL_GRPC_VHAL_PROTO "${CMAKE_CURRENT_SOURCE_DIR}/engine/adapters/grpc_vhal/proto/automotive_vss_vhal.proto")
set(ANL_GRPC_VHAL_GEN_DIR "${CMAKE_BINARY_DIR}/generated/grpc_vhal")
set(ANL_GRPC_VHAL_PB_CC "${ANL_GRPC_VHAL_GEN_DIR}/automotive_vss_vhal.pb.cc")
set(ANL_GRPC_VHAL_PB_H "${ANL_GRPC_VHAL_GEN_DIR}/automotive_vss_vhal.pb.h")
set(ANL_GRPC_VHAL_GRPC_CC "${ANL_GRPC_VHAL_GEN_DIR}/automotive_vss_vhal.grpc.pb.cc")
set(ANL_GRPC_VHAL_GRPC_H "${ANL_GRPC_VHAL_GEN_DIR}/automotive_vss_vhal.grpc.pb.h")

file(MAKE_DIRECTORY "${ANL_GRPC_VHAL_GEN_DIR}")
add_custom_command(
  OUTPUT
    "${ANL_GRPC_VHAL_PB_CC}"
    "${ANL_GRPC_VHAL_PB_H}"
    "${ANL_GRPC_VHAL_GRPC_CC}"
    "${ANL_GRPC_VHAL_GRPC_H}"
  COMMAND "$<TARGET_FILE:protobuf::protoc>"
    --proto_path "${CMAKE_CURRENT_SOURCE_DIR}/engine/adapters/grpc_vhal/proto"
    --cpp_out "${ANL_GRPC_VHAL_GEN_DIR}"
    --grpc_out "${ANL_GRPC_VHAL_GEN_DIR}"
    "--plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>"
    "${ANL_GRPC_VHAL_PROTO}"
  DEPENDS
    "${ANL_GRPC_VHAL_PROTO}"
    protobuf::protoc
    gRPC::grpc_cpp_plugin
  COMMENT "Generating Protobuf and gRPC stubs for automotive_vss_vhal.proto"
  VERBATIM
)

add_library(anl_proto_grpc_vhal_gen STATIC
  "${ANL_GRPC_VHAL_PB_CC}"
  "${ANL_GRPC_VHAL_GRPC_CC}"
)
target_compile_features(anl_proto_grpc_vhal_gen PUBLIC cxx_std_20)
target_include_directories(anl_proto_grpc_vhal_gen SYSTEM PUBLIC "${ANL_GRPC_VHAL_GEN_DIR}")
target_link_libraries(anl_proto_grpc_vhal_gen
  PUBLIC
    gRPC::grpc++
    protobuf::libprotobuf
)
if(MSVC)
  target_compile_options(anl_proto_grpc_vhal_gen PRIVATE /EHsc /utf-8 /w)
else()
  target_compile_options(anl_proto_grpc_vhal_gen PRIVATE -w)
endif()

add_library(anl_adapter_grpc_vhal STATIC
  engine/adapters/grpc_vhal/vhal_property_engine.cpp
  engine/adapters/grpc_vhal/grpc_vss_adapter.cpp
  engine/adapters/grpc_vhal/vhal_adapter.cpp
  engine/adapters/grpc_vhal/register_grpc_vhal_adapters.cpp
)
target_compile_features(anl_adapter_grpc_vhal PUBLIC cxx_std_20)
target_include_directories(anl_adapter_grpc_vhal PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(anl_adapter_grpc_vhal
  PUBLIC
    anl_gateway
    anl_platform
  PRIVATE
    anl_proto_grpc_vhal_gen
    Threads::Threads
)
if(WIN32)
  target_link_libraries(anl_adapter_grpc_vhal PRIVATE ws2_32)
endif()
anl_configure_target(anl_adapter_grpc_vhal)

# ---- 単体実行 CLI: anl_proto_runner ----
add_executable(anl_proto_runner engine/adapters/proto_runner_main.cpp)
target_compile_features(anl_proto_runner PRIVATE cxx_std_20)
target_link_libraries(anl_proto_runner
  PRIVATE
    anl_gateway
    anl_adapter_can_uds_doip
    anl_adapter_someip_avtp
    anl_adapter_grpc_vhal
)
anl_configure_target(anl_proto_runner)

# ---- engine/adapters/soa_diag_xcp (Tier 2: Fast-DDS / Zenoh / SOVD2UDS / XCPlite) ----
add_library(anl_adapter_soa_diag_xcp STATIC
  engine/adapters/soa_diag_xcp/sovd_uds_bridge.cpp
  engine/adapters/soa_diag_xcp/fastdds_adapter.cpp
  engine/adapters/soa_diag_xcp/zenoh_adapter.cpp
  engine/adapters/soa_diag_xcp/xcplite_adapter.cpp
  engine/adapters/soa_diag_xcp/register_tier2_adapters.cpp
)
target_compile_features(anl_adapter_soa_diag_xcp PUBLIC cxx_std_20)
target_include_directories(anl_adapter_soa_diag_xcp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_include_directories(anl_adapter_soa_diag_xcp SYSTEM PRIVATE "${zenoh_cpp_SOURCE_DIR}/include")
target_compile_definitions(anl_adapter_soa_diag_xcp PRIVATE ZENOHCXX_ZENOHC)
target_link_libraries(anl_adapter_soa_diag_xcp
  PUBLIC
    anl_gateway
    anl_adapter_can_uds_doip
  PRIVATE
    fastdds
    zenohc::static
    xcplite::xcplite
    httplib::httplib
    glaze::glaze
    Threads::Threads
)
if(WIN32)
  target_link_libraries(anl_adapter_soa_diag_xcp PRIVATE ws2_32)
endif()
anl_configure_target(anl_adapter_soa_diag_xcp)

# ---- engine/adapters/sec_v2c (Tier 3: SecOC/PQC / HTTP/3 QUIC / VSS-uProtocol-MQTT5 / Bus Slot Models) ----
add_library(anl_adapter_sec_v2c STATIC
  engine/adapters/sec_v2c/secoc_pqc_crypto.cpp
  engine/adapters/sec_v2c/bus_slot_models.cpp
  engine/adapters/sec_v2c/http3_quic_adapter.cpp
  engine/adapters/sec_v2c/vss_mqtt_uprotocol.cpp
  engine/adapters/sec_v2c/register_tier3_adapters.cpp
)
target_compile_features(anl_adapter_sec_v2c PUBLIC cxx_std_20)
target_include_directories(anl_adapter_sec_v2c PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(anl_adapter_sec_v2c
  PUBLIC
    anl_gateway
  PRIVATE
    OpenSSL::SSL
    OpenSSL::Crypto
    ngtcp2::ngtcp2
    ngtcp2::ngtcp2_crypto_ossl
    ${ANL_NGHTTP3_TARGET}
    PahoMqttCpp::paho-mqttpp3-shared
    Threads::Threads
)
if(WIN32)
  # Paho MQTT C++ 動的リンク時は Windows で PAHO_MQTTPP_IMPORTS が必須（ARC-BUILD-003）。
  target_compile_definitions(anl_adapter_sec_v2c PRIVATE PAHO_MQTTPP_IMPORTS)
  target_link_libraries(anl_adapter_sec_v2c PRIVATE ws2_32)
endif()
anl_configure_target(anl_adapter_sec_v2c)

target_link_libraries(anl_proto_runner
  PRIVATE
    anl_adapter_soa_diag_xcp
    anl_adapter_sec_v2c
)

# ---- engine/control (REST/WS 制御サーバー・シナリオ読込・差分比較・E2E ランナー) ----
add_library(anl_control STATIC
  engine/control/scenario_loader.cpp
  engine/control/metrics_diff.cpp
  engine/control/e2e_runner.cpp
  engine/control/control_server.cpp
)
target_compile_features(anl_control PUBLIC cxx_std_20)
target_include_directories(anl_control PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(anl_control
  PUBLIC
    anl_gateway
    anl_profiling
    anl_adapter_can_uds_doip
    anl_adapter_someip_avtp
    anl_adapter_soa_diag_xcp
    anl_adapter_sec_v2c
    anl_adapter_grpc_vhal
  PRIVATE
    glaze::glaze
    httplib::httplib
    ixwebsocket::ixwebsocket
    Threads::Threads
)
if(WIN32)
  target_link_libraries(anl_control PRIVATE ws2_32 bcrypt)
endif()
anl_configure_target(anl_control)

# ---- ヘッドレス E2E ＆ 制御サーバー CLI: anl_engine ----
add_executable(anl_engine engine/control/engine_main.cpp)
target_compile_features(anl_engine PRIVATE cxx_std_20)
target_link_libraries(anl_engine PRIVATE anl_control)
anl_configure_target(anl_engine)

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
  anl_add_test(core_clock_test      L1 tests/unit/core_clock_test.cpp      anl_core)
  anl_add_test(arena_test           L1 tests/unit/arena_test.cpp           anl_core)
  anl_add_test(vcan_arbiter_test    L1 tests/unit/vcan_arbiter_test.cpp    anl_transport)
  anl_add_test(fault_queue_test     L1 tests/unit/fault_queue_test.cpp     anl_transport)
  anl_add_test(platform_stage_test  L1 tests/unit/platform_stage_test.cpp  anl_platform)
  anl_add_test(profile_cdf_test     L1 tests/unit/profile_cdf_test.cpp     anl_platform)
  anl_add_test(ring_buffer_test     L1 tests/unit/ring_buffer_test.cpp     anl_profiling)
  anl_add_test(metrics_calc_test    L1 tests/unit/metrics_calc_test.cpp    anl_profiling)
  anl_add_test(registry_router_test L1 tests/unit/registry_router_test.cpp anl_gateway)
  anl_add_test(doip_codec_test      L1 tests/unit/doip_codec_test.cpp      anl_adapter_can_uds_doip)
  anl_add_test(avtp_acf_test        L1 tests/unit/avtp_acf_test.cpp        anl_adapter_someip_avtp)
  anl_add_test(scenario_schema_test L1 tests/unit/scenario_schema_test.cpp anl_control)
  target_compile_definitions(scenario_schema_test
    PRIVATE
      ANL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  anl_add_test(diff_calc_test       L1 tests/unit/diff_calc_test.cpp       anl_control)
  anl_add_test(sovd_mapping_test    L1 tests/unit/sovd_mapping_test.cpp    anl_adapter_soa_diag_xcp)
  anl_add_test(secoc_cmac_test      L1 tests/unit/secoc_cmac_test.cpp      anl_adapter_sec_v2c)
  anl_add_test(pqc_size_test        L1 tests/unit/pqc_size_test.cpp        anl_adapter_sec_v2c)
  anl_add_test(vhal_property_test   L1 tests/unit/vhal_property_test.cpp   anl_adapter_grpc_vhal)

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
  anl_add_test(gw_bridge_test         L2 tests/integration/gw_bridge_test.cpp         anl_adapter_can_uds_doip anl_adapter_someip_avtp)
  anl_add_test(doip_uds_docan_test    L2 tests/integration/doip_uds_docan_test.cpp    anl_adapter_can_uds_doip)
  target_compile_definitions(doip_uds_docan_test
    PRIVATE
      ANL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  anl_add_test(open1722_udp_test      L2 tests/integration/open1722_udp_test.cpp      anl_adapter_someip_avtp)
  anl_add_test(someip_tp_test         L2 tests/integration/someip_tp_test.cpp         anl_adapter_someip_avtp)
  target_compile_definitions(someip_tp_test
    PRIVATE
      ANL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  anl_add_test(control_api_contract_test L2 tests/integration/control_api_contract_test.cpp
    anl_control httplib::httplib ixwebsocket::ixwebsocket)
  target_compile_definitions(control_api_contract_test
    PRIVATE
      ANL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
  anl_add_test(dds_zenoh_contract_test L2 tests/integration/dds_zenoh_contract_test.cpp
    anl_adapter_soa_diag_xcp httplib::httplib)
  anl_add_test(xcp_daq_test            L2 tests/integration/xcp_daq_test.cpp
    anl_adapter_soa_diag_xcp)
  anl_add_test(quic_pqc_tls_test       L2 tests/integration/quic_pqc_tls_test.cpp
    anl_adapter_sec_v2c)
  anl_add_test(vss_mqtt_test           L2 tests/integration/vss_mqtt_test.cpp
    anl_adapter_sec_v2c)
  anl_add_test(grpc_vhal_test          L2 tests/integration/grpc_vhal_test.cpp
    anl_adapter_grpc_vhal)

  # L3 ヘッドレス E2E テスト（doc/ADS.md 7 章 ARC-MAP-001 準拠）
  anl_add_test(headless_scenarios_test L3 tests/e2e/headless_scenarios_test.cpp anl_control)
  target_compile_definitions(headless_scenarios_test
    PRIVATE
      ANL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  )
endif()
