# ソフトウェア要求仕様書（SRS）: automotive-network-lab

版: 初版（`0.1.0` 計画基準）  
参照標準: `ISO/IEC/IEEE 29148`（廃止済みの `IEEE 830` ではない）  
関連設計: [`doc/ADS.md`](ADS.md) / [`web-investigation/phase3-synthesis.md`](../web-investigation/phase3-synthesis.md)

## 1. システム概要・コンセプト・略号定義

### 1.1 目的とコンセプト

`automotive-network-lab` は、現在および今後使われる車載ネットワークプロトコルを対象に、**PC 1 台（初版 Windows 10/11 x64、後続フォークで Ubuntu 24.04+ / WSL2）** 上で以下 2 点を実現する検証・学習ワークベンチである。

1. **プロトコル単体リファレンス環境**: 各プロトコルを独立モジュールとして実行・計測でき、4 種の図解（シーケンス図・ネットワーク図・配置図・パッケージ図）によって動作と依存関係を俯瞰できる。
2. **E2E 組み合わせ評価環境**: 単体プロトコル群を宣言的なトポロジ定義で自由に組み合わせ、車載 3 大ユースケースに沿った E2E 動作確認・6 境界性能プロファイリング・構成間比較（および将来の OS・ハイパーバイザ性能影響模擬）を行える。

システム設計の根底には、商用車載ツール（CANoe、dSPACE、ETAS、商用 RTOS / ハイパーバイザ）を代替せず **Pre-SIL 方式設計の仮説検証・ホワイトボックス理解・中立横並び比較** を補完する方針と、「重大な性能劣化は異なる時間粒度や安全度が接するドメイン境界に集中する」という工学的視点を置く。

### 1.2 feature 略号一覧

| 略号   | 対象 feature                             | 個別要求仕様書                                                                                 |
| :----- | :--------------------------------------- | :--------------------------------------------------------------------------------------------- |
| `REF`  | プロトコル単体リファレンス・4 種図解     | [`doc/SRS/features/protocol-reference.md`](SRS/features/protocol-reference.md)                 |
| `HAL`  | 仮想トランスポート・障害注入・キャプチャ | [`doc/SRS/features/virtual-transport.md`](SRS/features/virtual-transport.md)                   |
| `E2E`  | E2E 組み合わせワークベンチ・標準シナリオ | [`doc/SRS/features/e2e-workbench.md`](SRS/features/e2e-workbench.md)                           |
| `PROF` | 性能プロファイリング・可観測性・データ出力 | [`doc/SRS/features/profiling-observability.md`](SRS/features/profiling-observability.md)     |
| `PLAT` | OS・ハイパーバイザ性能影響模擬（拡張フック） | [`doc/SRS/features/platform-simulation-and-ui.md`](SRS/features/platform-simulation-and-ui.md) |
| `UI`   | テスト制御・可視化 UI（TypeScript）      | [`doc/SRS/features/platform-simulation-and-ui.md`](SRS/features/platform-simulation-and-ui.md) |

## 2. アクター定義

| アクター名                   | エイリアス | 役割 |
| :--------------------------- | :--------- | :--- |
| 車載 NW 設計・評価エンジニア | `Engineer` | 単体プロトコル実行、E2E トポロジ・障害・Platform Profile 設定、比較計測、図解・トレース解析を行う主利用者 |
| CI 自動検証ランナー          | `CIRunner` | ヘッドレス CLI でシード固定の標準ベンチマークと回帰テストを実行し、構造化結果・判定を取得する |
| 外部解析・文書ツール群       | `ExtTools` | Lucivo（Markdown・4 種図解描画）、Wireshark / `tshark`（`.pcapng` 解析）、Perfetto UI（`.pftrace` 解析）、任意の外部ブローカー・障害注入ツール |

## 3. システム全体のユースケース図

