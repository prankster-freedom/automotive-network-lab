---
title: automotive-network-lab テスト仕様 E2E 制御サーバー・TypeScript UI MVP
description: engine/control・scenarios/・ui/ のテスト戦略・レベル配分・テストケース（対応要求: FR-010, FR-013, FR-015〜FR-021, NFR-002〜NFR-008）。
tags: ["automotive-network-lab", "テスト仕様", "e2e-workbench-ui"]
---

# テスト仕様: E2E 制御サーバー・TypeScript UI MVP

対応する要求仕様: [`doc/SRS.md`](../SRS.md)（`FR-010`, `FR-013`, `FR-015`〜`FR-021`, `NFR-002`〜`NFR-008`）／対応する設計: [`doc/ADS.md`](../ADS.md)（3.4 章・6 章・7 章）／対応デザイン仕様: [`doc/DTP/features/e2e-workbench-ui.md`](../DTP/features/e2e-workbench-ui.md)

## テスト戦略・レベル配分

| レベル   | 適用する設計技法・検証観点                                                     | このレベルを選んだ根拠                 | 主なテストファイル |
| :------- | :----------------------------------------------------------------------------- | :------------------------------------- | :----------------- |
| `Static` | `clang-format`, `skill-lint.cjs`, `tsc --noEmit`, `vite build`, `/W4` 警告ゼロ | 実行前に決定論的・最速で検出できるため | CI / ローカル L0   |
| `Unit`   | シナリオ定義検証（参照整合・境界値）、差分計算（絶対値・変化率・ゼロ除算）、UI 純粋集計 | 外部ソケット・DOM・タイマーなしで高速に分岐網羅できるため | `tests/unit/scenario_schema_test.cpp`, `tests/unit/diff_calc_test.cpp`, `ui/src/logic/*.test.ts` |
| `Integration` | REST (`POST/PATCH/GET`)＋WebSocket (`/ws/v1/telemetry`) 契約、異常値拒否、パストラバーサル拒否 | ループバック上で API 契約・非同期テレメトリ配信を検証 | `tests/integration/control_api_contract_test.cpp`, `ui/tests/contract/ws_schema.test.ts` |
| `E2E`    | 最小 E2E 2 シナリオ（`CAN FD→ZCU→1722/SOME/IP`, `DoIP→UDS/DoCAN`）、同一シード再現、UI 操作 | ヘッドレス実結合と実ブラウザ描画・操作・レスポンシブ確認 | `tests/e2e/headless_scenarios_test.cpp`, `ui/tests/e2e/workbench.spec.ts` |
| `Manual` | DTP ゲラ校正（Light/Dark・1440/1024/900/420px）、Wireshark / Perfetto / Lucivo 実表示 | 視覚品質・外部 GUI ツールでの最終確認が必要なため | `work/dtp_review/2027-01-01-e2e-workbench-ui.md` |

## 前提

- C++ エンジンは Windows x64（`clang-cl` / vcpkg `control`・`tier2`・`security`・`grpc-vhal` features）および GitHub Actions（`windows-latest`）で実行する。
- UI は `Node.js 22/26`・`TypeScript 7.1`・`Vite 8.4`・`Vitest 5.1`・`Playwright 1.66` で実行する。
- ローカル Windows 端末で未署名 CLI バイナリ（`anl_engine.exe`）が実行制御で拒否される環境でも、コアを静的ライブラリ `anl_control` へ分離しているため GTest L1〜L3 で全経路を検証可能。CI 上では `anl_engine.exe` および `anl_proto_runner.exe` の直接 CLI 実行も併せて検証する。

## 変更の影響分析

- 起点（`doc/ADS.md` 7 章 `ARC-MAP-001`）: `engine/control/`, `engine/adapters/grpc_vhal/`, `scenarios/topologies/`, `tools/schemas/`, `ui/`, `doc/DTP/`, `CMakeLists.txt`, `CMakePresets.json`, `.github/workflows/{ci,canary-release}.yml`

| レベル        | 区分       | 対象 TC・スイート                                                     | 根拠                                                       |
| :------------ | :--------- | :-------------------------------------------------------------------- | :--------------------------------------------------------- |
| `Static`      | 新規＋回帰 | `skill-lint.cjs`, `clang-format`, `ui/npm run build` (`tsc --noEmit`) | 全変更＋新規 TS プロジェクトの必須ゲート                   |
| `Unit`        | 新規追加   | `scenario_schema_test`, `diff_calc_test`, `ui/src/logic/{diff,telemetry,topology}.test.ts` | 純粋ロジック・単位統一・トポロジ要約検証 |
| `Unit`        | 回帰実行   | 既存 C++ L1 スイート                                                  | `CMakePresets.json` / `CMakeLists.txt` 変更の回帰確認      |
| `Integration` | 新規追加   | `control_api_contract_test`, `ui/tests/contract/ws_schema.test.ts`    | REST/WS 制御契約・テレメトリスキーマ検証                   |
| `Integration` | 回帰実行   | 既存 C++ L2 スイート                                                  | `anl_control` / `anl_adapter_grpc_vhal` 追加に伴う回帰確認 |
| `E2E`         | 新規追加   | `headless_scenarios_test`, `ui/tests/e2e/workbench.spec.ts`, CI CLI スモーク | 全 9 シナリオ・UI 操作・差分比較・レスポンシブ・再接続検証 |

