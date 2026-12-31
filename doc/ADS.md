# アーキテクチャ設計仕様書（ADS）: automotive-network-lab

版: 初版（`0.1.0` 計画基準）  
対応要求仕様: [`doc/SRS.md`](SRS.md) / 技術調査根拠: [`web-investigation/phase3-synthesis.md`](../web-investigation/phase3-synthesis.md)  
開発スタイル・構成基準: `swe2` スキル / `ISO/IEC/IEEE 29119`（テスト境界設計）

## 設計要素 ID の略号一覧

| 略号    | 対象領域                                             |
| :------ | :--------------------------------------------------- |
| `CORE`  | 全体アーキテクチャ原則・ディレクトリ構成・レジストリ |
| `HAL`   | 仮想トランスポート抽象化層・障害注入                 |
| `PLAT`  | Platform Profile 拡張フック・デュアルクロック        |
| `PROF`  | 3 ステージ非干渉プロファイリング・トレース出力       |
| `E2E`   | 共通信号エンベロープ・Gateway / Adapter 層           |
| `UI`    | TypeScript UI・ローカル API 境界                     |
| `PROTO` | プロトコル別実装方式（OSS / 自前最小実装）           |
| `BUILD` | Windows `clang-cl` / CMake / vcpkg ビルド設計        |
| `DEPS`  | 主要依存関係の版方針・リリースポリシー               |
| `TEST`  | テスタビリティ・L0〜L4 テストレベル境界              |
| `MAP`   | ファイル・モジュール・テスト依存関係と責務概要       |

## 1. アーキテクチャ方針・設計原則・HW 模擬境界

- **`ARC-CORE-001`（ドメイン境界重視と単方向依存）** [対応: `NFR-008`, `NFR-010`, `FR-011`]
  - 車載システムの重大な性能劣化や不整合は、単一コンポーネント内部ではなく **異なる時間粒度・安全度・プロトコルが接する境界（ZCU、HV VirtIO、VHAL/IPC、SOVD2UDS、TCU 暗号終端）** に集中する。
  - したがって依存方向を `scenarios / cli / control_server → gateway / e2e → protocols → platform_profile → transport → core` および `hot_path_ring → aggregator → ws / trace_exporter` の単方向に厳格化し、Windows 初版から将来 Ubuntu 版への差分を下部アダプタ層に局所化する。
- **`ARC-CORE-002`（ホットパス非干渉と責務分離）** [対応: `NFR-003`, `FR-014`, `FR-020`]
  - 送受信 Hot Path 上での動的メモリ確保、JSON シリアライズ、UI WebSocket 送信、UI ウィンドウ保持をすべて禁止する。計測エンジンはヘッドレス独立プロセスとして動作させ、ブラウザ UI 遮蔽時の Windows 11 タイマースロットリング（15.6 ms 退行）から隔離する。
- **`ARC-CORE-003`（HW 依存領域の割り切りとソフトウェア模擬境界）** [対応: `FR-005`, `FR-006`, `NFR-001`]

| 技術領域                       | PC 1 台では再現不可能な物理領域（対象外） | 本設計で実装・評価する論理境界 |
| :----------------------------- | :---------------------------------------- | :----------------------------- |
| TSN（`802.1AS` / `Qbv` / `Qbu` / `Qav`） | NIC HW PTP タイムスタンプ、サブ µs HW 時間ゲート開閉、L2 フレーム Preemption、カーネルジッタ排除 | `Open1722` の AVTP（TSCF / NTSCF, ACF-CAN / XL）処理時間計測、優先度別トークンバケット（CBS 相当）＋論理スロットでの優先帯域保護検証 |
| `10BASE-T1S`（`802.3cg` / `802.3da` PLCA） | 物理バス上の PHY `BEACON` 送出・Transmit Opportunity ビットクロック調停 | 共有帯域 10 Mbps 上限＋ノード ID 順ラウンドロビン送信スロットの数理遅延モデル近似 |
| `CAN / CAN FD / CAN XL` 物理層 | ワイヤード AND の 1 ビット非破壊調停、データ依存スタッフビット、BRS 物理切替、エラーフレーム / Bus-Off | 同一送信窓内の **小 CAN ID 優先度キュー** ＋ 設定ボーレート・フレーム長からの **理論バス占有時間シリアライザ** |

## 2. システム全体構成と責務単位の配置

### 2.1 パッケージ構成と単方向依存図（`ARC-CORE-004`）

[対応: `NFR-005`, `NFR-008`, `NFR-010`]

```plantuml
@startuml
package "anl-ui (TypeScript / Vite)" as UIPkg {
  component "Control & Diff Views" as UIViews
  component "WS/REST Client" as UIClient
}

package "anl-engine (C++20 / Headless)" as EnginePkg {
  package "Control & Scenario Layer" as CtrlPkg {
    component "CLI Runner" as CLI
    component "Control Server (REST/WS)" as CtrlSrv
    component "Scenario Loader" as ScenLoader
  }

  package "E2E & Gateway Layer" as E2EPkg {
    component "Gateway / Router" as GW
    interface "IProtocolAdapter" as IProto
    component "ProtocolAdapterRegistry" as Reg
  }

  package "Protocols Layer" as ProtoPkg {
    component "CAN/FD/XL・ISO-TP/UDS・DoIP" as Tier1Proto
    component "SOME/IP (vsomeip)・Open1722" as EthProto
    component "DDS・Zenoh・SOVD・XCP (Tier 2)" as Tier2Proto
    component "SecOC/PQC・QUIC・gRPC・MQTT (Tier 3)" as Tier3Proto
  }

  package "Platform Profile Layer" as PlatPkg {
    interface "IPlatformImpairmentStage" as IStage
    interface "IClockStrategy" as IClock
    component "Stage Pipeline & Profiles" as StagePipe
  }

  package "Transport HAL Layer" as HalPkg {
    interface "ITransportEndpoint" as ITrans
    interface "ICanTransport" as ICan
    component "Virtual CAN Broker" as VCan
    component "IP/UDP/TCP + Fault Queue" as IpTrans
  }

  package "Observability Layer" as ProfPkg {
    component "Lock-Free Ring Buffer" as Ring
    component "Aggregator (HdrHistogram_c)" as Agg
    component "Exporters (JSON/CSV/pcapng/pftrace)" as Exp
  }
}

UIViews --> UIClient
UIClient --> CtrlSrv : "REST / WebSocket JSON"
CLI --> ScenLoader
CtrlSrv --> ScenLoader
ScenLoader --> GW
GW --> Reg
Reg --> IProto
Tier1Proto ..|> IProto
EthProto ..|> IProto
Tier2Proto ..|> IProto
Tier3Proto ..|> IProto
ProtoPkg --> IStage
ProtoPkg --> IClock
StagePipe ..|> IStage
ProtoPkg --> ITrans
ProtoPkg --> ICan
VCan ..|> ICan
IpTrans ..|> ITrans
ProtoPkg --> Ring
HalPkg --> Ring
PlatPkg --> Ring
Ring --> Agg
Agg --> CtrlSrv
Agg --> Exp
@enduml
```

