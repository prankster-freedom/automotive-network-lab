---
title: automotive-network-lab テスト仕様 Tier 1 プロトコル単体リファレンス・Gateway 層
description: engine/gateway・can_uds_doip・someip_avtp および anl_proto_runner のテスト戦略・レベル配分・テストケース（対応要求: FR-001〜FR-006, FR-011, NFR-002〜NFR-004）。
tags: ["automotive-network-lab", "テスト仕様", "tier1-protocols"]
---

# テスト仕様: Tier 1 プロトコル単体リファレンス・Gateway 層

対応する要求仕様: [`doc/SRS.md`](../SRS.md)（`FR-001`〜`FR-006`, `FR-011`, `NFR-002`〜`NFR-004`）／対応する設計: [`doc/ADS.md`](../ADS.md)（3.4 章・4 章・7 章）

## テスト戦略・レベル配分

検証観点を最小有効レベル（L0 `Static` / L1 `Unit` / L2 `Integration` / L3 `E2E` / L4 `Manual`）に割り当てる。

| レベル   | 適用する設計技法・検証観点                                           | このレベルを選んだ根拠                 | 主なテストファイル |
| :------- | :------------------------------------------------------------------- | :------------------------------------- | :----------------- |
| `Static` | `clang-format`, `skill-lint.cjs`, 表整形, `/W4` 警告ゼロ             | 実行前に決定論的・最速で検出できるため | CI / ローカル L0   |
| `Unit`   | レジストリ/設定解析・DoIP/AVTP コーデック境界値・異常入力            | 外部ソケット・スレッドなしで純粋ロジックを網羅できる | `tests/unit/registry_router_test.cpp`, `doip_codec_test.cpp`, `avtp_acf_test.cpp` |
| `Integration` | DoIP→DoCAN/UDS 往復・`0x27`/`0x2E` 異常、Open1722、SOME/IP-TP/TCP、CAN→AVTP 中継 | 単一 PC ループバック上でプロトコル契約・シーケンス例外を検証 | `tests/integration/gw_bridge_test.cpp`, `doip_uds_docan_test.cpp`, `open1722_udp_test.cpp`, `someip_tp_test.cpp` |
| `E2E`    | `anl_proto_runner` CLI スモーク（Step 4-4 でシナリオ E2E 拡充）      | UI/制御サーバーは Step 4-4 対象のため  | `anl_proto_runner` 手動/CLI 確認 |
| `Manual` | Wireshark / Perfetto GUI / Lucivo 4 種図解実表示（マイルストーン時） | 外部 GUI ツールでの目視が必要なため    | -                  |

## 前提

- Windows 実機（`clang-cl 22.1.3` / MSVC `14.52` / vcpkg `x64-windows`）および GitHub Actions（`windows-latest`）で実行する。
- `vsomeip` は `-DBOOST_ASIO_DISABLE_IOCP`（`select` 動作）下で動作し、全待機箇所にタイムアウト（最大 8 秒）を設ける。
- テスト生成物（`.pcapng`, `vsomeip_config.json` 等）は `work/test/` 配下に出力する。

## 変更の影響分析

- 起点（`doc/ADS.md` 7 章 `ARC-MAP-001`）: `engine/gateway/`, `engine/adapters/can_uds_doip/`, `engine/adapters/someip_avtp/`, `engine/adapters/proto_runner_main.cpp`, `CMakeLists.txt`, `vcpkg.json`

| レベル        | 区分     | 対象 TC・スイート                | 根拠（省略理由を含む）                            |
| :------------ | :------- | :------------------------------- | :------------------------------------------------ |
| `Static`      | 回帰実行 | `skill-lint.cjs`, `clang-format` | 全変更の必須ゲート                                |
| `Unit`        | 新規追加 | `registry_router_test`, `doip_codec_test`, `avtp_acf_test` | 新規純粋ロジック検証    |
| `Unit`        | 回帰実行 | 既存 L1 8 スイート               | `CMakeLists.txt` 変更の回帰確認                   |
| `Integration` | 新規追加 | `gw_bridge_test`, `doip_uds_docan_test`, `open1722_udp_test`, `someip_tp_test` | 新規アダプタ・GW 結合契約検証 |
| `Integration` | 回帰実行 | 既存 L2 5 スイート               | `CMAKE_RUNTIME_OUTPUT_DIRECTORY` 変更等の回帰確認 |
| `E2E`         | 対象外   | -                                | `engine/control/`・`ui/` が Step 4-4 対象のため   |

## 実行するコマンド

| レベル        | 目的           | コマンド                                                            |
| :------------ | :------------- | :------------------------------------------------------------------ |
| `Static`      | 書式・構成検査 | `node agents-support-tools/skill-lint/skill-lint.cjs` / `clang-format --dry-run --Werror` |
| `Unit`        | L1 全体        | `ctest --preset windows-clang-cl-release -L L1 --output-on-failure` |
| `Integration` | L2 全体        | `ctest --preset windows-clang-cl-release -L L2 --output-on-failure` |

## 作業の規模の見積もり

