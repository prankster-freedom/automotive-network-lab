# Phase 1: 初期スコープ案とアーキテクチャ骨子

最終更新: 2026-12-31 01:08 JST  
目的: `prankster-freedom-knowledgebase` の既存ナレッジを統合し、Phase 2（Deep Research）で検証・具体化すべき範囲と、新規リポジトリ `automotive-network-lab` の仕様骨子を定める。

---

## 1. 既存ナレッジとの対応（車載 3 大ユースケース × 通信プロトコル候補）

`knowledge/technology-map/technology-use-cases.md` の 3 つの車載領域を起点に、調査・検証対象となるプロトコル候補を整理する。

| 車載ユースケース（knowledgebase 準拠） | 主なデータフロー・役割 | 対象プロトコル候補（仮リスト・DR-1 で精査） |
| :--- | :--- | :--- |
| **1. 車を動かす制御**<br>（パワートレイン・電源・BMS・シャシー） | 周期制御信号、低遅延・確定的通信、ECU 計測・適合 | CAN / CAN FD / CAN XL、LIN、FlexRay（縮小・保守視点）、ASAM XCP、TSN（IEEE 802.1AS / Qbv / Qav） |
| **2. 運転支援とコックピット**<br>（ADAS・自動運転・統合コックピット） | サービス指向通信（SOA）、大容量センサー・地図配信、ドメイン/ゾーン間通信 | 車載 Ethernet（10BASE-T1S / 100・1000BASE-T1）、SOME/IP (+ SOME/IP-SD)、DDS、Eclipse Zenoh、Eclipse uProtocol、AVTP (IEEE 1722)、ADASIS v3、AAOS VHAL / Binder / ハイパーバイザ IPC（将来模擬） |
| **3. つながる車**<br>（OTA / FOTA・コネクティッド・診断・セキュリティ） | 故障診断・リプロ、クラウド連携、通信保護 | UDS (ISO 14229)、DoCAN (ISO 15765-2 / ISO-TP)、DoIP (ISO 13400)、ASAM SOVD、MQTT、gRPC、HTTP/3 (QUIC)、SecOC / MACsec / TLS 1.3 + PQC |

---

## 2. 要件 1（プロトコル単体リファレンス環境）の仕様骨子

各プロトコルを「独立したモジュール」として PC 1 台で実行・学習・計測できる標準パッケージとする。

### 2.1 実装・ビルド方針（Windows 初版 → Ubuntu フォーク前提）
- **言語・ツールチェーン**: C / C++（C++20 目安）、**Clang** + **CMake** + **Ninja**。
  - Windows 初版では `clang-cl`（MSVC ABI 互換・vcpkg 親和性高）または MSYS2 `CLANG64` のどちらを標準にするかを **DR-2 の調査結果**で確定する。
- **OS / トランスポート抽象化層（Transport HAL）**:
  - Windows 初版では Linux 専用カーネル機能（`SocketCAN / vcan`、`netns`、`tc netem/taprio`）を使えないため、上位プロトコル実装の下に **Transport 抽象化境界** を設ける。
  - Windows 初版: Loopback / UDP マルチキャスト / ローカル IPC / ソフトウェア仮想バス（CAN バス模擬等）＋ ソフトウェア遅延・ロス注入器。
  - 将来の Ubuntu（WSL2 含む）フォーク: 同じインターフェースの下に `SocketCAN (vcan)`、`netns`、`veth`、`tc netem / taprio / cbs` バックエンドを追加。

### 2.2 4 種の図解とドキュメント規約（Lucivo 連携前提）
各プロトコルのリファレンスディレクトリに、以下 4 種の図を **Mermaid または PlantUML** で必ず揃える（Lucivo でレイアウト整形・ドキュメント化しやすいよう、図ソースの分離や命名規則を Phase 3 で確定）。

| 図の種類 | 主に表現する内容 |
| :--- | :--- |
| **シーケンス図** | 初期化・サービス発見・送受信・再送/タイムアウト・エラーハンドリング・計測ポイントの時系列 |
| **ネットワーク図** | 論理トポロジ、プロトコルスタック（L2〜L7）、ポート/マルチキャスト/仮想バスの接続関係 |
| **配置図** | PC 1 台上のプロセス・スレッド・仮想 NIC/バス・プロファイラ・UI の配置（将来は ECU / Zonal GW / Central Compute との対応も明記） |
| **パッケージ図** | C/C++ モジュール、Transport 抽象化層、外部 OSS ライブラリ、計測ライブラリ間の依存関係 |