### 2.2 PC 1 台上の配置図（Windows 初版）（`ARC-CORE-005`）

[対応: `NFR-001`, `NFR-003`, `FR-020`, `FR-021`]

```mermaid
flowchart TB
  subgraph pc["Windows 10/11 (x64) Single PC"]
    subgraph uiProc["Browser / Vite Dev or Static UI (anl-ui)"]
      uiApp["TypeScript UI<br/>トポロジ制御 / 分位点グラフ / 差分比較"]
    end

    subgraph engProc["Headless Process: anl-engine.exe (Windowless)"]
      hotTx["Hot Path TX/RX スレッド群<br/>timeBeginPeriod(1) + PowerThrottling解除"]
      vcan["Virtual CAN Broker スレッド<br/>ID優先度キュー + 占有時間制御"]
      ring["固定長 Lock-Free Ring Buffer"]
      agg["Aggregator 低優先度スレッド<br/>100-250 ms周期 / HdrHistogram_c"]
      srv["Control・WS スレッド<br/>IXWebSocket + cpp-httplib + glaze"]
    end

    subgraph optProc["Optional External Tools (リポジトリ非同梱)"]
      mosq["mosquitto.exe (Tier 3 ローカルブローカー)"]
      windiv["WinDivert / Clumsy (任意OS層障害注入)"]
    end

    subgraph outDir["Run Artifacts (work/runs/<run-id>/)"]
      sumJson["summary.json / metrics.csv"]
      pcap["capture.pcapng"]
      pftrace["trace.pftrace"]
    end
  end

  uiApp <-->|"REST / WS (127.0.0.1)"| srv
  hotTx <-->|"InMemory / UDP / TCP (127.0.0.10+)"| vcan
  hotTx --> ring
  vcan --> ring
  ring --> agg
  agg --> srv
  agg --> sumJson
  vcan --> pcap
  agg --> pftrace
  hotTx -.->|"Tier 3 MQTT"| mosq
  hotTx -.->|"任意 OSS 向け"| windiv
```

### 2.3 責務単位のディレクトリ配置とレジストリ規約

- `engine/core/`（エンベロープ・Arena・時計・診断・ログ）、`engine/transport/`（HAL・仮想 CAN・IP・`.pcapng`）、`engine/platform/`（`IPlatformImpairmentStage`・プリセット・乱数・状態機械）、`engine/profiling/`（Ring Buffer・`HdrHistogram_c`・`Perfetto C SDK`・JSON/CSV）、`engine/gateway/`（ルーター・`ProtocolAdapterRegistry`）、`engine/adapters/<id>/`（各プロトコル実装）、`engine/control/`（REST/WS・CLI・シナリオ読込）。
- `protocols/<id>/`（単体 `README.md`・4 種図解・`<文書名>.lucivo-layout.json`・設定例 YAML）。
- `scenarios/`（`topologies/`, `profiles/`, `benchmarks/`）。
- `ui/`（Node.js 26 LTS + TypeScript + Vite）。
- `tests/`（`unit/` L1、`integration/` L2、`e2e/` L3）。
- `tools/`（JSON Schema、SecOC 補助 Lua 手順、CI 補助スクリプト）。
- **例外分岐の禁止**: ビルド（CMake）・テスト登録・CI 定義では個別プロトコル名での分岐を書かず、`ProtocolAdapterRegistry` およびディレクトリ走査（または宣言的リスト）によって追加・無効化（`ANL_ENABLE_<OPT>`）を統一する。

## 3. コア C++20 抽象化インターフェースとデータフロー

### 3.1 Transport HAL（`ARC-HAL-001`〜`ARC-HAL-004`）

- **`ARC-HAL-001`（`ITransportEndpoint` とゼロコピー参照）** [対応: `FR-007`, `FR-009`, `NFR-003`]
  - 送受信バッファは事前確保した Arena 上の `std::span<const std::byte>`（および Scatter-Gather IOV 配列 `std::span<const IoVec>`）として渡し、Hot Path のヒープ確保をゼロに保つ。
- **`ARC-HAL-002`（`ICanTransport` と `CanFrame`）** [対応: `FR-006`, `FR-009`]
  - Classic（8 B）・FD（64 B + `brs` / `esi`）・XL（最大 2,048 B + `sdt` / `vcid` / `sec`）を単一構造体 `CanFrame` で表現する。
  - 仮想 CAN ブローカーは同一送信窓内のフレームを **CAN ID 昇順優先キュー** で調停し、`frame_bits / nominal_or_data_bitrate` の理論バス占有時間で送信完了時刻を前進させる。送受信フレームは `LINKTYPE_CAN_SOCKETCAN` 形式で `.pcapng` へ直接書き出す。
- **`ARC-HAL-003`（IP Transport と障害注入キュー）** [対応: `FR-007`, `FR-008`]
  - 仮想 ECU の IP 分離はマルチループバック（`127.0.0.10`, `127.0.0.20`, ...）＋ポート番号で実現する。
  - アプリ層障害注入キューはシード固定（`std::mt19937_64` の独立インスタンスをリンク単位で保持）とし、固定遅延・分布ジッタ・パケットロス・帯域トークンバケットを非特権で適用する。ソケット隠蔽型 OSS（`vsomeip`, `Fast DDS`, `Zenoh`, `gRPC`）へ OS 層障害を課す場合のみ、外部 `WinDivert` / `Clumsy` を任意連携する。
- **`ARC-HAL-004`（Ubuntu 移植バックエンド境界）** [対応: `FR-009`, `NFR-001`]
  - OS 固有 API は `engine/transport/win/`（初版）と `engine/transport/linux/`（Tier 4 追加予定: `SocketCAN vcan`、`can-isotp`、`AF_VSOCK`、`netns + veth + tc netem/taprio/cbs`）に隔離し、上位プロトコル層には一切公開しない。

### 3.2 Platform Profile 拡張フック＆デュアルクロック（`ARC-PLAT-001`〜`ARC-PLAT-004`）

- **`ARC-PLAT-001`（6 境界タイムスタンプ `TraceTimestamps`）** [対応: `FR-014`, `FR-018`]
  - 各パケットは動的確保なしのメタデータ構造体 `TraceTimestamps` を保持する：`trace_id`, `msg_seq_id`, `signal_id`, `payload_bytes`, `is_value_changed`, `t0_proto_tx_ns`, `t1_bus_rx_ns`, `t2_hal_ingress_ns`, `t3_ipc_ready_ns`, `t4_ipc_delivered_ns`, `t5_app_callback_ns`, `sim_accumulated_delay_ns`。
