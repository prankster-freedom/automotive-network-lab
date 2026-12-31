# 作業計画書: automotive-network-lab 仕様策定・環境構築

最終更新: 2026-12-31 14:18 JST  
対象リポジトリ: https://github.com/prankster-freedom/automotive-network-lab  
参照ナレッジベース: https://github.com/prankster-freedom/prankster-freedom-knowledgebase（`main` ブランチ）

## 1. 目的（達成したいゴール）

車載で現在および今後使われるネットワークプロトコルについて、以下 2 点を本リポジトリに構築するための具体仕様を策定・実装する。

1. **プロトコル単体リファレンス環境**: PC 1 台のみで動作確認と性能プロファイリングができるリファレンス実装と実行環境、および 4 種の図解（シーケンス図・ネットワーク図・配置図・パッケージ図）による動作・依存関係解説。
2. **E2E 組み合わせ評価環境**: 1 で実装したプロトコルをある程度自由に組み合わせて、PC 1 台のみで E2E 動作確認と性能プロファイリングができる環境。

## 2. 確定済みの前提条件

| 項目                                   | 決定事項 |
| :------------------------------------- | :------- |
| 実行・開発環境                         | 初版は **Windows 10/11 (x64)**。後続でフォークし **Ubuntu 24.04+（WSL2 含む）** 対応を追加 |
| リファレンス実装の主言語・ツールチェーン | **C17 / C++20**、**`clang-cl`（MSVC ABI）** + Visual Studio Build Tools + **CMake 3.30+** + **Ninja** + **vcpkg（`x64-windows`）** |
| テスト・可視化 UI                      | **Node.js 26 LTS + TypeScript + Vite**（ヘッドレス C/C++ エンジンとは REST / WebSocket / JSON 境界で分離） |
| OS・仮想化層の性能影響模擬             | アプローチ C 第 1 段階として、初版は 4 段直列 `Platform Profile`（統計・状態モデル注入＋デュアルクロック）を組み込み、将来 Ubuntu で実測較正 |
| 図解・ドキュメント化                   | **Mermaid / PlantUML** を基本とし、**Lucivo** 互換・外部サイドカー JSON（`<文書名>.lucivo-layout.json`）で配置管理 |
| 初期ブランチ運用（`0.y.z`）            | 当面は **`main` + `feature/*`（および `fix/*`）**。Canary 2 段階運用は `1.0.0` 以降または別途指示時に導入 |
| 利用 AI ツール・契約形態               | **Antigravity（Pro / Ultra）** ＋ **Claude Code** 併用 |

## 3. 参照する既存ナレッジ（knowledgebase `main` ブランチ）

- `knowledge/technology-map/technology-catalog.md`（車載通信・診断、組込み、実行基盤、言語、セキュリティの区分）
- `knowledge/technology-map/technology-use-cases.md`（車載 3 大ユースケース: つながる車 / 車を動かす制御 / 運転支援とコックピット）
- `knowledge/technology-map/automotive-software-companies.md`（関連企業・基盤 SW・ツール一覧）
- `topics/work-history-2001-2017.md`（普遍的な車載システム工学の背景・設計根拠のみ一般化して参照。公開文書へ個人情報は非露出）

## 4. 全体フェーズと進捗

| フェーズ                                  | 担当     | 内容                                                                                                     | 状態             | 成果物 |
| :---------------------------------------- | :------- | :------------------------------------------------------------------------------------------------------- | :--------------- | :----- |
| **Phase 0: リポジトリ初期整備**           | 開発環境 | `remote-board`（orphan）作成、`main` への共通ルール・スキル一式移植                                      | **完了**         | `main` (`b62e511`), `remote-board:plan.md` |
| **Phase 1: 調査設計・DR プロンプト作成**  | 開発環境 | 初期スコープ案と Deep Research 用プロンプト（DR-1 / DR-2 / DR-3）の作成                                | **完了**         | `remote-board:phase1-scope.md`, `remote-board:deep-research-prompts.md` |
| **Phase 2: 広域サーベイ**                 | 広域調査 | DR-1 / DR-2 / DR-3 を 3 本別々に実行し `feature/web-investigation` へ格納                                | **完了**         | `feature/web-investigation` (`ce3b15c`): `DR-1.md`〜`DR-3.md` |
| **Phase 3: 結果統合・補完調査・仕様確定** | 開発環境 | DR 結果と既存ナレッジ統合、規格/GitHub/vcpkg 一次検証、具体仕様書初版（SRS・ADS・`AGENTS.repo.md`）策定 | **完了**         | `feature/web-investigation` (`6142dae`): `phase3-synthesis.md`, `AGENTS.repo.md`, `doc/SRS.md`, `doc/SRS/features/*`, `doc/ADS.md` |
| **Phase 4: 実装開始（MVP: Tier 1）**      | 開発環境 | `swe3 → test` に沿った MVP 骨格・Tier 1 プロトコル・4 種図解・最小 E2E・TypeScript UI MVP の実装・検証   | **着手準備完了** | ソースコード・図解・UI・L0〜L3 テスト |

## 5. Phase 3 成果物一覧（`feature/web-investigation` ブランチ、最新 `6142dae`）