### 2.3 性能プロファイリング標準メトリクス
単体・E2E の比較を可能にするため、全プロトコル共通の計測項目・出力形式（JSON / CSV）を定義する。
- **レイテンシ**: 片道遅延 / RTT の `min / p50 / p95 / p99 / p99.9 / max`（マイクロ秒単位、`QueryPerformanceCounter` / `steady_clock`）
- **ジッタ**: 連続フレーム間の遅延変動（標準偏差・IQR・RFC 3550 相当ジッタ）
- **スループット・効率**: メッセージ/秒（msg/s）、有効ペイロード帯域（Mbps）、ヘッダオーバーヘッド率
- **リソース負荷**: プロセス CPU 使用率、RSS メモリ、パケットロス・ドロップ率
- **パケット可視化**: PCAP 出力または Wireshark / `tshark` dissector でのデコード確認手順

---

## 3. 要件 2（E2E 組み合わせ評価環境）の仕様骨子

1 で実装したプロトコル群を **宣言的に組み合わせて** E2E 動作・性能計測できるワークベンチを設計する。

- **トポロジ定義（YAML / JSON）**:
  - ノード（仮想 ECU / センサー / Zonal Gateway / Central Compute / 診断テスター / クラウド模擬）とリンク（使用プロトコル、帯域・遅延・ロス制約）を記述。
- **Gateway / Adapter 抽象化**:
  - 共通の内部信号・イベント表現（例: 車両信号 ID / ペイロード / 生成タイムスタンプ / トレース ID）を定義し、各プロトコル用の Adapter を差し替えることで、`CAN FD → Zonal GW → SOME/IP → Central Compute → DoIP / SOVD / MQTT` のような組み合わせを自由に構成可能にする。
- **E2E プロファイリング**:
  - メッセージにトレース ID と各ホップのタイムスタンプを付与し、**E2E 合計遅延とホップ別内訳（送信処理 / バス遅延 / GW 変換 / 受信処理）**を計測。
- **TypeScript UI（制御・可視化層）**:
  - C/C++ ランタイムとはローカル API（WebSocket / REST / JSON ファイル）で疎結合に連携。
  - トポロジの組み立て・シナリオ実行・レイテンシ分布やホップ別内訳のグラフ表示・構成比較（例: バックボーンを SOME/IP から Zenoh に差し替えたときの差分比較）を担う。

---

## 4. 将来拡張ポイント（OS・ハイパーバイザ性能影響模擬）

初版には実装しないが、Phase 3 のアーキテクチャ設計に「差し込み口（Runtime / Platform Profile Layer）」をあらかじめ設ける。
- **AAOS / VHAL**: Binder IPC、VHAL サービス境界、Android ランタイム/スケジューリングによる遅延・ジッタ
- **QNX**: マイクロカーネル IPC（MsgSend/Receive）、優先度ベーススケジューリングとネットワークスタック（io-sock）の特性
- **ハイパーバイザ**: Type-1 ハイパーバイザの vCPU スケジューリング、virtio-net / 共有メモリ（ivshmem 等）経由のドメイン間通信オーバーヘッド

---

## 5. Deep Research（Phase 2）の分割設計

DR-1・DR-2・DR-3 は **1 本にまとめず、3 本別々に実行する** 方針とする。

- **3 本に分ける理由**:
  1. Web 版 Gemini Deep Research は 1 回の調査あたりの検索クエリ数と出力密度に上限があるため、業界動向（DR-1）・C/C++ Windows+Clang の実務ビルド制約（DR-2）・OS/ハイパーバイザの定量オーバーヘッド（DR-3）を混ぜると、特に実装選定に直結する DR-2 と DR-3 が浅くなる。
  2. それぞれ一次情報源の種類が異なる（DR-1: 標準化団体・OEM/Tier1 動向、DR-2: GitHub/CMake/vcpkg/ベンチマーク、DR-3: 論文・ベンダー技術資料・QNX/AOSP/ハイパーバイザ解説）。
- **実行順序**:
  - **3 本すべて並列実行が可能**（互いに独立して調査でき、待ち時間を最小化できる）。
  - もし順番に実行する場合は **DR-1 → DR-2 → DR-3** の順が最も自然。
- **プロンプト格納先**: `deep-research-prompts.md`（本ブランチ同階層）
