# 作業計画書: automotive-network-lab 仕様策定・環境構築

最終更新: 2026-12-31 19:23 JST  
対象リポジトリ: https://github.com/prankster-freedom/automotive-network-lab  
参照ナレッジベース: https://github.com/prankster-freedom/prankster-freedom-knowledgebase（`main` ブランチ）

## 1. 目的（達成したいゴール）

車載で現在および今後使われるネットワークプロトコルについて、以下 2 点を本リポジトリに構築するための具体仕様を策定・実装する。

1. **プロトコル単体リファレンス環境**: PC 1 台のみで動作確認と性能プロファイリングができるリファレンス実装と実行環境、および 4 種の図解（シーケンス図・ネットワーク図・配置図・パッケージ図）による動作・依存関係解説。
2. **E2E 組み合わせ評価環境**: 1 で実装したプロトコルをある程度自由に組み合わせて、PC 1 台のみで E2E 動作確認と性能プロファイリングができる環境。

## 2. 確定済みの前提条件

| 項目                                     | 決定事項                                                                                                                                      |
| :--------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------- |
| 実行・開発環境                           | 初版は **Windows 10/11 (x64)**。後続でフォークし **Ubuntu 24.04+（WSL2 含む）** 対応を追加                                                    |
| リファレンス実装の主言語・ツールチェーン | **C17 / C++20**、**`clang-cl`（MSVC ABI、VS 2026 `14.52` では `22.1+` 必須）** + Visual Studio Build Tools + **CMake 3.30+** + **Ninja** + **vcpkg（`x64-windows`）** |
| テスト・可視化 UI                        | **Node.js 26 LTS + TypeScript + Vite**（ヘッドレス C/C++ エンジンとは REST / WebSocket / JSON 境界で分離）                                    |
| OS・仮想化層の性能影響模擬               | アプローチ C 第 1 段階として、初版は 4 段直列 `Platform Profile`（統計・状態モデル注入＋デュアルクロック）を組み込み、将来 Ubuntu で実測較正  |
| 図解・ドキュメント化                     | **Mermaid / PlantUML** を基本とし、**Lucivo** 互換・外部サイドカー JSON（`<文書名>.lucivo-layout.json`）で配置管理                           |
| 初期ブランチ運用（`0.y.z`）              | 当面は **`main` + `feature/*`（および `fix/*`）**。Canary 2 段階運用は `1.0.0` 以降または別途指示時に導入                                     |
| リポジトリ可視性                         | `public`（GitHub Actions `windows-latest` 無制限利用可）                                                                                      |
| 利用 AI ツール・契約形態                 | **Antigravity（Pro / Ultra）** ＋ **Claude Code** 併用                                                                                        |

## 3. 参照する既存ナレッジ（knowledgebase `main` ブランチ）

- `knowledge/technology-map/technology-catalog.md`（車載通信・診断、組込み、実行基盤、言語、セキュリティの区分）
- `knowledge/technology-map/technology-use-cases.md`（車載 3 大ユースケース: つながる車 / 車を動かす制御 / 運転支援とコックピット）
- `knowledge/technology-map/automotive-software-companies.md`（関連企業・基盤 SW・ツール一覧）
- `topics/work-history-2001-2017.md`（普遍的な車載システム工学の背景・設計根拠のみ一般化して参照。公開文書へ個人情報は非露出）

## 4. 全体フェーズと進捗

