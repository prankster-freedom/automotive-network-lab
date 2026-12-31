---
title: automotive-network-lab テスト仕様 コア基盤 4 モジュール
description: engine/core・transport・platform・profiling のテスト戦略・レベル配分・テストケース（対応する要求: FR-006〜FR-009, FR-014〜FR-019, NFR-001〜NFR-004, NFR-006, NFR-008）。
tags: ["automotive-network-lab", "テスト仕様", "core-foundation"]
---

# テスト仕様: コア基盤 4 モジュール（`CORE` / `HAL` / `PLAT` / `PROF`）

対応する要求仕様: [`doc/SRS.md`](../SRS.md)（`FR-006`〜`FR-009`, `FR-014`〜`FR-019`, `NFR-001`〜`NFR-004`, `NFR-006`, `NFR-008`）／対応する設計: [`doc/ADS.md`](../ADS.md)（3 章・6 章・7 章）

## テスト戦略・レベル配分

検証観点を最小有効レベル（L0 `Static` / L1 `Unit` / L2 `Integration` / L3 `E2E` / L4 `Manual`）に割り当てる。Step 4-2 では基盤 4 モジュールのみを実装対象とするため、E2E シナリオ（L3）と外部ツール目視（L4）は Step 4-3 / 4-4 へ委譲する。

| レベル   | 適用する設計技法・検証観点                             | このレベルを選んだ根拠（E2E 対象・非対象の判断含む） | 主なテストファイル               |
| :------- | :----------------------------------------------------- | :--------------------------------------------------- | :------------------------------- |
| `Static` | フォーマット・スキル構成整合・警告ゼロビルド           | 実行前に決定論的・最速で検出できるため               | `clang-format`, `skill-lint.cjs` |
| `Unit`   | 境界値・状態遷移・シード固定再現性・単調性・算術計算   | 最速・最小ノイズで純粋ロジックを網羅できるため       | `tests/unit/*.cpp`（8 スイート） |
| `Integration` | 6 境界単調性・OS タイマー診断・`.pcapng`/`.pftrace`/IP 契約 | 実プロトコルや UI 起動なしで I/F 境界を検証できるため | `tests/integration/*.cpp`（5 スイート） |
| `E2E`    | Step 4-3 / 4-4 で追加（対象外）                        | Gateway / Adapter / UI が未実装のため                | -                                |
| `Manual` | Wireshark / Perfetto GUI / Lucivo 実表示確認（対象外） | マイルストーン時（Step 4-3 / 4-4）に実施するため     | -                                |

## 前提

- 非決定要素（時刻・乱数）は `VirtualClockStrategy` とシード固定 `std::mt19937_64` で制御する。
- テスト生成ファイル（`.pcapng`, `.pftrace`, `summary.json`, `metrics.csv`）はすべてリポジトリ内 `work/test/` 配下に書き出す。
- Windows CI（`windows-latest`）では `clang-cl` + Ninja + vcpkg 標準 `x64-windows` トリプレットを使用する。

## 変更の影響分析（新規作成のため初回）

- 起点（`doc/ADS.md` 7 章 `ARC-MAP-001`）: `engine/core/`, `engine/transport/`, `engine/platform/`, `engine/profiling/` → `tests/unit/`（8 本）・`tests/integration/`（5 本）

| レベル        | 区分     | 対象 TC・スイート                | 根拠（省略理由を含む） |
| :------------ | :------- | :------------------------------- | :--------------------- |
| `Static`      | 新規追加 | `clang-format`, `skill-lint.cjs` | 全変更の必須ゲート     |
| `Unit`        | 新規追加 | `TC-CORE-*`, `TC-HAL-*`, `TC-PLAT-*`, `TC-PROF-*`（計 8 ファイル） | 基盤 4 モジュールの純粋ロジック検証 |
| `Integration` | 新規追加 | `clock_diag_test`, `vcan_pcapng_test`, `loopback_ip_test`, `platform_pipeline_test`, `perfetto_export_test` | OS API・ファイル契約・パイプライン連携検証 |
| `E2E`         | 対象外   | -                                | Gateway / Adapter / UI が Step 4-3/4-4 対象のため |

## 実行するコマンド

| レベル        | 目的           | コマンド |
| :------------ | :------------- | :------- |
| `Static`      | 書式・構成検査 | `clang-format --dry-run --Werror $(find engine tests -name '*.hpp' -o -name '*.cpp') && node agents-support-tools/skill-lint/skill-lint.cjs` |
| `Unit`        | L1 全体 / 個別 | `ctest --preset <preset> -L L1 --output-on-failure` / `ctest --preset <preset> -R vcan_arbiter_test --output-on-failure` |
| `Integration` | L2 全体 / 個別 | `ctest --preset <preset> -L L2 --output-on-failure` / `ctest --preset <preset> -R perfetto_export_test --output-on-failure` |

## 作業の規模の見積もり

- 規模: L1 単体テスト 8 スイート・L2 結合/契約テスト 5 スイート（ローカル・CI 合計実行時間 数秒〜十数秒程度）
- 難易度: 中（Windows `clang-cl` + vcpkg `x64-windows` 実リンク検証と `Perfetto C SDK v60.0` 統合を含むため）

