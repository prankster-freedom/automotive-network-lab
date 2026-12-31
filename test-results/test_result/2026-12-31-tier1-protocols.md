---
title: automotive-network-lab テスト結果 Tier 1 プロトコル単体リファレンス・Gateway 層（2026-12-31）
description: Step 4-2 実機確認および Step 4-3 Tier 1 プロトコルアダプタ・Gateway 層のテスト結果記録。
tags: ["automotive-network-lab", "テスト結果", "tier1-protocols"]
---

# テスト結果: Tier 1 プロトコル単体リファレンス・Gateway 層（2026-12-31）

- テスト仕様: [`doc/5.test_spec/tier1-protocols.md`](../../doc/5.test_spec/tier1-protocols.md)
- 実施環境: Windows x64（VS Build Tools 2026 `18.13.2` / MSVC `14.52.37025` / `clang-cl 22.1.3` / `vcpkg 2026-09-26` / Boost `1.92.0`）
- 実施ブランチ: Step 4-2 = `feature/mvp-core-hal`（`e61d492`、PR #2 Rebase マージ済 `main: 0664c01`） / Step 4-3 = `feature/mvp-tier1-protocols`
- 出力の保存先: `work/test/`

## Step 4-2 実機検証結果（PR #2 マージ前）

- L0 Static: `skill-lint` エラー 0 件 / 警告 0 件、`clang-format` 43 ファイル違反 0 件
- Release ビルド: 警告 0 件
- L1 Unit: **8 / 8 PASS**（0.74 s）
- L2 Integration: **5 / 5 PASS**（0.44 s）
- 生成物確認:
  - `work/test/vcan_pcapng/capture.pcapng`: 388 bytes（SHB magic `0A 0D 0D 0A`）
  - `work/test/perfetto_export/trace.pftrace`: 4,171 bytes
  - `work/test/perfetto_export/summary.json`: 2,610 bytes
  - `work/test/perfetto_export/metrics.csv`: 610 bytes
- 実機 `clock_diag`: `platform_name=Windows`, `clock_frequency_hz=10000000`, `median_call_cost_ns=0`, `p99_call_cost_ns=100`, `uncertainty_tick_ns=100`, `likely_tsc_backed=true`, `high_res_waitable_timer_available=true`（`timer_period_1ms_applied=false`, `power_throttling_disabled=false` はテストが `RunClockSelfDiagnostics()` のみを呼び、`RealTimeHybridSpinClock` による適用をしていないため）

## Step 4-3 サマリー（レベル別）

| レベル        | 実行コマンド                                                         | 合格 | 不合格 | 保留 | 省略 | 実行時間 | 省略範囲と根拠 |
| :------------ | :------------------------------------------------------------------- | :--- | :----- | :--- | :--- | :------- | :------------- |
| `Static`      | `skill-lint.cjs` / `clang-format --dry-run --Werror`                 | 2    | 0      | 0    | 0    | < 2 s    | なし           |
| `Unit`        | `ctest --preset windows-clang-cl-release -L L1 --output-on-failure`  | 11   | 0      | 0    | 0    | 0.55 s   | なし           |
| `Integration` | `ctest --preset windows-clang-cl-release -L L2 --output-on-failure`  | 9    | 0      | 0    | 0    | 1.59 s   | なし           |
| `E2E`         | `anl_proto_runner.exe` CLI スモーク（ローカル）                      | 0    | 0      | 1    | 0    | -        | ローカル PC 実行制御による `Access is denied`（詳細は下記残リスク参照）。同コードパスは L2（`gw_bridge_test`, `doip_uds_docan_test`, `open1722_udp_test`, `someip_tp_test`）で全件検証済 |
| `Manual`      | Wireshark / Perfetto GUI / Lucivo 実表示                             | 0    | 0      | 0    | 1    | -        | マイルストーン時（Step 4-4）に実施 |

- 合計: 自動テスト 20 / 20 スイート PASS（L1 11 本・L2 9 本）、警告 0 件ビルド。

## 検出したバグ・不具合と修正（本 PR 内で解消済）

1. `engine/gateway/gateway_router.cpp`: `IPlatformImpairmentStage` 通過後に `t2_hal_ingress_ns` 等が進行した場合、`t3`〜`t5` が未更新となり `IsMonotonic()` が偽になる不具合を L1 `registry_router_test` で検出。ステージ適用後の `FillRemainingFrom(out_env.timestamps.t0_proto_tx_ns)` 呼び出しを追加し解消。
2. `engine/adapters/can_uds_doip/uds_isotp_node.cpp`: `iso14229 0.11.0` の `UDSClientPoll()` が Negative Response（`0x7F`）受信時に `UDS_EVT_ResponseReceived` ではなく `UDS_EVT_Err` を発行する仕様差異を L2 `doip_uds_docan_test` で検出。`UDS_EVT_Err` 時に `recv_buf[0] == 0x7F` の場合は `last_response_` と `has_response_` を更新する処理を追加し解消。
3. ビルド互換修正: `iso14229 0.11.0` の `ISOTP_PACKED_STRUCT` マクロ位置の `clang-cl` 構文エラーを CMake 側パッチで解消、`anl_adapter_can_uds_doip` の `iso14229_c` 依存を `PUBLIC` 化、`avtp_acf_codec.cpp` の `AVTPDU_COMMON_LEN`、既存 `PcapngCanWriter`（`Open`/`Close`）および `VirtualClockStrategy::AdvanceByNs` API 名への整合を修正。

## 所見・残リスク

- ローカル PC のセキュリティ機能により、`anl_proto_runner.exe` の直接起動が約 64 秒スキャン後に `Access is denied` でブロックされる（同一フォルダの GTest 実行ファイル 20 本はすべて起動成功）。セキュリティ設定の変更は行わず、GitHub Actions / ユーザー環境での確認事項として申し送る。
- Windows 版 `vsomeip 3.8.0` は `-DBOOST_ASIO_DISABLE_IOCP`（`select` 動作）制約下で動作する（`protocols/someip_avtp/README.md` に注記済）。
- GitHub Actions 初回実行時は Boost 1.92.0（72 パッケージ）の vcpkg ビルドが発生し、2 回目以降は `actions/cache@v6` から高速復元される。