```plantuml
@startuml
left to right direction

actor "車載NW設計・評価エンジニア" as Engineer
actor "CI自動検証ランナー" as CIRunner
actor "外部解析・文書ツール群" as ExtTools

rectangle "automotive-network-lab" {
  usecase "UC-01 単体プロトコルを実行・設定する" as UC1
  usecase "UC-02 4種図解を閲覧・配置調整する" as UC2
  usecase "UC-03 E2Eトポロジを定義・実行する" as UC3
  usecase "UC-04 障害条件・Platform Profileを注入する" as UC4
  usecase "UC-05 6境界性能を計測・比較する" as UC5
  usecase "UC-06 計測アーティファクトを解析する" as UC6
  usecase "UC-07 ヘッドレス回帰ベンチマークを実行する" as UC7
}

Engineer --> UC1
Engineer --> UC2
Engineer --> UC3
Engineer --> UC4
Engineer --> UC5
Engineer --> UC6

CIRunner --> UC7
UC7 --> UC4
UC7 --> UC5

UC2 --> ExtTools
UC6 --> ExtTools
@enduml
```

## 4. 全体の機能のつながりを表すシーケンス図

外部アクターとシステム（`automotive-network-lab`）の間のやり取りのみを示す。

```plantuml
@startuml
actor "車載NW設計・評価エンジニア" as Engineer
participant "automotive-network-lab" as System
actor "CI自動検証ランナー" as CIRunner
actor "外部解析・文書ツール群" as ExtTools

Engineer -> System : 単体プロトコルまたはE2Eトポロジとパラメータを指定する
System --> Engineer : 設定検証結果と起動準備完了を返す

opt 障害条件またはPlatform Profileを適用する
  Engineer -> System : 遅延・ロス条件、シード、模擬プロファイルを有効化する
  System --> Engineer : 適用条件と計測環境自己診断結果を返す
end

Engineer -> System : 実行開始を指示する
loop 計測期間中
  System --> Engineer : リアルタイム遅延分位点・ホップ内訳・負荷指標を通知する
end
System --> Engineer : 実行完了とサマリJSON/CSV・トレース保存先を返す

opt 構成差し替え比較またはアブレーション評価を行う
  Engineer -> System : 別構成またはステージON/OFF条件で再実行を指示する
  System --> Engineer : ベースラインとの差分比較結果を返す
end

Engineer -> ExtTools : 4種図解Markdown・pcapng・pftraceを開く
ExtTools --> Engineer : レイアウト済み図解・パケット・相関タイムラインを表示する

CIRunner -> System : シード固定でヘッドレス回帰実行を起動する
System --> CIRunner : 終了コードとJSON/CSV・Artifact出力一式を返す
@enduml
```

## 5. 全体機能要求（FR）一覧

