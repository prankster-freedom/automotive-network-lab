---
title: automotive-network-lab テスト仕様 Tier 2 プロトコル（Fast DDS・Zenoh・SOVD2UDS・XCPlite）
description: engine/adapters/soa_diag_xcp および標準ベンチマーク A-2 / B-1 のテスト戦略・レベル配分・テストケース（対応要求: FR-001〜FR-004, FR-011〜FR-013, NFR-002〜NFR-004）。
tags: ["automotive-network-lab", "テスト仕様", "tier2-soa-diag-xcp"]
---

# テスト仕様: Tier 2 プロトコル（Fast DDS・Zenoh・SOVD2UDS・XCPlite）

対応する要求仕様: [`doc/SRS.md`](../SRS.md)（`FR-001`〜`FR-004`, `FR-011`〜`FR-013`, `NFR-002`〜`NFR-004`）／対応する設計: [`doc/ADS.md`](../ADS.md)（4 章 `ARC-PROTO-002`・5 章・7 章 `ARC-MAP-001`）

## テスト戦略・レベル配分

| レベル   | 適用する設計技法・検証観点                               | このレベルを選んだ根拠                 | 主なテストファイル |
| :------- | :------------------------------------------------------- | :------------------------------------- | :----------------- |
| `Static` | `clang-format`, `skill-lint.cjs`, 表整形, `/W4` 警告ゼロ | 実行前に決定論的・最速で検出できるため | CI / ローカル L0   |
| `Unit`   | SOVD↔UDS マッピング・NRC→HTTP 変換・ADASIS v3 Horizon コーデック境界値・異常入力 | 外部ソケット・スレッドなしで純粋ロジックを網羅できる | `tests/unit/sovd_mapping_test.cpp` |
| `Integration` | Fast DDS 3.6.3 Pub/Sub (Reliable/BestEffort)、Zenoh 1.10.2 Peer Pub/Sub、SOVD2UDS HTTP→DoIP/UDS、XCPlite V2.5.0 UDP CONNECT/DAQ | 単一 PC ループバック上で実 OSS ライブラリ契約を検証 | `tests/integration/dds_zenoh_contract_test.cpp`, `tests/integration/xcp_daq_test.cpp` |
| `E2E`    | 標準シナリオ `A-2`（制御+XCP DAQ+CAN 競合）・`B-1`（ADASIS v3 SOME/IP vs DDS vs Zenoh） | 宣言的シナリオ経由の E2E 実行・差分比較・4 成果物検証 | `tests/e2e/headless_scenarios_test.cpp` |
| `Manual` | Wireshark / Perfetto GUI / Lucivo 4 種図解実表示（マイルストーン時） | 外部 GUI ツールでの目視が必要なため | `remote-board:user-review-items.md` |

## 変更の影響分析

- 起点（`doc/ADS.md` 7 章 `ARC-MAP-001`）: `engine/adapters/soa_diag_xcp/`, `engine/control/{scenario_loader,e2e_runner}.cpp`, `scenarios/topologies/{a2,b1}_*.json`, `protocols/{dds_zenoh,sovd_xcp}/`, `vcpkg.json`, `CMakePresets.json`, `CMakeLists.txt`

| レベル        | 区分     | 対象 TC・スイート                                      | 根拠               |
| :------------ | :------- | :----------------------------------------------------- | :----------------- |
| `Static`      | 回帰実行 | `skill-lint.cjs`, `clang-format`, `ui/npm run build`   | 全変更の必須ゲート |
| `Unit`        | 新規追加 | `sovd_mapping_test`                                    | 新規 SOVD2UDS / ADASIS 純粋ロジック検証 |
| `Unit`        | 回帰実行 | 既存 C++ L1 13 スイート（特に `scenario_schema_test`） | シナリオ追加・CMake 変更の回帰確認 |
| `Integration` | 新規追加 | `dds_zenoh_contract_test`, `xcp_daq_test`              | Fast DDS / Zenoh / SOVD2UDS / XCPlite 実結合検証 |
| `Integration` | 回帰実行 | 既存 C++ L2 10 スイート（特に `control_api_contract_test`） | ControlServer・既存プロトコル回帰確認 |
| `E2E`         | 更新     | `headless_scenarios_test`（`A-2`, `B-1` 追加）         | 標準ベンチマーク 2 本のヘッドレス回帰検証 |

