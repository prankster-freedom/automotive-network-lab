---
title: automotive-network-lab テスト仕様 Tier 3 プロトコル（SecOC/PQC・HTTP/3・VSS/uProtocol/MQTT 5.0・低層スロット）
description: engine/adapters/sec_v2c および標準ベンチマーク B-2 / C-1 / C-2 のテスト戦略・レベル配分・テストケース（対応要求: FR-001〜FR-005, FR-012, FR-013, NFR-007, NFR-009）。
tags: ["automotive-network-lab", "テスト仕様", "tier3-sec-v2c"]
---

# テスト仕様: Tier 3 プロトコル（SecOC / PQC・HTTP/3・VSS / uProtocol / MQTT 5.0・低層スロット）

対応する要求仕様: [`doc/SRS.md`](../SRS.md)（`FR-001`〜`FR-005`, `FR-012`, `FR-013`, `NFR-007`, `NFR-009`）／対応する設計: [`doc/ADS.md`](../ADS.md)（1 章・4 章 `ARC-PROTO-003`・7 章 `ARC-MAP-001`）

## テスト戦略・レベル配分

| レベル   | 適用する設計技法・検証観点                               | このレベルを選んだ根拠                 | 主なテストファイル |
| :------- | :------------------------------------------------------- | :------------------------------------- | :----------------- |
| `Static` | `clang-format`, `skill-lint.cjs`, 表整形, `/W4` 警告ゼロ | 実行前に決定論的・最速で検出できるため | CI / ローカル L0   |
| `Unit`   | SecOC AES-128-CMAC 生成・改ざん/リプレイ検出、CANsec 比較、ECDSA P-256 vs ML-DSA-44 署名、VSS/uProtocol、LIN/PLCA/TSN、AAOS VHAL プロパティ意味論 | 外部ソケット不要で暗号・数理・コーデック・VHAL 純粋状態境界を網羅 | `tests/unit/secoc_cmac_test.cpp`, `tests/unit/pqc_size_test.cpp`, `tests/unit/vhal_property_test.cpp` |
| `Integration` | TLS 1.3 (`X25519` vs `X25519MLKEM768`)・`ngtcp2`+`nghttp3` HTTP/3 疎通、実 `paho-mqttpp3` MQTT 5.0 ループバック、実 gRPC VSS Databroker / Remote VHAL 結合 | 実 OSS 暗号/トランスポート/RPC 契約の往復検証 | `tests/integration/quic_pqc_tls_test.cpp`, `tests/integration/vss_mqtt_test.cpp`, `tests/integration/grpc_vhal_test.cpp` |
| `E2E`    | 標準シナリオ `B-2`（QNX vs HV+AAOS、CAN-FD→Remote VHAL gRPC）、`C-1`（HTTP/3+SOVD+PQC）、`C-2`（VSS+uProtocol+MQTT5、VSS gRPC vs MQTT5） | 全 9 シナリオ（拡張 2 件含む）のヘッドレス回帰・差分比較確認 | `tests/e2e/headless_scenarios_test.cpp` |
| `Manual` | Wireshark / Perfetto GUI / Lucivo 4 種図解実表示（マイルストーン時） | 外部 GUI ツールでの目視が必要なため | `remote-board:user-review-items.md` |

## テストケース