- **`ARC-PLAT-002`（対称アタッチ可能な 4 段直列 `IPlatformImpairmentStage`）** [対応: `FR-018`, `FR-019`]
  - `ProcessStage(pkt, now_ns, out_ready)`（1→0 間引き、1→M チャンク分割、遅延付与に対応）と `FlushDueBatches(now_ns, out_ready)`（N→1 バッチ放出に対応）を共通契約とする。
  - **送信前（Egress OS/IPC）・GW 中継内部・受信後（Ingress）の 3 箇所に対称アタッチ可能**とし、「QNX ホスト GW → `HypervisorVirtioStage` → AAOS VHAL ゲスト」のような複合構成を設定ファイルのみで直列合成する。

| ステージ | 対象境界  | 主な制御パラメータ（JSON / YAML スキーマ）                       | 代表的な再現挙動 |
| :------- | :-------- | :--------------------------------------------------------------- | :--------------- |
| Stage A  | `T1 → T2` | `ingress_base_us`, `rx_batch_budget_pkts`, `rx_batch_timeout_us` | VirtIO Exit / QNX IST / `io-sock` `iflib` 受信バッチ（既定 16） |
| Stage B  | `T2 → T3` | `min_interval_us`, `enable_vur_filter`, `event_batch_window_us`  | VHAL `SENSOR_RATE`（1〜100 Hz = 10〜1,000 ms）・VUR 値不変間引き |
| Stage C  | `T3 → T4` | `ipc_hops`, `ipc_base_per_hop_us`, `copy_gbps`, `shm_threshold_bytes`, `max_chunk_payload_bytes`, `shm_setup_overhead_us` | Binder 4,096 B 共有メモリ切替、Linux RPMsg 496 B チャンク分割（1→M）、`MsgSend` 同期コピー |
| Stage D  | `T4 → T5` | `jitter_dist_type`（`ShiftedLogNormal` / `Gamma` / `Pareto` / `EmpiricalCDF`）, `jitter_median_us`, `jitter_sigma`, `empirical_cdf_points`, `stw_pause_interval_ms`, `stw_pause_duration_ms`, `contended_window_prob`, `contended_window_dur_ms`, `contended_latency_mult`, `cold_start_penalty_ms`, `max_queue_depth`, `overflow_policy`（`block` \| `drop_tail` \| `drop_oldest`） | スケジューラ起床ゆらぎ、2 状態マルコフ競合窓（並行 GC / vCPU 待ち）、STW 停止、HoL 玉突き滞留（`T_out = max(T_arr + d, T_prev_done + d_svc)`）、キュー飽和（QNX `io-sock` 700/1,000 スレッド枯渇・`virtio-can` 128 in-flight 上限） |

- **`ARC-PLAT-003`（初期 Platform Profile 7 プリセットと根拠レンジ）** [対応: `FR-018`, `FR-019`]

| プリセット名              | 根拠区分・想定レンジ（初期値目安、Tier 4 実測で較正）                                   |
| :------------------------ | :-------------------------------------------------------------------------------------- |
| `NativeBaseline`          | 全ステージ無効（遅延 0、プロトコル単体比較の基準線）                                    |
| `Qnx8IoSockRt`            | IST 10〜20 µs、RT `MsgSend` p50 約 12 µs / p99 約 31 µs（飽和時参考）、`rx_budget=16`、`max_queue_depth=700`（`block`） |
| `Qnx8AlloyKoreIntegrated` | `io-sock` 統合＋ロックフリー SHM キュー（`hal-05513964` ベストケース片道 55 µs を下限基準に分布付与） |
| `AaosVhalCarService`      | 2 ホップ Binder（各 RTT 31〜68 µs / p99 88〜148 µs）、`shm_threshold=4096 B`、VHAL レート制限・VUR、STW GC 1.2〜2.1 ms（並行競合窓は JVM 論文参考レンジとして明示ラベル付きで任意有効化） |
| `AaosSdvSomeIpVsock`      | `ISdvGateway` 推定数百 µs〜数 ms ＋ `vhost-vsock`（RTT 約 120〜222 µs）                 |
| `HypervisorVirtioNet`     | `virtio-net` + Bridge（RTT 28〜45 µs〜110 µs 級）＋非 RT vCPU プリエンプション窓（165 µs〜4 ms） |
| `HypervisorVirtioCan`     | `virtio-can` 3 queue（`max_queue_depth=128`）＋推定片道 +15〜80 µs ＋ホスト vCPU ジッタ |

- **`ARC-PLAT-004`（デュアルクロック戦略 `IClockStrategy`）** [対応: `FR-017`, `NFR-003`, `NFR-004`]
  1. `kVirtualAttributionOnly`（既定・高速比較用）: スレッドをスリープさせず論理時刻のみで HoL 待ち行列・バッチ窓・マルコフ窓を進行させ、Windows 上でもホスト OS ジッタゼロで大量スイープを高速実行する。
  2. `kRealTimeHybridSpin`（実時間閉ループ・タイムアウト検証用）: 全計測プロセスで `timeBeginPeriod(1)` と `SetProcessInformation(PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION, StateMask=0)`（Win11 SDK `10.0.22000.0+`）を適用し、1 ms 超を `CreateWaitableTimerExW(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)` で待機、端数 µs のみ `std::chrono::steady_clock`（QPC）＋ `_mm_pause()` スピンで制御する。起動時に QPC 周波数・呼び出しコスト（TSC か HPET/ACPI か）を自己診断する。

### 3.3 プロファイリング 3 ステージ非干渉パイプライン（`ARC-PROF-001`〜`ARC-PROF-003`）

- **`ARC-PROF-001`（Stage 1: Hot Path 記録）** [対応: `FR-014`, `NFR-003`]
  - `TraceTimestamps` イベントを SPSC / MPMC 固定長 Lock-Free Ring Buffer へ値コピー書き込みし、即座に通信処理へ復帰する。
- **`ARC-PROF-002`（Stage 2: Aggregator 集計）** [対応: `FR-015`, `FR-017`]
  - 低優先度スレッドが 100〜250 ms 周期でバッファを排出し、全体および区間別（`T1-T0`, `T2-T1`, `T3-T2`, `T4-T3`, `T5-T4`）の `HdrHistogram_c`（事前確保固定メモリ・O(1) 更新）から `min / p50 / p95 / p99 / p99.9 / max` を算出する。あわせて標準偏差・IQR・RFC 3550 相当ジッタ、`msg/s`、有効ペイロード `Mbps`、ヘッダオーバーヘッド率、プロセス CPU%、Working Set / RSS、ロス率を集計する。
