# AGENTS.repo.md

本ファイルは `automotive-network-lab` 固有の規則・例外・具体値を定義する（共通原則は [`AGENTS.md`](AGENTS.md)、食い違う場合は本ファイルを優先）。

## 1. 利用 AI ツール・契約形態

- 利用ツール: **Antigravity（Pro / Ultra）** ＋ **Claude Code** 併用
- コスト・キャッシュ管理は `cost-management` スキルの `references/cost-antigravity.md` および `references/cost-claude-code.md` のみを参照する（該当しないツールのファイルは読まない）。

## 2. ブランチ運用・作業計画書・トラッカー

- **ブランチ・リリース運用（Canary / Official 2 段階）**:
  - `main` への直接コミット・push・マージは禁止し、必ず PR を経由する。
  - 通常の開発・検証は `feature/*`（および `fix/*`）から **`canary`** 向け PR を作成し、CI 通過後に `canary` へ Fast-Forward 統合する。`canary` への push で `.github/workflows/canary-release.yml` が Windows バイナリ＋UI のプレリリース ZIP（版付きタグ `automotive-network-lab-canary-v<X.Y.P>`）を自動公開する。
  - 正式リリースは `canary` を `main` へ昇格させたのち `release/vX.Y.Z` で版定義・`README.md`・`release-notes.md` を更新した PR を経由して発行する。`main` への版定義反映で `.github/workflows/release.yml` が Windows バイナリ＋UI の配布 ZIP（注釈付きタグ `automotive-network-lab-v<X.Y.Z>`）を自動公開し、続けて `canary-release.yml` が追従 Canary を生成する。
  - **単一の版定義ファイル**: `vcpkg.json` の `version-semver`（CMake・Vite もここから自動参照）。Canary 版算出は `tools/version.cjs`、リリース本文生成は `tools/release-body.cjs`、全版リリースノート履歴は `release-notes.md`（`README.md` は直近 2 版のみ記載）で管理し、ビルド時の版表記注入は環境変数 `AUTOMOTIVE_NETWORK_LAB_VERSION_OVERRIDE` で行う（ソースへは書き込まない）。
- **作業計画書の指定先**: Orphan ブランチ **`remote-board`** 上の `plan.md`（`main` へ PR・マージしない）。更新時は `git checkout -B remote-board origin/remote-board` で最新化してから上書きし、push 後に作業ブランチへ戻す。
- **トラッカー**: GitHub Issues（バグ・潜在不具合・CR の追跡先）。
- **CI 非同期監視の目安**: L0〜L2 ゲートは 3〜5 分、Windows フルビルド＋L3 ヘッドレス回帰は通常 10〜15 分（初回 `grpc`/`protobuf` キャッシュ生成時は約 85〜95 分程度を見込み、タイムアウトは 150 分設定・`Configure` 直後にキャッシュ保存）とし、`gh run watch <run_id> --interval 30 --exit-status` を基本とする。

## 3. 技術スタック・ビルド・ライセンス規約

- **実行・開発環境**: 初版は **Windows 10/11 (x64)** ネイティブ。後続フォークで **Ubuntu 24.04+（WSL2 含む）** 対応を追加する。
- **C/C++ エンジン（`engine/`）**:
  - **C17 / C++20**、**Clang（`clang-cl` MSVC ABI 互換）** ＋ Visual Studio Build Tools ＋ **CMake 3.30+** ＋ **Ninja** ＋ **vcpkg（`vcpkg.json` マニフェストモード、標準 `x64-windows` トリプレット）**。
  - MSYS2 `CLANG64` は非採用。`VCPKG_CHAINLOAD_TOOLCHAIN_FILE` で vcpkg 内部ポートへ `clang-cl` を強制しない（外部依存は標準 `x64-windows` で ABI 互換リンク）。
  - CMake の条件分岐は、**OS API 切替を `if (WIN32)`**、**コンパイラフラグ切替（`/EHsc /utf-8 /W4`）を `if (MSVC)`** と分離する。
  - `clang-cl` での Paho MQTT C++ 動的リンク時は `PAHO_MQTTPP_IMPORTS` を定義する。ETW 利用ファイルでは `<Windows.h>` を `<TraceLoggingProvider.h>` より先に include し、`clang-format` 並び替えから保護する。