## 実行するコマンド

| レベル        | 目的             | コマンド                                                                                     |
| :------------ | :--------------- | :------------------------------------------------------------------------------------------- |
| `Static`      | 書式・型・lint   | `node agents-support-tools/skill-lint/skill-lint.cjs` / `clang-format --dry-run --Werror` / `npm --prefix ui run build` |
| `Unit`        | C++ L1 + UI L1   | `ctest --preset windows-clang-cl-release -L L1 --output-on-failure` / `npm --prefix ui test` |
| `Integration` | C++ L2 + UI 契約 | `ctest --preset windows-clang-cl-release -L L2 --output-on-failure` / `npm --prefix ui test` |
| `E2E`         | C++ L3 + UI L3   | `ctest --preset windows-clang-cl-release -L L3 --output-on-failure` / `npm --prefix ui run test:e2e` |

## テストケース

| ID            | レベル        | 観点                                     | 前提・手順（Given / When）                                                                         | 期待結果（Then: 要求に基づく条件）                                                 | 対応する要求・設計                                | 確認方法 |
| :------------ | :------------ | :--------------------------------------- | :------------------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------- | :------------------------------------------------ | :------- |
| `TC-CTRL-001` | `Unit`        | シナリオ JSON 読込・参照整合・境界値検証 | 同梱 9 シナリオの読込、未定義ノード参照・重複 ID・不正 Profile・範囲外値の投入                     | 同梱 9 本はエラー 0 件、不正定義は 6 件以上のエラーで拒否、シリアライズ往復一致    | `FR-010`, `ARC-UI-001`                            | 自動     |
| `TC-CTRL-002` | `Unit`        | 構成差分計算・ゼロ除算境界・summary 往復 | Baseline/Candidate の 6 境界統計と `p99=0` 区間を `ComputeMetricsDiff` へ投入                      | 絶対値差・変化率が正確（`0` 除算安全）、`summary.json` の往復一致                  | `FR-013`, `ARC-E2E-002`                           | 自動     |
| `TC-CTRL-003` | `Integration` | REST/WS 制御 API ライフサイクル契約      | `ControlServer` 起動→`health`/`scenarios`/`POST runs`→WS 受信→`PATCH`→`stop`→`artifacts`→`compare` | HTTP 200/201/400 適切返却、WS テレメトリ実受信、4 成果物 DL 可、不正ファイル名拒否 | `FR-019`, `FR-020`, `ARC-UI-001`, `ARC-UI-002`    | 自動     |
| `TC-CTRL-004` | `E2E`         | 最小 E2E #1 (`CAN FD→ZCU→1722/SOME/IP`)  | `canfd_zcu_1722_someip.json` でフル実行、同一シード 2 回実行、AAOS Profile 比較                    | 4 成果物非空・`.pcapng` 32 件以上読戻し、同一シード完全一致、AAOS で `p99` 増加    | `FR-011`, `FR-012`, `FR-016`, `FR-021`, `NFR-004` | 自動     |
| `TC-CTRL-005` | `E2E`         | 最小 E2E #2 (`DoIP→UDS/DoCAN`)           | `doip_uds_docan.json` を `E2EScenarioRunner::RunBatch` で実行                                      | 閾値 PASS、12 件以上記録、4 成果物非空、`summary.json` 再読込一致                  | `FR-011`, `FR-012`, `FR-016`, `FR-021`            | 自動     |
| `TC-UI-001`   | `Unit`        | UI 純粋ロジック（差分・単位統一・トポロジ要約） | `diff.ts` / `telemetry.ts` / `topology.ts` の単位自動切替・割合合計・履歴上限・`grpc_vss`/`vhal` 要約を Vitest 実行 | 全ケース PASS（割合合計 100%、履歴上限維持、`µs`/`ms` 統一、新プロトコル要約一致） | `FR-013`, `FR-014`, `FR-020`, `NFR-008` | 自動 |
| `TC-UI-002`   | `Integration` | WS テレメトリ契約バリデータ              | `telemetry.schema.json` 準拠ペイロードと欠損ペイロードを `isValidTelemetryMessage` 検証            | 正常ペイロード受理、欠損/不正型をすべて拒否                                        | `FR-020`, `ARC-UI-001`                            | 自動     |
| `TC-UI-003`   | `E2E`         | UI 実行制御・状態維持・比較・再接続・レスポンシブ（Issue `#9`〜`#13` 回帰） | Playwright で実行中 4 入力ロック、1 点目マーカー、スライダフォーカス維持・`input` 即時反映・トグル保持、同一ラン比較無効、過去ラン成果物切替、未接続→再接続、大遅延 `ms` 統一、`1440`/`1024`/`900`/`420` レスポンシブ＋Light/Dark を検証 | 全操作成功、4 成果物導線・比較表表示、横はみ出し 1px 以下、DTP ゲラ校了 | `FR-013`, `FR-019`, `FR-020`, `DTP-UI-001`〜`008` | 自動＋目視 |

## 廃止・置き換えたテストケース

なし（初回作成）。