| ID              | レベル        | 観点                                           | 前提・手順（Given / When）                                                    | 期待結果（Then: 要求に基づく条件）                                           | 対応する要求・設計                   | 確認方法 |
| :-------------- | :------------ | :--------------------------------------------- | :---------------------------------------------------------------------------- | :--------------------------------------------------------------------------- | :----------------------------------- | :------- |
| `TC-PROTO3-001` | `Unit`        | SecOC AES-128-CMAC・改ざん/リプレイ・CANsec    | 正常認証・旧 FV 再送・1bit 改ざん・CANsec モード比較                          | 正常通過・リプレイ検出・MAC 不一致検出・CANsec オーバーヘッド増加            | `FR-001`, `FR-002`, `ARC-PROTO-003`  | 自動     |
| `TC-PROTO3-002` | `Unit`        | LIN / 10BASE-T1S PLCA / TSN 論理スロット       | 19.2 kbps LIN・PLCA ノード ID 順・TSN Qbv 優先ゲート内外の評価                | 高優先はゲート内即時通過、低優先はゲート終了まで待機                         | `FR-005`, `ARC-CORE-003`             | 自動     |
| `TC-PROTO3-003` | `Unit`        | ECDSA P-256 vs `ML-DSA-44` 2,420 B 署名比較    | OpenSSL 3.5.10 で両方式の鍵生成・署名・検証・DoCAN 分割数を計測               | 両方式検証成功、`ML-DSA-44` 署名長 2,420 B、DoCAN Classic 分割数大幅増       | `FR-012`, `NFR-009`, `ARC-PROTO-003` | 自動     |
| `TC-PROTO3-004` | `Unit`        | COVESA VSS・uProtocol `UUri`/`UMessage` 往復   | `UUri` 文字列化/解析、`UMessage` バイナリ封入・復元、不正入力拒否             | 全フィールド完全一致、不正 URI・短長バッファ拒否                             | `FR-011`, `ARC-PROTO-003`            | 自動     |
| `TC-PROTO3-005` | `Integration` | TLS 1.3 (`X25519` vs `X25519MLKEM768`)・HTTP/3 | OpenSSL 3.5.10 TLS 1.3 両方式ハンドシェイクおよび `ngtcp2`+`nghttp3` UDP 疎通 | 両方式アプリデータ一致・ハイブリッド PQC で通信バイト増、HTTP/3 200 応答確認 | `FR-001`, `NFR-009`, `ARC-PROTO-003` | 自動     |
| `TC-PROTO3-006` | `Integration` | 実 `paho-mqttpp3 1.7.0` MQTT 5.0 V2C 疎通      | ローカル MQTT 5.0 ループバックブローカーへ Paho C++ クライアント接続・Publish | `CONNECT/CONNACK/PUBLISH/PUBACK` 成功・VSS/uProtocol 受信一致・6 境界単調    | `FR-001`, `FR-012`, `ARC-PROTO-003`  | 自動     |
| `TC-PROTO3-007` | `E2E`         | 標準ベンチマーク `B-2`・`C-1`・`C-2` 回帰      | 各標準シナリオ JSON を `E2EScenarioRunner::RunBatch` 実行＋`B-2` 差分比較     | 全 3 本閾値 PASS・4 成果物非空、`B-2` で HV+AAOS が QNX より高 p99 遅延      | `FR-012`, `FR-013`, `FR-021`         | 自動     |
| `TC-PROTO3-008` | `Unit`        | AAOS VHAL プロパティエンジン純粋意味論         | 代表 7 プロパティ取得、RO 書込拒否、範囲外温度拒否、1〜100 Hz クランプ、VUR 抑制、レート制限、`>= 4096 B` `LargeParcelable` 判定 | `kAccessDenied`/`kInvalidArg` 返却、VUR・レート制限・SHM 切替カウンタが正確に増加 | `FR-001`, `FR-002`, `ARC-PROTO-003` | 自動 |
| `TC-PROTO3-009` | `Integration` | 実 gRPC `grpc_vss`・`vhal` 往復＆異常系契約    | レジストリ登録、Unary / Server-Stream / Client-Stream、異常系（`DEADLINE_EXCEEDED`/`PERMISSION_DENIED`/`UNAVAILABLE`）、Remote VHAL と IN-PROC AIDL 比較 | 全モード疎通・ペイロード一致、異常ステータス期待通り返却、`vur_off` が `normal` より配送件数増 | `FR-001`, `FR-002`, `FR-011`, `ARC-PROTO-003` | 自動 |
| `TC-PROTO3-010` | `E2E`         | 拡張シナリオ `b2_canfd_vhal_grpc_aaos`・`c2_vss_grpc_mqtt_v2c` | 両 JSON を `RunBatch` 実行し、`remote_grpc` vs `inproc_aidl` および `grpc_vss` 単体 vs `vss_mqtt` 単体を `ComputeMetricsDiff` 比較 | 両本閾値 PASS・4 成果物非空、差分比較 JSON 正常生成 | `FR-012`, `FR-013`, `FR-021` | 自動 |

## 廃止・置き換えたテストケース

なし（初回作成）。