- **制御・可視化 UI（`ui/`）**: **Node.js 26 LTS + TypeScript + Vite**（C/C++ ヘッドレス計測プロセスとは WebSocket / REST / JSON 境界で分離）。
- **ライセンス清浄性**:
  - GPL / LGPL 系外部ツール（`zenoh-dissector`、`wireshark-xcp-dissector`、`WinDivert` 等）はリポジトリに**同梱しない**。導入手順の案内または実行時の任意連携のみ許可する。
  - `LICENSE` ファイルが存在しない外部リポジトリからのコード流用は禁止する（例: `open-secoc-lab`）。
- 技術選定根拠・OSS 版方針の詳細: [`doc/ADS.md`](doc/ADS.md)、調査統合結果: [`web-investigation/phase3-synthesis.md`](web-investigation/phase3-synthesis.md)。

## 4. 4 種図解・Lucivo 連携規約

各プロトコル単体リファレンス（`protocols/<id>/README.md`）および E2E シナリオ解説には、以下 4 種の図を必ず揃える。Lucivo 全提供形態（Web / ZIP / VS Code 拡張）での直接描画と手動ドラッグ配置を前提とする。

| 図の種類       | 標準記法（Lucivo 互換）                                                  | 記述ルール・制約 |
| :------------- | :----------------------------------------------------------------------- | :--------------- |
| シーケンス図   | **Mermaid `sequenceDiagram`**（`doc/SRS.md` 等は `swe1` 準拠で **PlantUML**） | PlantUML シーケンス図は Lucivo の Mermaid 変換支援で警告 0 件となる構文のみ使用（`skinparam`, `box`, `group`, `ref over`, `create`, `destroy`, `return`, 色付き矢印を禁止） |
| ネットワーク図 | **Mermaid `flowchart`**                                                  | `subgraph sgId["表示名"]` 形式・ラベルダブルクォート徹底（結線形状切替・手動配置対応） |
| 配置図         | **Mermaid `flowchart`** または **PlantUML コンテナ図**                   | `node` / `frame` / `component` / `artifact` のネスト（メンバ定義なし）。Web 版 C4 俯瞰は Structurizr DSL `deployment` 補助併用可 |
| パッケージ図   | **PlantUML パッケージ図**（または Mermaid `classDiagram` / `flowchart`） | `package` / `component` / `interface` のみ（直接描画・子孫一括ドラッグ手動配置対応） |

- **手動レイアウトの保存**: 座標情報は文書本体を汚さないよう原則**外部サイドカー JSON（`<文書名>.lucivo-layout.json`）**へ保存する。フェンス属性は `id=<図ID> layout=./<文書名>.lucivo-layout.json` 形式で付与する。

## 5. 固有ドキュメント・ソース格納先

| パス                                  | 役割                                                                         |
| :------------------------------------ | :--------------------------------------------------------------------------- |
| `web-investigation/`                  | 調査レポート（`DR-1.md`〜`DR-3.md`、`phase3-synthesis.md`）                  |
| `doc/SRS.md`, `doc/SRS/features/*.md` | 要求仕様書（全体・feature 別。`ISO/IEC/IEEE 29148` 参照）                    |
| `doc/ADS.md`                          | アーキテクチャ設計仕様書（依存版方針・ファイル/モジュール/テスト依存マップ） |
| `doc/5.test_spec/`                    | テスト仕様書（L0〜L4 戦略・TC 定義）                                         |
| `protocols/<id>/`                     | プロトコル単体リファレンス（`README.md`＋4 種図解＋サイドカー JSON＋設定例） |
| `scenarios/`                          | 宣言的 E2E トポロジ・Platform Profile・標準ベンチマークシナリオ（YAML / JSON） |
| `engine/`, `ui/`, `tests/`, `tools/`  | C/C++20 エンジン、TypeScript UI、L1〜L3 テスト、補助スクリプト（詳細配置は `doc/ADS.md`） |

## 6. 開発・レビュー時の追加注意点

- **非公開配慮**: 公開文書・コミット本文に個人情報や特定個人経歴を含めない。設計根拠は普遍的な車載システム工学の制約・原理として記述する。
- **表整形と整合検査**: Markdown 作成・更新時は `node agents-support-tools/md-table-align/align-tables.cjs <対象>` で表を整形し、ルール・スキル変更時は `node agents-support-tools/skill-lint/skill-lint.cjs` でエラー 0 件・警告 0 件を確認する。