- **`ARC-PROF-003`（Stage 3: 配信・標準形式出力）** [対応: `FR-015`, `FR-016`, `NFR-006`]
  - `IXWebSocket`＋`glaze` で TypeScript UI へ 100〜250 ms 周期の統計スナップショット JSON を Push 配信する。ラン終了時に `summary.json`・`metrics.csv`・`Perfetto C SDK`（`perfetto_c.h`、`PERFETTO_TE` / `correlation_id` による `.pftrace`）・`capture.pcapng` を `work/runs/<run-id>/` へ保存する。`Tracy`（`on-demand`）と ETW は深掘り調査時のオプトインとする。

### 3.4 E2E Gateway / Adapter と TypeScript UI 連携境界（`ARC-E2E-001`〜`002`, `ARC-UI-001`〜`002`）

- **`ARC-E2E-001`（`SignalEnvelope` と `IProtocolAdapter`）** [対応: `FR-010`, `FR-011`, `FR-012`]
  - `SignalEnvelope`: `vss_path_hash` / `vss_path`（COVESA VSS 互換）、`trace_id`、`TraceTimestamps`、`payload`（`std::span<const std::byte>`）、`qos_class`。
  - `IProtocolAdapter`: `Configure(node_cfg)`, `Start()`, `Stop()`, `Publish(envelope)`, `SetOnReceive(callback)`, `GetCapabilities()`。
- **`ARC-E2E-002`（差分比較・アブレーション）** [対応: `FR-013`, `FR-019`]
  - 同一シナリオ ID・同一シードの複数 `summary.json` を突合し、区間別 `p50`/`p95`/`p99`/`max`・スループット・ヘッダ効率の差分（絶対値・変化率）を算出する純粋比較ロジックを持つ。
- **`ARC-UI-001`（REST / WebSocket API 契約）** [対応: `FR-020`, `FR-021`]

| エンドポイント                 | メソッド / 種別 | 責務・主要 JSON フィールド                               |
| :----------------------------- | :-------------- | :------------------------------------------------------- |
| `/api/v1/runs`                 | `POST`          | トポロジ・Platform Profile・シード・Clock 戦略を指定して実行開始（`run_id` を返却） |
| `/api/v1/runs/{id}/stop`       | `POST`          | 実行停止とアーティファクト確定フラッシュ                 |
| `/api/v1/runs/{id}/impairment` | `PATCH`         | 実行中の遅延・ジッタ・ロス率・ステージ ON/OFF の動的変更 |
| `/api/v1/runs/{id}/artifacts`  | `GET`           | `summary.json`, `metrics.csv`, `capture.pcapng`, `trace.pftrace` のパスとメタデータ一覧 |
| `/ws/v1/telemetry`             | `WebSocket`     | 100〜250 ms 周期の分位点・ホップ別内訳・CPU/RSS・ドロップ率 Push 配信 |

- **`ARC-UI-002`（UI とヘッドレスエンジンの内部連携シーケンス）** [対応: `FR-020`, `NFR-003`]

```mermaid
sequenceDiagram
  participant UI as "anl-ui (TypeScript)"
  participant Ctrl as "Control Server (REST/WS)"
  participant Eng as "Hot Path / Adapters"
  participant Ring as "Lock-Free Ring"
  participant Agg as "Aggregator (HdrHistogram_c)"

  UI->>Ctrl: POST /api/v1/runs (topology, profile, seed)
  Ctrl->>Eng: 診断確認・Adapter初期化・開始
  Ctrl-->>UI: 201 Created (run_id, clock_diag)
  UI->>Ctrl: Connect WS /ws/v1/telemetry
  loop 100-250 ms 周期
    Eng->>Ring: TraceTimestamps 値コピー記録 (非ブロッキング)
    Agg->>Ring: バッチ取得・区間別 HdrHistogram 更新
    Agg->>Ctrl: 統計スナップショット生成
    Ctrl-->>UI: Telemetry JSON Push
  end
  opt 実行中の障害率変更
    UI->>Ctrl: PATCH /api/v1/runs/{id}/impairment
    Ctrl->>Eng: アトミック設定更新
  end
  UI->>Ctrl: POST /api/v1/runs/{id}/stop
  Ctrl->>Eng: 停止・バッファ排出
  Ctrl->>Agg: summary.json / csv / pftrace 確定出力
  Ctrl-->>UI: 200 OK (artifacts 一覧)
```

## 4. プロトコル実装方式と Windows `clang-cl` ビルド設計

- **`ARC-PROTO-001`（Tier 1 実装方式）** [対応: `FR-001`, `FR-006`, `FR-007`]
  - `CAN / FD / XL`: 自前 `ICanTransport` 仮想バスブローカー。
  - `DoCAN (ISO-TP) + UDS`: `driftregion/iso14229 v0.11.0`（脆弱性修正済 `0.10.1+` 必須、単一 C/H 組込）。
  - `DoIP (ISO 13400-2:2025)`: `ITransportEndpoint` 上の自前最小実装（UDP 13400 発見・TCP 13400 / TLS 3496）。
  - `SOME/IP + SD + TP`: `COVESA/vsomeip 3.8.0`（UDP+SOME/IP-TP 有効構成と TCP 構成の双方を実装・計測）。
  - `AVTP / IEEE 1722-2025 ACF`: `COVESA/Open1722 v0.9.8`（`Avtp_Udp_t`・ACF-CAN / XL）。
- **`ARC-PROTO-002`（Tier 2 実装方式）** [対応: `FR-001`, `FR-012`]
  - `DDS`: **`eProsima/Fast-DDS 3.6.3`**（vcpkg 標準）。比較用オプションとして `Cyclone DDS 11.1.1`（`FetchContent`）。
  - `Zenoh`: `eclipse-zenoh/zenoh-c 1.10.2` 公式 `windows-msvc` ZIP ＋ `zenoh-cpp 1.10.2`（Rust 不要）。代替純 C に `zenoh-pico 1.10.2`。
  - `SOVD + SOVD2UDS`: `cpp-httplib 0.73.0` ＋ `glaze 9.1.0` 上に `niketdhale/sovd-toolkit`（MIT）を参照設計として実装。
  - `XCP on Ethernet`: `vectorgrp/XCPlite V2.5.0`（`FetchContent`）。