- 規模: L1 新規 3 スイート（計 11 本）、L2 新規 4 スイート（計 9 本）。実行時間 数秒〜十数秒程度。
- 難易度: 高（`vsomeip 3.8.0` / `Open1722 v0.9.8` / `iso14229 0.11.0` の `clang-cl` 統合と実ソケット通信を含む）。

## テストケース

| ID              | レベル        | 観点                                      | 前提・手順（Given / When）                             | 期待結果（Then: 要求に基づく条件）                                | 対応する要求・設計                  | 確認方法 |
| :-------------- | :------------ | :---------------------------------------- | :----------------------------------------------------- | :---------------------------------------------------------------- | :---------------------------------- | :------- |
| `TC-GW-001`     | `Unit`        | レジストリ登録・生成・YAML/JSON 設定解析  | `ProtocolAdapterRegistry` 登録/未登録、`ParseAdapterNodeConfigYamlOrJson` | 登録 ID のみ生成、空 ID 拒否、YAML/JSON 各フィールド一致 | `FR-003`, `ARC-CORE-004`  | 自動     |
| `TC-GW-002`     | `Unit`        | VSS プレフィックスルーティング・Stage 遅延 | `GatewayRouter` へ `IngressBatchStage` 接続し一致/不一致投入 | 不一致廃棄、一致のみ転送・`T2>=T1+25us`・単調性・Aggregator 記録 | `FR-011`, `ARC-E2E-001`       | 自動     |
| `TC-GW-003`     | `Integration` | CAN FD → ZCU Stage → AVTP TSCF 中継       | `CanBusAdapter`→`GatewayRouter`→`Open1722UdpAdapter(TSCF)` | 4 フレームが 2 パケット以上に集約転送・全件一致               | `FR-006`, `FR-011`, `ARC-E2E-001`   | 自動     |
| `TC-PROTO1-001` | `Unit`        | DoIP ヘッダ検証と異常コード判定           | 正常ヘッダ、短長、反転破損、未知型、上限超長をデコード | 各 `DoipDecodeStatus` が規格どおり返る                            | `FR-002`, `ARC-PROTO-001`           | 自動     |
| `TC-PROTO1-002` | `Unit`        | DoIP Vehicle/Routing/Diag 往復変換        | `0x0004`/`0x0005`/`0x0006`/`0x8001`/`0x8003` 往復      | 全フィールド一致                                                  | `FR-001`, `ARC-PROTO-001`           | 自動     |
| `TC-PROTO1-003` | `Integration` | DoIP 発見→有効化→DoCAN/UDS `0x22 F190`    | `DoipUdsGatewayAdapter` 正常系と未有効化 SA 異常系     | 正常系で `0x62 F1 90` 応答＆単調、`unactivated_sa` で NACK `0x02` | `FR-001`, `FR-002`, `ARC-PROTO-001` | 自動     |
| `TC-PROTO1-004` | `Integration` | UDS `0x27` 認証・保護 DID 異常/マルチフレーム | 未認証 `0x2E 0100`、不正鍵、正当鍵、80 B 書込      | NRC `0x33`→NRC `0x35`→解除後 `0x6E`                               | `FR-002`, `ARC-PROTO-001`           | 自動     |
| `TC-PROTO1-005` | `Unit`        | AVTP NTSCF / ACF-CAN FD・CAN XL 往復      | 非 4 B 境界 FD と 100 B XL を `Open1722` で往復        | 全フラグ・SDT・VCID・SEC・ペイロード一致                          | `FR-001`, `ARC-PROTO-001`           | 自動     |
| `TC-PROTO1-006` | `Unit`        | AVTP TSCF 往復・異常判定・seq 欠番        | 3 フレーム TSCF 往復、切り詰め、不正 subtype、wraps    | 復号一致・`kTruncated`/`kInvalidSubtype`・255→0 正常/10→12 欠番   | `FR-002`, `ARC-PROTO-001`           | 自動     |
| `TC-PROTO1-007` | `Integration` | Open1722 UDP Loopback（NTSCF / TSCF）     | UDP エフェメラルポートで即時 1 件・集約 4→1 件送受信   | 単調タイムスタンプ・欠番 0 件                                     | `FR-001`, `FR-014`, `ARC-PROTO-001` | 自動     |
| `TC-PROTO1-008` | `Unit`        | `vsomeip` 公式 JSON 生成（`"someip-tp"`） | 1395 入力の切り下げ、UDP+TP と TCP 設定出力            | `"someip-tp"`, `"max-payload-size-unreliable"`, `"1392"` 含む     | `FR-001`, `FR-003`, `ARC-PROTO-001` | 自動     |
| `TC-PROTO1-009` | `Integration` | `vsomeip` UDP+SOME/IP-TP・TCP・Timeout    | 4,096 B 往復（UDP+TP / TCP）と未起動サービス異常系     | 両モードともペイロード完全一致・異常系でタイムアウト検出          | `FR-001`, `FR-002`, `ARC-PROTO-001` | 自動     |

## 廃止・置き換えたテストケース

なし（初回作成）。