## テストケース

| ID            | レベル        | 観点                                       | 前提・手順（Given / When）                                  | 期待結果（Then: 要求に基づく条件）                         | 対応する要求・設計・変更要求                  | 確認方法 |
| :------------ | :------------ | :----------------------------------------- | :---------------------------------------------------------- | :--------------------------------------------------------- | :-------------------------------------------- | :------- |
| `TC-CORE-001` | `Unit`        | 仮想クロック単調進行と 6 境界計算          | `VirtualClockStrategy` 進行・`TraceTimestamps` 値設定・逆転 | 過去へ戻らず `IsMonotonic()` が逆転を検出する              | `FR-014`, `ARC-PLAT-001`, `ARC-PLAT-004`      | 自動     |
| `TC-CORE-002` | `Unit`        | アリーナアラインメントと固定プール二重返却 | `ArenaBuffer` 確保/超過、`FixedSlotPool` 貸出/二重返却      | 境界整列・超過時空 `span`・二重返却拒否                    | `NFR-003`, `ARC-HAL-001`                      | 自動     |
| `TC-CORE-003` | `Integration` | タイマー自己診断とリソース計測             | `RunClockSelfDiagnostics`、`RealTimeHybridSpinClock`、サンプラ | 周波数・コストが正値、2 ms 待機完了、Working Set/RSS が正値 | `FR-015`, `FR-017`, `ARC-PLAT-004`        | 自動     |
| `TC-HAL-001`  | `Unit`        | CAN/FD/XL 境界・ID 優先度調停・BRS 短縮    | 異種フォーマット・異 ID フレームを投入し `FlushArbitrated`  | 上限違反拒否、小 ID 先着、同一 ID は FIFO、BRS で占有時間短縮 | `FR-006`, `ARC-HAL-002`                    | 自動     |
| `TC-HAL-002`  | `Unit`        | 障害注入のシード再現性とトークンバケット   | 同一シード 2 インスタンス評価、帯域上限超過、動的設定更新   | ロス/遅延列完全一致、枯渇時ペーシング付与、更新後即時反映  | `FR-008`, `NFR-004`, `ARC-HAL-003`            | 自動     |
| `TC-HAL-003`  | `Integration` | `.pcapng` 書出しと読戻し整合               | Classic / FD / XL をブローカー経由で `.pcapng` 出力し再読込 | `LINKTYPE_CAN_SOCKETCAN`・ID 昇順・`trace_id` コメント一致 | `FR-009`, `FR-016`, `ARC-HAL-002`             | 自動     |
| `TC-HAL-004`  | `Integration` | マルチループバック UDP/TCP 送受信と障害    | `127.0.0.10`↔`127.0.0.20` UDP、`127.0.0.11`↔`127.0.0.21` TCP | ペイロード完全一致・送信元 IP 分離・動的ロスで `kDroppedByFault` | `FR-007`, `FR-008`, `ARC-HAL-003`, `ARC-HAL-004` | 自動 |
| `TC-PLAT-001` | `Unit`        | Stage A〜D 個別挙動（バッチ/VUR/分割/HoL） | 予算・タイムアウト、値不変、1,200 B 分割、キュー溢れ投入    | 各ステージ仕様どおり放出・間引き・分割・ドロップ・HoL 遅延 | `FR-018`, `ARC-PLAT-002`                      | 自動     |
| `TC-PLAT-002` | `Unit`        | `EmpiricalCDF`・7 プリセット・シード再現性 | CDF 検証/補間、全プリセット名変換、同一シード実行           | 単調性チェック・全 7 種一致・出力 `T5` 完全一致            | `FR-018`, `FR-019`, `NFR-004`, `ARC-PLAT-003` | 自動     |
| `TC-PLAT-003` | `Integration` | 基準線ゼロ遅延と複合パイプライン連携       | `NativeBaseline`、QNX→VirtIO→AAOS 複合→Aggregator           | 基準線 `T5-T0=0`、複合時に全件単調で分位点算出可能         | `FR-014`, `FR-018`, `ARC-PLAT-002`            | 自動     |
| `TC-PROF-001` | `Unit`        | Lock-Free Ring Buffer 満杯/MPMC 整合       | 4 Producer / 1 Consumer で 2,000 件送受信                   | 全件欠落なく合計一致、満杯時 `DroppedCount` 加算           | `NFR-003`, `ARC-PROF-001`                     | 自動     |
| `TC-PROF-002` | `Unit`        | `HdrHistogram_c` 分位点・効率・JSON 出力   | 10〜1,000 µs 線形 100 件＋ドロップ 25 件集計                | ロス率 20%・ヘッダ率 40%・分位点/IQR/JSON キー整合         | `FR-015`, `ARC-PROF-002`                      | 自動     |
| `TC-PROF-003` | `Integration` | `summary.json`/`metrics.csv`/`.pftrace`    | 10 イベントを集計・エクスポート                             | 3 ファイルすべて非空で生成完了                             | `FR-015`, `FR-016`, `NFR-006`, `ARC-PROF-003` | 自動     |

## 廃止・置き換えたテストケース

なし（初回作成）。