| フェーズ                                 | 担当     | 内容                                                                                                     | 状態              | 成果物                                                                                               |
| :--------------------------------------- | :------- | :------------------------------------------------------------------------------------------------------- | :---------------- | :--------------------------------------------------------------------------------------------------- |
| **Phase 0: リポジトリ初期整備**          | 開発環境 | `remote-board`（orphan）作成、`main` への共通ルール・スキル一式移植                                      | **完了**          | `main` (`b62e511`), `remote-board:plan.md`                                                           |
| **Phase 1: 調査設計・DR プロンプト作成** | 開発環境 | 初期スコープ案と Deep Research 用プロンプト（DR-1 / DR-2 / DR-3）の作成                                  | **完了**          | `remote-board:phase1-scope.md`, `remote-board:deep-research-prompts.md`                              |
| **Phase 2: 広域サーベイ**                | 広域調査 | DR-1 / DR-2 / DR-3 を 3 本別々に実行し `feature/web-investigation` へ格納                                | **完了**          | `feature/web-investigation` (`ce3b15c`): `DR-1.md`〜`DR-3.md`                                        |
| **Phase 3: 結果統合・補完調査・仕様確定** | 開発環境 | DR 結果と既存ナレッジ統合、規格/GitHub/vcpkg 一次検証、具体仕様書初版（SRS・ADS・`AGENTS.repo.md`）策定 | **完了**          | `main` (`61c7284`, PR #1 Rebase マージ済)                                                            |
| **Phase 4: 実装開始（MVP: Tier 1）**     | 開発環境 | Step 4-1〜4-2 統合済。Step 4-3 実装・CI 全 PASS（PR #3 レビュー待ち）。次工程は Step 4-4                 | **Step 4-3 完了** | `main` (`0664c01`, PR #2 マージ済), PR #3 (`feature/mvp-tier1-protocols`, `7260649`), Run `#52946142379` PASS |

## 5. Phase 3 成果物一覧（PR #1 で `main` `61c7284` へ反映済）

- **`web-investigation/phase3-synthesis.md`**: DR-1〜3 × knowledgebase 統合、一次情報訂正 5 点、OSS/vcpkg 検証マスター表、Tier 1〜4 ロードマップ
- **`AGENTS.repo.md`**: 利用ツール、初期ブランチ運用、`clang-cl` + vcpkg 規約、ライセンス境界、Lucivo 4 種図解・サイドカー規約
- **`doc/SRS.md` ＋ `doc/SRS/features/*.md`（計 6 ファイル）**: `ISO/IEC/IEEE 29148` 準拠、`FR-001`〜`FR-021`・`NFR-001`〜`NFR-010`、アクター/システム図
- **`doc/ADS.md`**: Transport HAL、4 段 Platform Profile 拡張フック、デュアルクロック、3 ステージ非干渉プロファイリング、REST/WS 契約、依存版方針、L0〜L4 テスト境界、ファイル・モジュール・テスト依存マップ

## 6. Phase 3〜4 技術知見と実行計画

### 6.1 ビルド・依存統合の技術知見（Step 4-2 / Step 4-3 実証済）

- **Windows ローカル環境**:
  - **VS 2026（MSVC `14.52`）**: `STL1000` エラー回避のため **Clang `22+`** が必須。GitHub 配布の未署名 LLVM アーカイブは端末の実行制御で拒否される環境があるため、Microsoft 署名済の VS Build Tools 同梱 `VC\Tools\Llvm\x64\bin`（`clang-cl 22.1.3` / `clang-format 22.1.3`）を標準利用する。
  - **vcpkg**: `work/toolchains/vcpkg`（Git 版 `2026-11-30`）＋バイナリキャッシュ `work/toolchains/vcpkg-archives`＋`work/toolchains/invoke-dev.ps1` で再現可能に構築済。
- **外部 OSS 3 本の `clang-cl 22.1.3` 統合知見（Step 4-3）**:
  - **`iso14229 0.11.0`**: tarball 内の `examples/` symlink 展開エラー回避のため、`iso14229.c` / `iso14229.h` 単体を SHA256 固定で直接取得し、`clang-cl` における `ISOTP_PACKED_STRUCT` マクロ位置エラーを CMake 側置換パッチで解消。また `UDSClientPoll()` は Negative Response（`0x7F`）受信時に `UDS_EVT_ResponseReceived` ではなく `UDS_EVT_Err` を発行するため、`UdsClientNode` 側で `recv_buf[0] == 0x7F` を応答として捕捉する。
  - **`Open1722 v0.9.8`**: tarball 内 symlink（`_codeql_detected_source_root`）と上流 CMake の Windows 未対応を回避するため、`GIT_REPOSITORY` + `SOURCE_SUBDIR` スキップ方式で `open1722_c`（`InlineExports.c`）として統合。共通ヘッダ長マクロ名は `AVTPDU_COMMON_LEN`。
  - **`vsomeip 3.8.0`**: vcpkg Boost `1.92.0` 最小構成（72 パッケージ、`boost-stacktrace` は `platform: linux`）で `vsomeip3.dll`（4.9 MB）をビルド・キャッシュ済。SOME/IP-TP の公式 JSON キーは **`"someip-tp"`** と **`"max-payload-size-unreliable"`**。同一プロセス連続実行では `create_application(name, cfg_path)`・ポート派生アプリ ID・`remove_application()` が安定動作に必須。
- **既知事項・残リスク**:
  - ローカル PC の実行制御により `anl_proto_runner.exe` の直接起動のみ `Access is denied` となる事象を確認済（L1/L2 全 20 テスト実行ファイルは起動・全件 PASS）。
  - Windows 版 `vsomeip 3.8.0` は `-DBOOST_ASIO_DISABLE_IOCP`（`select` 動作）制約下で動作。
  - Linux 事前検証では `glaze 9.1.0` のため `clang-19+` が必須。

### 6.2 Phase 4（MVP 実装: Tier 1）実行計画と進捗

1. **Step 4-1（Phase 3 仕様レビュー・`main` 反映 PR・MVP ブランチ準備）** — **完了**: [PR #1](https://github.com/prankster-freedom/automotive-network-lab/pull/1) Rebase マージ（`main` `61c7284`）。
2. **Step 4-2（ビルド骨格・コア基盤実装＋L1/L2 テスト＋Windows CI）** — **完了・`main` 統合済**: ローカル Windows 実機（`clang-cl 22.1.3`: L0 PASS / 警告 0 件 / L1 8/8 PASS / L2 5/5 PASS・`capture.pcapng` / `trace.pftrace` / `clock_diag` 確認済）および [Run #52918817926](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/52918817926) PASS 後、[PR #2](https://github.com/prankster-freedom/automotive-network-lab/pull/2) を Rebase マージ（`main` `0664c01`）。
3. **Step 4-3（Tier 1 プロトコル単体リファレンス＆Gateway 層＆4 種図解）** — **完了・PR #3 レビュー待ち**: [PR #3](https://github.com/prankster-freedom/automotive-network-lab/pull/3)（`feature/mvp-tier1-protocols` `7260649`）。`engine/gateway/`、`engine/adapters/can_uds_doip/`、`engine/adapters/someip_avtp/`、`anl_proto_runner`、`protocols/{can_uds_doip,someip_avtp}/`（4 種図解＋`README.lucivo-layout.json`＋`config.example.yaml`）、L1 11 本・L2 9 本、`doc/5.test_spec/tier1-protocols.md` を実装。ローカル Windows 実機（L0/L1 11/11/L2 9/9 PASS、警告 0 件）および GitHub Actions CI（[Run #52946142379](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/52946142379): L0 PASS / Windows `clang-cl` Build & L1/L2 PASS、7 m 43 s）を通過。
4. **Step 4-4（最小 E2E ワークベンチ・REST/WS 制御サーバー・TypeScript UI MVP・L3 検証）** — **次工程（未着手）**:
   - PR #3 レビュー・`main` への Rebase マージ確認後、新ブランチ（例: `feature/mvp-e2e-ui`）を作成。
   - `vcpkg.json` の `control` feature（`ixwebsocket 13.0.0`, `cpp-httplib 0.73.0`）を有効化し、`engine/control/`（REST/WS サーバー・シナリオ読込・CLI）を実装。
   - `ui/`（Node.js 26 LTS + TypeScript + Vite）でトポロジ実行制御・リアルタイム分位点/ホップ内訳グラフ・差分比較・アーティファクト導線を実装。
   - 最小 E2E（`CAN FD → ZCU → 1722/SOME/IP`、`DoIP → UDS/DoCAN`）の L0〜L3 検証（Playwright / ヘッドレス E2E）および L4 確認（Wireshark / Perfetto UI / Lucivo 実表示）を行う。
