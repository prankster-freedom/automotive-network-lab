# 作業計画書: automotive-network-lab 仕様策定・環境構築

最終更新: 2026-12-31 01:08 JST  
対象リポジトリ: https://github.com/prankster-freedom/automotive-network-lab  
参照ナレッジベース: https://github.com/prankster-freedom/prankster-freedom-knowledgebase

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

## 3. 参照する既存ナレッジ（knowledgebase）

- `knowledge/technology-map/technology-catalog.md`（車載通信・診断、組込み、実行基盤、言語、セキュリティの区分）
- `knowledge/technology-map/technology-use-cases.md`（車載 3 大ユースケース: つながる車 / 車を動かす制御 / 運転支援とコックピット）
- `knowledge/technology-map/automotive-software-companies.md`（関連企業・基盤 SW・ツール一覧）
- `topics/work-history-2001-2017.md`（システム・SW アーキテクチャ、xILS/HIL 検証の背景）

## 4. 全体フェーズと進捗

| フェーズ | 担当 | 内容 | 状態 | 成果物 |
| :--- | :--- | :--- | :--- | :--- |
| **Phase 0: リポジトリ初期整備** | 開発環境 | `remote-board`（orphan）作成、`main` への Lucivo 共通ルール・スキル一式移植 | **完了** | `main` (`b62e511`), `remote-board:plan.md` |
| **Phase 1: 調査設計・DR プロンプト作成** | 開発環境 | 既存ナレッジ統合に基づく初期スコープ案と、Deep Research 用プロンプト（DR-1 / DR-2 / DR-3）の作成 | **完了** | `remote-board:phase1-scope.md`, `remote-board:deep-research-prompts.md` |
| **Phase 2: 広域サーベイ** | Web 版 Gemini Deep Research | DR-1 / DR-2 / DR-3 を **3 本別々（並列実行可）** に実行 | **次工程（ユーザー実行待ち）** | DR-1 / DR-2 / DR-3 レポート |
| **Phase 3: 結果統合・補完調査・仕様確定** | 開発環境 | DR 結果と既存ナレッジの統合、一次情報の補完確認、新規リポジトリの具体仕様書（MVP〜段階拡張ロードマップ・単体/E2E アーキテクチャ・図解規約）の策定 | 未着手 | 仕様書一式 |
| **Phase 4: 実装開始（MVP）** | 開発環境 | `swe1 → swe2 → swe3 → test` に沿った MVP の設計・実装 | 未着手 | ソースコード・図解・UI |

## 5. Deep Research 実行方針（DR-1 / DR-2 / DR-3）

1 本にまとめると調査密度が薄まるため、**3 本を別々に実行（並列実行可）**する。プロンプト本文は `deep-research-prompts.md` を参照。

- **DR-1**: 車載ネットワークプロトコルの現在・今後と E2E 組み合わせパターン（2026 年時点）
- **DR-2**: Windows + Clang 対応の C/C++ 車載プロトコル OSS 実装・PC 単体仮想ネットワーク代替・プロファイリング基盤
- **DR-3**: AAOS / VHAL・QNX・ハイパーバイザの通信性能影響と PC 1 台での模擬アプローチ

## 6. 次のアクション（Phase 2 → Phase 3）

1. ユーザーが `deep-research-prompts.md` の DR-1 / DR-2 / DR-3 を Web 版 Gemini Deep Research で実行（並列可）。
2. 得られたレポートをチャット共有または `remote-board`（例: `dr-results/`）へ格納。
3. Phase 3 を開始し、結果統合・不足箇所の補完調査・新規リポジトリの具体仕様書策定へ進む。