- **`web-investigation/phase3-synthesis.md`** (`97aca2e`): DR-1〜3 × knowledgebase 統合、一次情報訂正 5 点、OSS/vcpkg 検証マスター表、Tier 1〜4 ロードマップ
- **`AGENTS.repo.md`** (`e428581`): 利用ツール、初期ブランチ運用、`clang-cl` + vcpkg 規約、ライセンス境界、Lucivo 4 種図解・サイドカー規約
- **`doc/SRS.md` ＋ `doc/SRS/features/*.md`（計 6 ファイル）** (`4668844`): `ISO/IEC/IEEE 29148` 準拠、`FR-001`〜`FR-021`・`NFR-001`〜`NFR-010`、アクター/システム図
- **`doc/ADS.md`** (`6142dae`): Transport HAL、4 段 Platform Profile 拡張フック、デュアルクロック、3 ステージ非干渉プロファイリング、REST/WS 契約、依存版方針、L0〜L4 テスト境界、ファイル・モジュール・テスト依存マップ

## 6. Phase 3 確定事項サマリと Phase 4（MVP）実行計画

### 6.1 Phase 3 確定事項サマリ

- **ビルド・依存版**: Windows `clang-cl`（`vcvars64.bat` 環境、Ninja、vcpkg 標準 `x64-windows`、`VCPKG_CHAINLOAD_TOOLCHAIN_FILE` 不使用）。主要版は `OpenSSL 3.5.10` LTS（PQC 内蔵・2030-04 EOL）、`Fast DDS 3.6.3`（vcpkg、`cyclonedds 0.10.5` 版遅れ回避）、`vsomeip 3.8.0`（SOME/IP-TP 実装確認済）、`Open1722 v0.9.8`、`iso14229 0.11.0`、`hdr-histogram 0.12.1`、`Perfetto v60.0` C SDK、`tracy 0.15.1`（`on-demand`）、`IXWebSocket 13.0.0`、`glaze 9.1.0`、`cpp-httplib 0.73.0`、`GoogleTest 1.18.0`、`Node.js 26 LTS`（2029-04 EOL）。
- **ライセンス・非同梱境界**: `open-secoc-lab` は `LICENSE` 不在のため流用禁止（`OpenSSL 3.5.10` クリーンルーム自前実装）。`zenoh-dissector` / `wireshark-xcp-dissector` / `WinDivert` はリポジトリ非同梱。
- **対象プロトコル優先度**:
  - **Tier 1（Phase 4: MVP）**: `CAN/FD/XL` 仮想バス、`DoCAN/UDS`、`DoIP`、`SOME/IP + SD + TP`、`AVTP / IEEE 1722-2025 ACF` ＋ 基盤・UI MVP
  - **Tier 2（Phase 5）**: `DDS`、`Zenoh`、`SOVD / SOVD2UDS`、`XCPlite`（`A-1`, `A-2`, `B-1`）
  - **Tier 3（Phase 6）**: `SecOC` / `CANsec` 模擬、`TLS 1.3 + PQC`、`HTTP/3 (QUIC)`、`gRPC / VSS / MQTT 5.0`、`uProtocol`、エッジ近似、全 7 Platform Profile（`B-2`, `C-1`, `C-2`）
  - **Tier 4（Phase 7）**: Ubuntu 24.04+ / WSL2 フォーク（`SocketCAN` / `AF_VSOCK` / `tc` / `iceoryx2` / 実測 `EmpiricalCDF` 較正）

### 6.2 Phase 4（MVP 実装: Tier 1）実行計画

推奨モデル区分: コーディング中心のため **中（標準: Gemini 4 Neon・Medium / Sonnet 5.5・Medium）〜中高（Gemini 4 Neon・High）**。設計見直し・`clang-cl` 難所対応時は上位区分へ切替。

1. **Step 4-1（Phase 3 仕様レビュー・`main` 反映 PR・MVP ブランチ準備）**: `feature/web-investigation` の仕様書（`AGENTS.repo.md`, `doc/SRS.md`, `doc/ADS.md`）をユーザーレビューし、PR で `main` へマージした後、MVP 実装ブランチ（例: `feature/mvp-core-hal`）を切る（PR 作成・マージはユーザー確認後）。
2. **Step 4-2（ビルド骨格・コア基盤実装＋L1/L2 テスト）**: `CMakeLists.txt` / `CMakePresets.json` / `vcpkg.json` を作成し、`engine/core/`、`engine/transport/`（仮想 CAN＋IP＋障害注入＋`.pcapng`）、`engine/platform/`（4 段フック骨格＋`NativeBaseline`）、`engine/profiling/`（Ring Buffer＋`HdrHistogram_c`＋JSON/CSV/`Perfetto C SDK`）と L1/L2 テストを実装・確認。
3. **Step 4-3（Tier 1 プロトコル単体リファレンス＆4 種図解）**: `can_uds_doip`（`CAN/FD/XL`、`iso14229 0.11.0`、自前 `DoIP`）および `someip_avtp`（`vsomeip 3.8.0` UDP+TP/TCP、`Open1722 v0.9.8`）を実装し、`protocols/<id>/README.md` に 4 種図解＋サイドカー JSON を整備（実機 Windows 環境で `clang-cl` PoC 確認）。
4. **Step 4-4（最小 E2E ワークベンチ・TypeScript UI MVP・L3 検証）**: `engine/gateway/`・`engine/control/`（REST/WS・CLI）と `ui/`（Node.js 26 LTS + TypeScript + Vite）を統合し、最小 E2E（`CAN FD → ZCU → 1722/SOME/IP`、`DoIP → UDS/DoCAN`）の L0〜L3 検証と L4（Wireshark / Perfetto / Lucivo）確認を行う。