| ID       | 機能名                         | 概要                                                                                    | 優先度    | 詳細仕様                                              |
| :------- | :----------------------------- | :-------------------------------------------------------------------------------------- | :-------- | :---------------------------------------------------- |
| `FR-001` | プロトコル単体リファレンス実行 | Tier 1〜3 の各プロトコルを独立モジュールとして PC 1 台上で起動・送受信・検証できる      | Tier 1〜3 | [REF](SRS/features/protocol-reference.md)             |
| `FR-002` | 正常系・異常系シナリオ切替     | 各プロトコルで正常系に加えタイムアウト・再送・認証失敗等の異常系を実行できる            | Tier 1〜3 | [REF](SRS/features/protocol-reference.md)             |
| `FR-003` | 通信パラメータの外部設定       | 周期・ペイロード長・ボーレート・QoS・TP 有効/無効等をコード改修なしで変更できる         | Tier 1    | [REF](SRS/features/protocol-reference.md)             |
| `FR-004` | 4 種図解とサイドカー JSON 整備 | 各単体・E2E 解説にシーケンス・ネットワーク・配置・パッケージ図と Lucivo レイアウト JSON を揃える | Tier 1 | [REF](SRS/features/protocol-reference.md)       |
| `FR-005` | 縮小規格・対象外境界の明示     | 縮小規格を新規実装対象から除外し、必要時は背景トラフィックモデルとしてのみ扱う          | Tier 1    | [REF](SRS/features/protocol-reference.md)             |
| `FR-006` | 仮想 CAN / FD / XL バス        | 小 CAN ID 優先度キューとボーレート基準の理論バス占有時間シリアライズを備える仮想バス    | Tier 1    | [HAL](SRS/features/virtual-transport.md)              |
| `FR-007` | 仮想 IP 分離とソケット輸送     | マルチループバック IP 分離と UDP ユニキャスト/マルチキャスト・TCP を提供する            | Tier 1    | [HAL](SRS/features/virtual-transport.md)              |
| `FR-008` | 決定論的障害注入               | シード固定の遅延・ジッタ・ロス・帯域制限を注入でき、ソケット隠蔽 OSS 向けに任意外部連携を持つ | Tier 1 | [HAL](SRS/features/virtual-transport.md)           |
| `FR-009` | 移植可能バックエンドと `.pcapng` | 将来 Ubuntu カーネル機能へ差替可能な境界を持ち、`.pcapng` を直接出力できる            | Tier 1（Ubuntu は Tier 4） | [HAL](SRS/features/virtual-transport.md) |
| `FR-010` | 宣言的 E2E トポロジ定義        | ノード・リンク・プロトコル・制約を YAML / JSON で宣言的に定義・検証できる               | Tier 1    | [E2E](SRS/features/e2e-workbench.md)                  |
| `FR-011` | 共通信号エンベロープと GW 変換 | VSS 互換の共通信号表現と Adapter 経由で異種プロトコルを自由に中継変換できる             | Tier 1    | [E2E](SRS/features/e2e-workbench.md)                  |
| `FR-012` | 標準ベンチマークシナリオ 6 本  | 車載 3 大ユースケースに対応する `A-1`, `A-2`, `B-1`, `B-2`, `C-1`, `C-2` を提供する     | Tier 1〜3 | [E2E](SRS/features/e2e-workbench.md)                  |
| `FR-013` | 構成差し替え差分比較           | プロトコルや暗号方式等を差し替えた複数ランのメトリクス差分を比較表示できる              | Tier 2    | [E2E](SRS/features/e2e-workbench.md)                  |
| `FR-014` | 6 境界タイムスタンプ計測       | 送信〜アプリ到達までの 6 境界（`T0`〜`T5`）を記録しホップ別内訳を分解できる             | Tier 1    | [PROF](SRS/features/profiling-observability.md)       |
| `FR-015` | 共通性能メトリクス出力         | レイテンシ分位点・ジッタ・スループット・ヘッダ効率・CPU/メモリ・ロス率を JSON / CSV 出力する | Tier 1 | [PROF](SRS/features/profiling-observability.md)     |
| `FR-016` | 相関トレース・パケット連携     | Perfetto `.pftrace` と Wireshark `.pcapng`（SecOC 補助 Lua 手順含む）を出力・紐付けする | Tier 1    | [PROF](SRS/features/profiling-observability.md)       |
| `FR-017` | 計測環境・タイマー自己診断     | 起動時にクロック周波数・呼び出しコスト・OS タイマー分解能制限を診断して記録する         | Tier 1    | [PROF](SRS/features/profiling-observability.md)       |
| `FR-018` | Platform Profile 性能影響模擬  | AAOS/VHAL・QNX `io-sock`/Alloy Kore・Type-1 HV VirtIO の遅延・バッチ・停止窓を注入できる | Tier 1（骨格）→ Tier 3（全種） | [PLAT/UI](SRS/features/platform-simulation-and-ui.md) |
| `FR-019` | アブレーション評価と CDF 較正  | 模擬ステージを個別に ON/OFF 切替でき、将来の実測 `EmpiricalCDF` を取り込める            | Tier 3（較正は Tier 4） | [PLAT/UI](SRS/features/platform-simulation-and-ui.md) |
| `FR-020` | TypeScript 制御・可視化 UI     | 実行制御・リアルタイム分位点/ホップ内訳表示・構成比較・トレース誘導を提供する           | Tier 1（MVP）→ Tier 3 | [PLAT/UI](SRS/features/platform-simulation-and-ui.md) |
| `FR-021` | ヘッドレス CLI と CI 回帰対応  | UI を起動せず CLI から全シナリオを実行し、終了コードと構造化 Artifact を出力できる      | Tier 1    | [PLAT/UI](SRS/features/platform-simulation-and-ui.md) |

## 6. 全体非機能要求（NFR）一覧