- **`ARC-PROTO-003`（Tier 3 実装方式）** [対応: `FR-001`, `FR-012`, `NFR-007`, `NFR-009`]
  - `SecOC`（＋`CANsec` L2 オーバーヘッド模擬）＆ `TLS 1.3 + PQC`: **`OpenSSL 3.5.10` LTS** でクリーンルーム自前実装（`open-secoc-lab` はライセンス不在のため流用禁止）。`X25519MLKEM768` と `ML-DSA-44`（2,420 B）を切替評価する。
  - `HTTP/3 (QUIC)`: `ngtcp2 1.27.1`（`openssl` feature）＋ `nghttp3 1.20.0`（任意比較に `msquic 2.4.8`）。
  - `VSS` + `uProtocol` + `MQTT 5.0`: `paho-mqttpp3 1.7.0`（vcpkg）＋内蔵ローカル MQTT 5.0 ループバックブローカー（外部 `mosquitto.exe` は非同梱・`NFR-007`）上で `UUri`/`UMessage` 封入を実装。
  - `gRPC`（`grpc_vss`）+ `AAOS Vehicle HAL`（`vhal`）: **`grpc 1.86.1` / `protobuf 7.37.1`**（vcpkg `grpc-vhal` feature、`protobuf::protoc` + `gRPC::grpc_cpp_plugin`）による COVESA VSS / Kuksa.val v2 互換 gRPC Databroker（Unary / Server-Stream / Client-Stream、異常系 `DEADLINE_EXCEEDED`・`PERMISSION_DENIED`・`UNAVAILABLE`）および AOSP Virtualized AAOS (Trout) Remote Vehicle HAL / IN-PROC AIDL 模擬（代表 7 プロパティ、1〜100 Hz クランプ、VUR、`>= 4096 B` `LargeParcelable`、Stage B 二重適用抑止）を実装。
  - `LIN` / `10BASE-T1S PLCA` / `TSN` は論理スロット近似モデル（`bus_slot_models`）として実装。
- **`ARC-BUILD-001`（`clang-cl` + Ninja + vcpkg `x64-windows`）** [対応: `NFR-002`]
  - `vcvars64.bat` で SDK / STL 環境を読み込んだ上で、`CMakePresets.json` に `CMAKE_C_COMPILER=clang-cl`・`CMAKE_CXX_COMPILER=clang-cl` を指定する（Ninja は `-T ClangCL` 非対応のため）。
  - `VCPKG_CHAINLOAD_TOOLCHAIN_FILE` で vcpkg 内部ポートに `clang-cl` を強制せず、外部依存は標準 `x64-windows` トリプレット（MSVC ビルド＋バイナリキャッシュ）と ABI 互換リンクする。
- **`ARC-BUILD-002`（CMake 条件分岐とコンパイラフラグ）** [対応: `NFR-001`, `NFR-002`]
  - `clang-cl` では `WIN32`, `MSVC`, `CMAKE_CXX_COMPILER_ID STREQUAL "Clang"` が同時に真となるため、OS API 切替は `if (WIN32)`、コンパイラフラグ切替は `if (MSVC)`（`/EHsc /utf-8 /W4` を明示、`clang-cl` 直接指定時は C++ 例外が既定無効なため `/EHsc` 必須）と厳密分離する。
  - CMake 最小要求は `3.30` とし、CMP0135 / CMP0168 / CMP0169 を NEW 前提で記述する。
- **`ARC-BUILD-003`（既知のビルド罠ガード）** [対応: `NFR-002`, `NFR-007`]
  - `vsomeip`: `-DDEFAULT_CONFIGURATION_FOLDER` 指定、および Windows での `-DBOOST_ASIO_DISABLE_IOCP`（`select` 動作）起因の性能制約を計測結果に注記。
  - `Paho MQTT C++`: Windows 動的リンク時の `PAHO_MQTTPP_IMPORTS` マクロ定義（`vcpkg#52261` 回避）。
  - `ETW`: `<Windows.h>` を `<TraceLoggingProvider.h>` より先に include し、`clang-format` 保護コメントを付与。

## 5. 主要な依存関係の版の方針（`ARC-DEPS-001`）

`swe2` スキルの `references/dependency-versions.md` に準拠する（基準日: 2026-12-31 JST）。遅れ上限は基準版（LTS 推奨時は対象 LTS 最新、非公開時は上流最新）から **マイナー版 2 つ未満** を原則とする。

