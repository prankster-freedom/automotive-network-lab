# 作業計画書: automotive-network-lab 仕様策定・環境構築

最終更新: 2026-12-31 10:22 JST  
対象リポジトリ: https://github.com/prankster-freedom/automotive-network-lab  
参照ナレッジベース: https://github.com/prankster-freedom/prankster-freedom-knowledgebase（`main` ブランチ）

## 1. 目的（達成したいゴール）

車載で現在および今後使われるネットワークプロトコルについて、以下 2 点を本リポジトリに構築するための具体仕様を策定・実装する。

1. **プロトコル単体リファレンス環境**: PC 1 台のみで動作確認と性能プロファイリングができるリファレンス実装と実行環境、および 4 種の図解（シーケンス図・ネットワーク図・配置図・パッケージ図）による動作・依存関係解説。
2. **E2E 組み合わせ評価環境**: 1 で実装したプロトコルをある程度自由に組み合わせて、PC 1 台のみで E2E 動作確認と性能プロファイリングができる環境。

## 2. 確定済みの前提条件

| 項目 | 決定事項 |
| :--- | :--- |
| 実行・開発環境 | 初版は **Windows**。後続でリポジトリをフォークし **Ubuntu（WSL2 含む）** 対応を追加 |
| リファレンス実装の主言語・コンパイラ | **C / C++**（コンパイラは **Clang** を基本とし、CMake + Ninja でクロスプラットフォーム対応を見据える） |
| テスト・可視化 UI | **TypeScript** 等（C/C++ エンジンとはプロトコル／計測データ境界で分離） |
| OS・仮想化層の性能影響模擬（将来） | 初版必須ではないが、将来的に **AAOS / VHAL・QNX・ハイパーバイザ** による性能影響（遅延・ジッタ・IPC/仮想 NIC オーバーヘッド等）を模擬できる拡張ポイントを設計に織り込む |
| 図解・ドキュメント化 | **Mermaid / PlantUML** を基本とし、**Lucivo** でレイアウトを整えてドキュメント化 |

## 3. 参照する既存ナレッジ（knowledgebase `main` ブランチ）

- `knowledge/technology-map/technology-catalog.md`（車載通信・診断、組込み、実行基盤、言語、セキュリティの区分）
- `knowledge/technology-map/technology-use-cases.md`（車載 3 大ユースケース: つながる車 / 車を動かす制御 / 運転支援とコックピット）
- `knowledge/technology-map/automotive-software-companies.md`（関連企業・基盤 SW・ツール一覧）
- `topics/work-history-2001-2017.md`（システム・SW アーキテクチャ、xILS/HIL 検証の背景）

## 4. 全体フェーズと進捗

| フェーズ | 担当 | 内容 | 状態 | 成果物 |
| :--- | :--- | :--- | :--- | :--- |
| **Phase 0: リポジトリ初期整備** | 開発環境 | `remote-board`（orphan）作成、`main` への Lucivo 共通ルール・スキル一式移植 | **完了** | `main` (`b62e511`), `remote-board:plan.md` |
| **Phase 1: 調査設計・DR プロンプト作成** | 開発環境 | 既存ナレッジ統合に基づく初期スコープ案と、Deep Research 用プロンプト（DR-1 / DR-2 / DR-3）の作成 | **完了** | `remote-board:phase1-scope.md`, `remote-board:deep-research-prompts.md` |
| **Phase 2: 広域サーベイ** | 広域調査 | DR-1 / DR-2 / DR-3 を 3 本別々に実行し `feature/web-investigation` へ格納 | **完了** | `feature/web-investigation` (`ce3b15c`): `web-investigation/DR-1.md` (98 KB), `DR-2.md` (54 KB), `DR-3.md` (76 KB) |
| **Phase 3: 結果統合・補完調査・仕様確定** | 開発環境 | DR 結果と既存ナレッジの統合、一次情報の補完確認、新規リポジトリの具体仕様書（MVP〜段階拡張ロードマップ・単体/E2E アーキテクチャ・図解規約）の策定 | **着手準備完了** | 調査統合レポート・仕様書一式（`feature/web-investigation`） |
| **Phase 4: 実装開始（MVP）** | 開発環境 | `swe1 → swe2 → swe3 → test` に沿った MVP の設計・実装 | 未着手 | ソースコード・図解・UI |

## 5. Phase 2 調査レポート概要（`feature/web-investigation` ブランチ）

- **`web-investigation/DR-1.md`**: 車載ネットワークプロトコルの現在・今後（〜2030 年代）と SDV / ゾーンアーキテクチャの E2E 組み合わせパターン
- **`web-investigation/DR-2.md`**: Windows + Clang 対応の C/C++ 車載プロトコル OSS 実装比較・PC 単体仮想ネットワーク代替・プロファイリング基盤
- **`web-investigation/DR-3.md`**: AAOS / VHAL・QNX・車載ハイパーバイザの通信性能影響分析と単一 PC 評価環境への模擬実装設計

## 6. Phase 3 実行計画（次のアクション）

作業ブランチ: `feature/web-investigation`（`main` `b62e511` 派生）

1. **Step 3-1（構造化抽出・論点整理 / 目安 7 分）**: `DR-1.md`〜`DR-3.md` および `prankster-freedom-knowledgebase`（`main`）の計 7 ファイル（約 300 KB）を並列分割して構造化抽出し、矛盾・未検証点（2026 年末時点の規格・OSS 対応状況・ライセンス・Windows `clang-cl` / `vcpkg` パッケージ実在性・出典の信頼性）を洗い出す。
2. **Step 3-2（一次情報の補完調査・技術選定確定 / 目安 7 分）**: Web・GitHub 一次情報で未検証点を裏付け、採用 OSS と自前最小リファレンス実装の切り分け、Windows `clang-cl` + CMake + Ninja + vcpkg 構成、仮想ネットワーク・計測方式を確定する。
3. **Step 3-3（統合レポート・具体仕様書の策定 / 目安 10 分）**:
   - 調査統合・補完検証レポート（`web-investigation/phase3-synthesis.md`）
   - リポジトリ固有規則（`AGENTS.repo.md`）および具体仕様書（`doc/SRS.md`・`doc/SRS/features/*`・`doc/ADS.md` 初版、または統合マスター仕様書。対象プロトコル優先度、MVP〜段階拡張ロードマップ、Transport HAL、Platform Profile 拡張フック、4 種図解＆Lucivo 連携規約、性能プロファイリング＆TypeScript UI 仕様を含む）
4. **Step 3-4（永続化・Phase 4 引き継ぎ / 目安 5 分）**: `feature/web-investigation` へのコミット・push と `remote-board:plan.md` の更新・push を行い、Phase 4 の引き継ぎを提示する。

### 着手時の確認事項（未指定の場合のみ確認）

1. **成果物構成**: `web-investigation/phase3-synthesis.md` ＋ `AGENTS.repo.md` ＋ `doc/SRS.md`（および `features/*`）・`doc/ADS.md` 初版まで作成するか、統合マスター仕様書までとし `SRS` / `ADS` 分割は Phase 4 で行うか（既定推奨: 前者）。
2. **永続化範囲**: `feature/web-investigation` への push と `remote-board:plan.md` 更新までとするか、PR 作成まで進めるか（既定推奨: push まで）。
3. **ブランチ運用前提**: `AGENTS.repo.md` のブランチ運用は当面 `main` + `feature/*`（`0.y.z` 初期開発、Canary 2 段階運用は別途導入指示時）とするか（既定推奨: `main` + `feature/*`）。