| ID        | 区分             | 要求内容                                                                                                                             | 検証基準                               |
| :-------- | :--------------- | :----------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------- |
| `NFR-001` | 動作環境・移植性 | 初版は Windows 10/11 (x64) 単一 PC で特権ドライバ不要の標準パスが完結動作し、OS 固有処理を分離して Ubuntu 24.04+（WSL2 含む）へ移植可能とする | 管理者権限なしでの標準シナリオ実行成功、OS API 依存の隔離 |
| `NFR-002` | ビルド再現性     | `clang-cl`（MSVC ABI）＋ CMake 3.30+ ＋ Ninja ＋ vcpkg マニフェスト（`x64-windows`）と `Node.js 26 LTS` でクリーンビルドを再現できる | クリーンツリーからのビルド・テスト成功 |
| `NFR-003` | 計測精度・非干渉 | 観測分解能 1 µs 未満を基本とし、Hot Path 上での動的メモリ確保・UI JSON 生成・ソケット配信を排し、Windows 11 遮蔽時タイマースロットリングを回避する | ヘッドレス分離、Lock-Free 記録、起動診断ログ出力 |
| `NFR-004` | 決定論的再現性   | 乱数シード固定と仮想クロック併用により、同一構成の再実行で模擬遅延分布・順序が再現され、ヘッドレス CI で安定通過する                 | 同一シード再実行時の出力一致（許容誤差範囲内） |
| `NFR-005` | 図解・文書互換性 | 4 種図解を Mermaid / PlantUML で記述し、Lucivo 全提供形態で描画警告・構文エラー 0 件かつ外部サイドカー JSON で手動配置を保持できる   | Lucivo 描画確認、相対リンク切れ 0 件   |
| `NFR-006` | 解析互換性       | 出力アーティファクトを標準形式（JSON Schema、CSV、`.pcapng`、Perfetto `.pftrace`）に準拠させ、外部ツールで直接開ける                 | `tshark` / Perfetto / スキーマ検証通過 |
| `NFR-007` | ライセンス清浄性 | GPL / LGPL 系外部ツールをリポジトリに同梱せず、`LICENSE` 不在の外部リポジトリからコードを流用しない                                  | 依存ライセンス台帳・同梱監査通過       |
| `NFR-008` | テスタビリティ   | 純粋ロジックを外部 I/O・実時間タイマー・UI・乱数から分離し、L0（静的）→ L1（単体）→ L2（結合）→ L3（E2E）の段階ゲートで検証可能にする | E2E 依存なしの下位テストスイート実行成功 |
| `NFR-009` | 暗号・PQC 拡張性 | `OpenSSL 3.5 LTS` により古典暗号（AES-128-CMAC / P-256）とハイブリッド PQC（`X25519MLKEM768` / `ML-DSA-44`）を切替評価できる         | `C-1` での暗号方式切替・比較実行成功   |
| `NFR-010` | 拡張容易性       | ビルド・テスト・CI 定義に個別プロトコル名の例外分岐を持ち込まず、宣言的レジストリで新規プロトコルを追加できる                        | 新規プロトコル追加時の既存パイプライン無改修 |

## 7. 対象プロトコル優先度と段階拡張ロードマップ

| 段階                               | 対象範囲 |
| :--------------------------------- | :------- |
| **Tier 1（Phase 4: MVP）**         | `CAN / CAN FD / CAN XL` 仮想バス、`DoCAN / UDS`、`DoIP`、`SOME/IP + SD + TP`、`AVTP / IEEE 1722-2025 ACF`、Transport HAL、6 境界プロファイラ、Platform Profile 骨格、TypeScript UI MVP |
| **Tier 2（Phase 5）**              | `DDS`（Fast DDS / 任意 Cyclone DDS）、`Eclipse Zenoh`、`ASAM SOVD` + `SOVD2UDS`、`ASAM XCP on Ethernet`、標準シナリオ `A-1`（SecOC 前段）・`A-2`・`B-1` |
| **Tier 3（Phase 6）**              | `SecOC`（+ `CANsec` 模擬）、`TLS 1.3 + PQC`、`HTTP/3 (QUIC)`、`gRPC` + `COVESA VSS` + `MQTT 5.0`、`uProtocol` 封入層、`LIN` / `10BASE-T1S PLCA` / `TSN` 論理スロット近似、Platform Profile 全プリセット・`B-2` / `C-1` / `C-2` |
| **Tier 4（Phase 7: Ubuntu 移植）** | `SocketCAN (vcan)`、`can-isotp`、`AF_VSOCK`、`netns + veth + tc netem/taprio/cbs`、`iceoryx2` SHM、KVM + Cuttlefish / QEMU 実測による `EmpiricalCDF` 較正 |
| **新規実装対象外（縮小枠）**       | `FlexRay`、`MOST`、`ADASIS v2`、`ROS 1`、`P802.3dh (POF)`、高速 SerDes 物理波形（必要時のみ帯域・周期源としてモデル化） |