| 対象・用途                              | 採用区分 / 取得経路        | 基準版                                                           | 遅れ上限方針                                           | リリースポリシー・公式 URL・保守期限（EOL）                                       |
| :-------------------------------------- | :------------------------- | :--------------------------------------------------------------- | :----------------------------------------------------- | :-------------------------------------------------------------------------------- |
| LLVM / Clang (`clang-cl`)               | 最新安定系 / 公式配布      | `23.1.8`                                                         | N-1 メジャー（`22.1+` 許容）                           | 半年周期リリース（https://llvm.org/、個別長期 LTS なし）                          |
| VS Build Tools / Win SDK                | 最新安定系 / Microsoft     | VS 2026 `18.13`（または VS 2022 `17.14+`）, SDK `10.0.22000.0+`  | Win11 電源スロットリング API 対応維持                  | LTSC / 通常チャネル（https://learn.microsoft.com/en-us/visualstudio/releases/2026/release-notes） |
| CMake / Ninja                           | 最新安定系 / 公式配布      | CMake `4.4.4`（最小要求 `3.30`）、Ninja `1.12+`                  | マイナー 2 つ未満（CMake 4.0 で `< 3.5` 互換削除済）   | CMake リリースポリシー（https://cmake.org/download/）                             |
| OpenSSL（暗号・TLS・PQC）               | **LTS** / vcpkg `openssl`  | `3.5.10`                                                         | `3.5.x` LTS パッチ最新維持                             | **3.5 LTS: 2030-04-08 EOL**（https://openssl-library.org/policies/releasestrat/） |
| `COVESA/vsomeip`                        | 最新タグ / Submodule・`FetchContent` | `3.8.0`（Boost `1.92.0` vcpkg）                        | マイナー 1 つ以内                                      | 固定 LTS なし・最新追従（https://github.com/COVESA/vsomeip）                      |
| `COVESA/Open1722`                       | 最新タグ / `FetchContent`  | `v0.9.8`                                                         | 0.x 系最新追従                                         | ポリシー非公開・タグ固定（https://github.com/COVESA/Open1722）                    |
| `driftregion/iso14229`                  | 最新タグ / ソース統合      | `0.11.0`                                                         | `0.10.1+` 必須（脆弱性修正下限）                       | ポリシー非公開・セキュリティ修正即追従（https://github.com/driftregion/iso14229） |
| `eProsima Fast DDS`                     | 最新安定 / vcpkg `fastdds` | `3.6.3`                                                          | マイナー 1 つ以内                                      | https://github.com/eProsima/Fast-DDS（Apache-2.0）                                |
| `Cyclone DDS`（任意比較）               | 最新タグ / `FetchContent`  | `11.1.1`（※vcpkg `0.10.5` 不採用）                               | 例外記録下記参照                                       | https://github.com/eclipse-cyclonedds/cyclonedds                                  |
| `Eclipse Zenoh` (`zenoh-c/cpp`/`pico`)  | 最新タグ / 公式 `windows-msvc` ZIP | `1.10.2`                                                 | マイナー 1 つ以内                                      | https://github.com/eclipse-zenoh/zenoh-c（EPL-2.0 OR Apache-2.0）                 |
| `Vector XCPlite`                        | 最新タグ / `FetchContent`  | `V2.5.0`                                                         | マイナー 1 つ以内                                      | https://github.com/vectorgrp/XCPlite（MIT）                                       |
| `gRPC` / `Protobuf`                     | 最新安定 / vcpkg           | `1.86.1` / `7.37.1`                                              | マイナー 1 つ以内                                      | https://github.com/grpc/grpc（Apache-2.0）                                        |
| `Paho MQTT C++` / `Mosquitto`           | 最新安定 / vcpkg           | `1.7.0` / `2.0.22`                                               | `Mosquitto` 上流 `2.1.4` に対し N-1 許容               | https://github.com/eclipse-paho/paho.mqtt.cpp / https://github.com/eclipse-mosquitto/mosquitto |
| `ngtcp2` / `nghttp3`                    | 最新安定 / vcpkg           | `1.27.1` / `1.20.0`                                              | マイナー 1 つ以内                                      | https://github.com/ngtcp2/ngtcp2（MIT）                                           |
| `msquic`（任意比較）                    | vcpkg（例外許容）          | `2.4.8`（上流 `2.6.5`）                                          | オプション比較専用・利用時は上流更新検討               | https://github.com/microsoft/msquic（MIT）                                        |
| `HdrHistogram_c` / `Perfetto` / `Tracy` | 最新安定 / vcpkg・同梱     | `0.12.1` / `v60.0` (C SDK) / `0.15.1`                            | マイナー 1 つ以内（Tracy は GUI 版完全一致）           | https://github.com/HdrHistogram/HdrHistogram_c / https://github.com/google/perfetto / https://github.com/wolfpld/tracy |
| `IXWebSocket` / `glaze` / `cpp-httplib` / `GoogleTest` | 最新安定 / vcpkg | `13.0.0` / `9.1.0` / `0.73.0` / `1.18.0`                    | マイナー 1 つ以内                                      | vcpkg 公式ポート基準（GoogleTest `1.18.0` は CMake 3.16+ 対応）                   |
| Node.js（`ui/`）                        | **Active LTS**             | **`26.x`** ("Lithium")                                           | LTS 系列のみ採用（`22.x` は 2027-04 EOL のため不採用） | **2029-04-30 EOL**（https://nodejs.org/en/about/previous-releases）               |
| TypeScript / Vite / Vitest / Playwright | 最新安定 / npm             | `7.1.x` / `8.4.x` / `5.1.x` / `1.66.x`                           | マイナー 1 つ以内（N-1）                               | 各公式リリース・lockfile 固定                                                     |
| GitHub Actions                          | 最新メジャー               | `checkout@v7`, `setup-node@v7`, `cache@v6`, `upload-artifact@v7` | メジャー遅れ 0                                         | 各 `actions/*` リリースノート追従                                                 |

- **例外記録（`Cyclone DDS` と `msquic`）**:
  - vcpkg `cyclonedds` / `cyclonedds-cxx`（`0.10.5`）は上流 `11.1.1` に対し大幅に古く遅れ上限を超過するため **vcpkg 版を不採用**とし、`Fast DDS 3.6.3` を標準、Cyclone DDS は必要時に `FetchContent` で `11.1.1` を直接取得する。
  - vcpkg `msquic`（`2.4.8`）は上流 `2.6.5` に対しマイナー 2 つ遅れているため、Tier 3 で比較利用する時点までに vcpkg 更新または公式バイナリ取得へ切り替え判断を行う。

## 6. テスタビリティとテストレベル境界（L0〜L4）

- **`ARC-TEST-001`（純粋ロジック分離）** [対応: `NFR-008`, `NFR-004`]
  - フレームシリアライズ、CAN ID 調停・占有時間計算、Platform Profile 数式（分布・マルコフ窓・HoL 式・溢れポリシー）、`HdrHistogram_c` 統計集計、JSON スキーマ検証、UI 差分計算は、ソケット・実時間タイマー・UI DOM・グローバル乱数から完全に切り離し、注入された `IClockStrategy` とシード固定 RNG だけでテスト可能にする。
- **`ARC-TEST-002`（段階ゲート実行と配置方針）** [対応: `NFR-004`, `NFR-006`, `NFR-008`]

| レベル                    | 目的・設計技法                                                                                                         | 実行ツール・配置                                              | ゲート  |
| :------------------------ | :--------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------ | :------ |
| L0 Static                 | 書式・型・静的解析・スキーマ・リンク・スキル構成                                                                       | `clang-format` / `clang-tidy` / `tsc --noEmit` / `skill-lint.cjs` / `tools/audit_repo.cjs` | PR 必須（高速 Fail-Fast） |
| L1 Unit                   | 純粋ロジックの分岐網羅・境界値・状態遷移・シード固定再現性                                                             | GoogleTest（`tests/unit/`） / Vitest（`ui/src/**/*.test.ts`） | PR 必須 |
| L2 Integration / Contract | `InMemory` / Loopback 上の Adapter 契約、6 境界タイムスタンプ単調性、REST/WS スキーマ、`.pcapng` / `.pftrace` 形式検証 | GoogleTest（`tests/integration/`）＋ `tshark` 構文チェック    | PR 必須 |
| L3 E2E                    | ヘッドレス標準シナリオ回帰（`A-1`〜`C-2` 短縮版）＋ UI 起動〜実行〜比較スモーク（大規模負荷スイープは定期 Track 2 へ分離） | `anl-engine` CLI（`tests/e2e/`）＋ Playwright（`ui/tests/e2e/`） | PR 影響部分 / 定期フル |
| L4 Manual                 | Wireshark 実デコード、Perfetto タイムライン視認、Lucivo 全形態での 4 種図解・手動配置確認                              | 外部ツール目視確認                                            | マイルストーン時 |

## 7. ファイル・モジュール・テスト間の依存関係と責務の概要（`ARC-MAP-001`）

`swe3`・`test`・`cr`・`doc` で個別ファイルを開かずに影響範囲と実行対象テストを特定するための 1 次起点マップ（Phase 4 以降の実装に合わせて追従更新する）。