## テストケース

| ID              | レベル        | 観点                                           | 前提・手順（Given / When）                                           | 期待結果（Then: 要求に基づく条件）                                        | 対応する要求・設計                  | 確認方法 |
| :-------------- | :------------ | :--------------------------------------------- | :------------------------------------------------------------------- | :------------------------------------------------------------------------ | :---------------------------------- | :------- |
| `TC-PROTO2-001` | `Unit`        | SOVD↔UDS マッピング・NRC→HTTP 変換             | `vin`/`protected_cal`/未知 ID・`0x62`/`0x7F(0x33/0x31)`/空応答を変換 | UDS PDU・HTTP 200/400/403/404/504・SOVD エラーコードが仕様どおり返る      | `FR-001`, `FR-002`, `ARC-PROTO-002` | 自動     |
| `TC-PROTO2-002` | `Unit`        | ADASIS v3 Horizon ペイロード往復・異常検出     | 1,024 B 最小長でエンコード・デコード、短長不正マジック入力           | 全フィールド完全一致、不正バッファは `false`                              | `FR-012`, `ARC-PROTO-002`           | 自動     |
| `TC-PROTO2-003` | `Integration` | Fast DDS 3.6.3 Pub/Sub（Reliable / BestEffort） | 同一 PC ループバックで `FastDdsAdapter` の送受信・QoS 切替・未接続タイムアウト | 全メッセージペイロード一致・6 境界単調・異常系でタイムアウト検出 | `FR-001`, `FR-002`, `ARC-PROTO-002` | 自動   |
| `TC-PROTO2-004` | `Integration` | Eclipse Zenoh 1.10.2 Peer Pub/Sub              | `ZenohAdapter` で ADASIS v3 ペイロードをローカル Peer 送受信         | 全メッセージ一致・6 境界単調タイムスタンプ記録                            | `FR-001`, `FR-014`, `ARC-PROTO-002` | 自動     |
| `TC-PROTO2-005` | `Integration` | SOVD REST → SOVD2UDS → DoIP/DoCAN/UDS 実結合   | `SovdUdsBridgeAdapter` 起動→`GET /data/vin`・`PUT /data/protected_cal` | `vin` は HTTP 200＋VIN 文字列、`protected_cal` 未認証書込は HTTP 403(NRC 0x33) | `FR-001`, `FR-002`, `FR-011` | 自動     |
| `TC-PROTO2-006` | `Integration` | Vector XCPlite V2.5.0 UDP CONNECT & DAQ 計測   | `XcpliteAdapter` 起動→UDP `CONNECT`/`GET_STATUS`＋DAQ イベント発火   | 正応答 `0xFF` 受信・DAQ カウンタ増加・6 境界タイムスタンプ記録            | `FR-001`, `FR-014`, `ARC-PROTO-002` | 自動     |
| `TC-PROTO2-007` | `E2E`         | 標準ベンチマーク `A-2`（制御+XCP+CAN 競合）    | `a2_ctrl_xcp_can_contention.json` を `RunBatch` 実行                 | 閾値 PASS・高優先/低優先 CAN 調停 `.pcapng`・4 成果物非空                 | `FR-012`, `FR-016`, `FR-021`        | 自動     |
| `TC-PROTO2-008` | `E2E`         | 標準ベンチマーク `B-1`（ADASIS v3 3 方式比較） | `b1_adasis_someip_dds_zenoh.json` で Fast DDS vs Zenoh 差分比較      | 両方式 24 件以上記録・4 成果物非空・`ComputeMetricsDiff` で比較 JSON 生成 | `FR-012`, `FR-013`, `FR-021`        | 自動     |

## 廃止・置き換えたテストケース

なし（初回作成）。