| プロダクトパス（予定構成）      | 主要責務・公開契約                                                                                                      | 依存先モジュール                                            | 対応 L1 単体テスト                                           | 対応 L2 結合/契約テスト                                          | 対応 L3 E2E テスト                      |
| :------------------------------ | :---------------------------------------------------------------------------------------------------------------------- | :---------------------------------------------------------- | :----------------------------------------------------------- | :--------------------------------------------------------------- | :-------------------------------------- |
| `engine/core/`                  | `SignalEnvelope`, `TraceTimestamps`, `ArenaBuffer`, `IClockStrategy`, タイマー自己診断                                  | OS API（`if(WIN32)` 隔離）                                  | `tests/unit/core_clock_test.cpp`, `arena_test.cpp`           | `tests/integration/clock_diag_test.cpp`                          | 全シナリオ共通基盤                      |
| `engine/transport/`             | `ITransportEndpoint`, `ICanTransport`, `VirtualCanBroker`（調停・占有時間・`.pcapng`）, IP Transport, 障害注入キュー    | `engine/core/`                                              | `tests/unit/vcan_arbiter_test.cpp`, `fault_queue_test.cpp`   | `tests/integration/vcan_pcapng_test.cpp`, `loopback_ip_test.cpp` | `A-1`, `A-2`, `B-1`, `C-1`              |
| `engine/platform/`              | `IPlatformImpairmentStage`（Stage A〜D）, 状態付き分布・HoL・キュー上限, 7 プリセット定義                               | `engine/core/`                                              | `tests/unit/platform_stage_test.cpp`, `profile_cdf_test.cpp` | `tests/integration/platform_pipeline_test.cpp`                   | `B-2`（およびアブレーション）           |
| `engine/profiling/`             | Lock-Free Ring Buffer, `Aggregator`（`HdrHistogram_c`）, JSON/CSV/`Perfetto C SDK` 出力                                 | `engine/core/`, `hdr-histogram`, `perfetto_c`, `glaze`      | `tests/unit/metrics_calc_test.cpp`, `ring_buffer_test.cpp`   | `tests/integration/perfetto_export_test.cpp`                     | 全シナリオ出力検証                      |
| `engine/gateway/`               | `IProtocolAdapter`, `ProtocolAdapterRegistry`, YAML/JSON 設定読込, `GatewayRouter`                                      | `engine/core/`, `engine/platform/`, `engine/transport/`, `engine/profiling/` | `tests/unit/registry_router_test.cpp`       | `tests/integration/gw_bridge_test.cpp`                           | `A-1`, `B-1`, `C-1`, `C-2`              |
| `engine/adapters/can_uds_doip/` | CAN/FD/XL, ISO-TP+UDS（`iso14229 0.11.0`）, 自前 `DoIP`（Tier 1）                                                       | `engine/gateway/`, `engine/transport/`                      | `tests/unit/doip_codec_test.cpp`                             | `tests/integration/doip_uds_docan_test.cpp`                      | `A-1`, `C-1`                            |
| `engine/adapters/someip_avtp/`  | `vsomeip 3.8.0`（UDP+TP / TCP）, `Open1722 v0.9.8` ACF（Tier 1）                                                        | `engine/gateway/`, `engine/transport/`                      | `tests/unit/avtp_acf_test.cpp`                               | `tests/integration/someip_tp_test.cpp`, `open1722_udp_test.cpp`  | `A-1`, `B-1`                            |
| `engine/adapters/proto_runner_main.cpp` | 単体リファレンス実行 CLI `anl_proto_runner`（外部設定・異常系切替・`--version`・成果物出力）                    | `engine/gateway/`, `engine/adapters/*`                      | L2 / CLI スモーク確認                                        | -                                                                | `FR-001`〜`FR-003`                      |
| `engine/adapters/soa_diag_xcp/` | `Fast DDS 3.6.3`, `Zenoh 1.10.2`, `SOVD`/`SOVD2UDS`, `XCPlite V2.5.0`（Tier 2）                                         | `engine/gateway/`, `engine/adapters/can_uds_doip/`          | `tests/unit/sovd_mapping_test.cpp`                           | `tests/integration/dds_zenoh_contract_test.cpp`, `xcp_daq_test.cpp` | `A-2`, `B-1`, `C-1`                  |
| `engine/adapters/sec_v2c/`      | `OpenSSL 3.5.10` SecOC/PQC, `ngtcp2`/`nghttp3`, `VSS`/`uProtocol`/`Paho MQTT 5.0`, LIN/10BASE-T1S/TSN スロットモデル（Tier 3） | `engine/gateway/`, `openssl`, `ngtcp2`, `nghttp3`, `paho-mqttpp3` | `tests/unit/secoc_cmac_test.cpp`, `pqc_size_test.cpp` | `tests/integration/quic_pqc_tls_test.cpp`, `vss_mqtt_test.cpp` | `B-2`, `C-1`, `C-2`                 |
| `engine/adapters/grpc_vhal/`    | COVESA VSS / Kuksa.val v2 互換 gRPC Databroker（`grpc_vss`）, AAOS Remote VHAL / IN-PROC AIDL 模擬（`vhal`）            | `engine/gateway/`, `engine/platform/`, `grpc`, `protobuf`   | `tests/unit/vhal_property_test.cpp`                          | `tests/integration/grpc_vhal_test.cpp`                           | `B-2`, `C-2`                            |
| `engine/control/`               | REST/WS サーバー（`IXWebSocket`, `cpp-httplib`, `glaze`）, `anl_engine` CLI, シナリオ読込・検証, 差分計算, E2E ランナー | `engine/gateway/`, `engine/profiling/`, `engine/adapters/*` | `tests/unit/scenario_schema_test.cpp`, `diff_calc_test.cpp`  | `tests/integration/control_api_contract_test.cpp`                | `tests/e2e/headless_scenarios_test.cpp` |
| `scenarios/` & `tools/schemas/` | 宣言的 E2E トポロジ JSON（全 9 種: `A-1`, `DoIP`, `A-2`, `B-1`, `B-2`×2, `C-1`, `C-2`×2）および契約 JSON Schema         | なし（設定・スキーマ）                                      | `tests/unit/scenario_schema_test.cpp`                        | `ui/tests/contract/ws_schema.test.ts`                            | `tests/e2e/headless_scenarios_test.cpp` |
| `ui/`                           | トポロジ実行制御・シナリオ構成プレビュー, リアルタイム分位点/ホップ内訳グラフ, 差分比較, アーティファクト導線（Node 26 / TS / Vite） | REST/WS JSON 契約（`tools/schemas/`）, `ui/src/assets/` | `ui/src/logic/{diff,telemetry,topology}.test.ts`（Vitest） | `ui/tests/contract/ws_schema.test.ts`                     | `ui/tests/e2e/workbench.spec.ts`        |
| `tools/audit_repo.cjs`          | L0 リポジトリ自動監査（Lucivo 4 種図解・サイドカー整合、8 プロトコル・9 シナリオ JSON、GPL/LGPL 非同梱、相対リンク切れ検査） | Node.js 標準モジュールのみ                             | L0: `node tools/audit_repo.cjs`                              | —                                                                | CI `l0-static` ゲート                   |
| `tools/version.cjs`             | `vcpkg.json`（`version-semver`）基準の正式版・Canary 版（`YYMMDDttt` JST）算出 CLI                                      | Node.js 標準モジュールのみ                                  | L0: `node tools/version.cjs`                                 | —                                                                | `canary-release.yml`                    |
| `doc/DTP/`                      | UI デザイン仕様（`DTP-UI-001`〜`008`）・ラフ台帳（`RGH`）・素材台帳（`AST`）                                            | なし（文書・元素材）                                        | L0: リンク・表整形検査                                       | —                                                                | L4: DTP ゲラ校正（`work/dtp_review/`）  |
| `protocols/<id>/`               | 単体 `README.md`, 4 種図解, Lucivo サイドカー JSON, 設定例（全 8 プロトコル）                                           | なし（文書）                                                | L0: リンク・図構文・表整形検査                               | —                                                                | L4: Lucivo 目視確認                     |

## 8. 設計判断の根拠と採らなかった案

| 論点                | 採らなかった案                             | 採用案と根拠 |
| :------------------ | :----------------------------------------- | :----------- |
| Windows Clang 環境  | MSYS2 `CLANG64`                            | **`clang-cl` + VS Build Tools + vcpkg `x64-windows`**: `vsomeip` の `if(MSVC)` 分岐、`zenoh-c` 公式 `windows-msvc` ZIP、`gRPC` の MinGW 破綻回避、ETW/商用 DLL ABI 互換性のすべてで優位 |
| vcpkg と Clang 連携 | `VCPKG_CHAINLOAD_TOOLCHAIN_FILE` で全ポートを `clang-cl` ビルド | **外部ポートは標準 `x64-windows`（MSVC ABI リンク）、自前のみ `clang-cl`**: Automake / GN / `msquic` のビルド破綻を回避しつつ自前コードの Clang 診断を活用 |
| DDS 第一候補        | vcpkg `cyclonedds` (`0.10.5`)              | **vcpkg `fastdds 3.6.3`（Cyclone DDS は `FetchContent 11.1.1`）**: vcpkg 版 `cyclonedds` は上流 `11.1.1` に対し大幅に遅れており依存版方針に違反するため |
| SecOC 実装元        | `open-secoc-lab` コード流用                | **`OpenSSL 3.5.10` によるクリーンルーム自前実装**: `LICENSE` 不在（流用不可）および WSL2 前提のため。併せて `liboqs` 不要で PQC 評価を一元化 |
| OS・HV 性能模擬     | 初版から Cuttlefish / QEMU / KVM 構築      | **アプローチ C 第 1 段階（統計・状態モデル注入＋デュアルクロック）**: Windows では `/dev/kvm` 不在・WSL2 多層ジッタ混入があり、再現性・コストの両面で不適なため |
| トレース SDK        | `Perfetto` 旧 C++ SDK / `Tracy` 常時有効化 | **`Perfetto C SDK` (`perfetto_c.h`)＋`HdrHistogram_c` 常時＋`Tracy on-demand`**: C++ SDK メンテナンスモード移行と Hot Path 負荷干渉を回避 |

## 9. 要求仕様 ID ⇔ アーキテクチャ設計 ID トレーサビリティ

| 要求 ID                      | 対応設計 ID                                                                 |
| :--------------------------- | :-------------------------------------------------------------------------- |
| `FR-001`, `FR-002`, `FR-003` | `ARC-PROTO-001`, `ARC-PROTO-002`, `ARC-PROTO-003`, `ARC-E2E-001`            |
| `FR-004`                     | `ARC-CORE-004`, `ARC-MAP-001`（規約詳細は `AGENTS.repo.md` 4 章）           |
| `FR-005`                     | `ARC-CORE-003`                                                              |
| `FR-006`                     | `ARC-HAL-002`, `ARC-CORE-003`                                               |
| `FR-007`                     | `ARC-HAL-001`, `ARC-HAL-003`                                                |
| `FR-008`                     | `ARC-HAL-003`, `ARC-CORE-003`                                               |
| `FR-009`                     | `ARC-HAL-001`, `ARC-HAL-002`, `ARC-HAL-004`                                 |
| `FR-010`, `FR-011`, `FR-012` | `ARC-E2E-001`, `ARC-CORE-001`, `ARC-PROTO-001`〜`003`                       |
| `FR-013`                     | `ARC-E2E-002`, `ARC-UI-001`                                                 |
| `FR-014`                     | `ARC-PLAT-001`, `ARC-PROF-001`                                              |
| `FR-015`                     | `ARC-PROF-002`, `ARC-PROF-003`                                              |
| `FR-016`                     | `ARC-PROF-003`, `ARC-HAL-002`                                               |
| `FR-017`                     | `ARC-PLAT-004`, `ARC-PROF-002`                                              |
| `FR-018`                     | `ARC-PLAT-001`, `ARC-PLAT-002`, `ARC-PLAT-003`                              |
| `FR-019`                     | `ARC-PLAT-002`, `ARC-E2E-002`                                               |
| `FR-020`                     | `ARC-UI-001`, `ARC-UI-002`, `ARC-CORE-002`                                  |
| `FR-021`                     | `ARC-CORE-005`, `ARC-UI-001`, `ARC-TEST-002`                                |
| `NFR-001`                    | `ARC-CORE-003`, `ARC-CORE-005`, `ARC-HAL-004`, `ARC-BUILD-002`              |
| `NFR-002`                    | `ARC-BUILD-001`, `ARC-BUILD-002`, `ARC-BUILD-003`, `ARC-DEPS-001`           |
| `NFR-003`                    | `ARC-CORE-002`, `ARC-HAL-001`, `ARC-PLAT-004`, `ARC-PROF-001`, `ARC-UI-002` |
| `NFR-004`                    | `ARC-HAL-003`, `ARC-PLAT-004`, `ARC-TEST-001`, `ARC-TEST-002`               |
| `NFR-005`                    | `ARC-CORE-004`, `ARC-MAP-001`                                               |
| `NFR-006`                    | `ARC-PROF-003`, `ARC-HAL-002`, `ARC-TEST-002`                               |
| `NFR-007`                    | `ARC-PROTO-003`, `ARC-BUILD-003`, `ARC-DEPS-001`                            |
| `NFR-008`                    | `ARC-CORE-001`, `ARC-CORE-004`, `ARC-TEST-001`, `ARC-TEST-002`              |
| `NFR-009`                    | `ARC-PROTO-003`, `ARC-DEPS-001`                                             |
| `NFR-010`                    | `ARC-CORE-001`, `ARC-CORE-004`, `ARC-MAP-001`                               |
