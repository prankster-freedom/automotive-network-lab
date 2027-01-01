# E2E シナリオ解説・4 種図解リファレンス

版: `0.2.0`  
格納先: `scenarios/topologies/*.json` / 対応要求: `FR-010`〜`FR-013`, `FR-018`〜`FR-019` / 対応設計: `ARC-E2E-001`, `ARC-PLAT-001`〜`004`

## 1. 標準 E2E シナリオ一覧（全 9 種）

| シナリオ ID                  | 区分  | 主要プロトコル連鎖                              | 既定 Platform Profile | 評価目的・着目境界 |
| :--------------------------- | :---- | :---------------------------------------------- | :-------------------- | :----------------- |
| `canfd_zcu_1722_someip`      | `A-1` | CAN FD → ZCU (AVTP 1722) → Central HPC (SOME/IP) | `NativeBaseline`     | ZCU 集約（NTSCF/TSCF）＋SOME/IP-TP のホップ別遅延分解 |
| `a2_ctrl_xcp_can_contention` | `A-2` | 高優先 CAN FD 制御 + 背景競合 CAN + XCP on Eth  | `Qnx8IoSockRt`        | CAN ID 調停優先度保護と XCP DAQ 計測負荷の分離 |
| `b1_adasis_someip_dds_zenoh` | `B-1` | Fast-DDS / Zenoh / SOME/IP 横並び比較           | `NativeBaseline`      | 車内 Pub/Sub・SOA 3 方式の同一条件 p99・ヘッダ効率比較 |
| `b2_canfd_vhal_grpc_aaos`    | `B-2` | CAN FD → Remote VHAL (gRPC) → AAOS VSS Consumer | `AaosVhalCarService`  | **重点**: VHAL レートクランプ・VUR・4,096 B SHM・Stage B 二重抑止 |
| `b2_qnx_meter_vs_hv_aaos_ivi` | `B-2` | QNX 安全クラスタ vs HV + AAOS IVI ゲスト       | `AaosVhalCarService`  | RTOS ネイティブ vs ハイパーバイザ＋GC スパイクのテール遅延比較 |
| `doip_uds_docan`             | `C-1` | 外部テスター (DoIP) → ZCU GW → ECU (ISO-TP/UDS) | `NativeBaseline`      | 従来診断パス（DoIP → DoCAN / UDS）の基準 RTT 計測 |
| `c1_h3_vs_tcp_sovd_pqc_diag` | `C-1` | HTTP/3 (QUIC) + PQC TLS 1.3 → SOVD2UDS → DoCAN  | `NativeBaseline`      | 次世代 OTA / 遠隔診断における PQC（`ML-DSA-44` / `X25519MLKEM768`）影響 |
| `c2_vss_grpc_mqtt_v2c`       | `C-2` | VSS gRPC Databroker → TCU Bridge → MQTT 5.0     | `NativeBaseline`      | **重点**: 車内 gRPC ストリームと車外 V2C MQTT 5.0 の境界変換コスト |
| `c2_vss_uprotocol_mqtt_v2c`  | `C-2` | SecOC + uProtocol 封入 → TCU → MQTT 5.0         | `NativeBaseline`      | 車内 SecOC 認証＋uProtocol 封入から V2C 配信までのオーバーヘッド |

## 2. 重点 3 プロトコル（gRPC / vHAL / SOME/IP）横断比較ガイド

| 観点             | `SOME/IP`（[`protocols/someip_avtp/`](../protocols/someip_avtp/README.md)） | `AAOS vHAL`（[`protocols/vhal/`](../protocols/vhal/README.md)） | `gRPC VSS`（[`protocols/grpc_vss/`](../protocols/grpc_vss/README.md)） |
| :--------------- | :-------------------------------------------------------------------------- | :-------------------------------------------------------------- | :--------------------------------------------------------------------- |
| 主な適用境界     | ZCU ⇔ Central HPC（車載 Ethernet SOA）                                      | Hypervisor Host ⇔ AAOS Guest（`CarService` 境界）               | 車内 SDV Databroker ⇔ IVI / TCU / クラウドブリッジ                     |
| 大容量メッセージ | UDP + SOME/IP-TP（1,392 B 分割）or TCP                                      | `>= 4,096 B` で `LargeParcelable`（共有メモリ切替）             | HTTP/2 DATA フレーム分割（既定 16 KiB）＋Protobuf                      |
| 流量・レート制御 | SOME/IP-SD Eventgroup 購読                                                  | `1〜100 Hz` クランプ＋VUR（値不変間引き）                       | HTTP/2 フロー制御（`WINDOW_UPDATE`）＋`grpc-timeout`                   |
| 代表的な異常・劣化 | サービス未起動タイムアウト、TCP HoL ブロッキング                          | `kAccessDenied`、`kInvalidArg`、ART STW GC テールスパイク       | `DEADLINE_EXCEEDED`、`PERMISSION_DENIED`、`UNAVAILABLE`                |

## 3. E2E シナリオ 4 種図解（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（重点 E2E フロー: CAN FD → vHAL / SOME/IP → gRPC → V2C）

```mermaid id=e2e_scenarios_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Bus as "車両バス (CAN FD / XL)"
  participant Zcu as "ZCU / Remote VHAL Host"
  participant Hpc as "Central HPC (SOME/IP / gRPC Databroker)"
  participant Guest as "AAOS IVI / TCU V2C Bridge"
  participant Agg as "MetricsAggregator (T0..T5)"

  Bus->>Zcu: "車両信号フレーム (ID調停・占有時間) [T0->T1]"
  alt B-2 経路 (Remote VHAL gRPC -> AAOS)
    Zcu->>Hpc: "RemoteVehicleHalService Stream (VUR / 1..100Hz) [T2->T3]"
    Hpc->>Guest: "Binder / LargeParcelable + ART GC 通過 [T3->T5]"
  else A-1 / B-1 経路 (AVTP 1722 -> SOME/IP-TP / DDS / Zenoh)
    Zcu->>Hpc: "AVTP ACF-CAN + SOME/IP-TP (1,392B 分割) [T1->T3]"
    Hpc->>Guest: "SOA Event / RPC コールバック [T4->T5]"
  else C-2 経路 (gRPC VSS -> MQTT 5.0 V2C)
    Hpc->>Guest: "VssDatabroker SubscribeSignals (HTTP/2) [T1->T3]"
    Guest-->>Agg: "MQTT 5.0 変換・Publish 完了 [T4->T5]"
  end
  Guest->>Agg: "TraceTimestamps (T0..T5) + ヒストグラム/CCDF 集計"
```

### 3.2 ネットワーク図（3 大ユースケース横断トポロジ）

```mermaid id=e2e_scenarios_net layout=./README.lucivo-layout.json
flowchart LR
  subgraph domainA["Domain A: 制御・ゾーン集約 (A-1 / A-2)"]
    ecu["CAN FD / XL ECU<br/>(制御・背景競合)"]
    zcu["ZCU Gateway<br/>(AVTP 1722 / XCP)"]
  end

  subgraph domainB["Domain B: SDV HPC・AAOS コックピット (B-1 / B-2)"]
    soa["SOA / PubSub<br/>(SOME/IP-TP / Fast-DDS / Zenoh)"]
    vhal["Remote VHAL Host<br/>(VUR / LargeParcelable)"]
    aaos["AAOS IVI Guest<br/>(AaosVhalCarService)"]
  end

  subgraph domainC["Domain C: 診断・V2C クラウド (C-1 / C-2)"]
    grpc["VSS gRPC Databroker<br/>(HTTP/2 + Protobuf)"]
    sovd["SOVD2UDS / DoIP GW<br/>(HTTP/3 + PQC TLS 1.3)"]
    mqtt["V2C MQTT 5.0 Broker<br/>(SecOC / uProtocol)"]
  end

  ecu -->|"CAN FD"| zcu
  zcu -->|"AVTP / Ethernet"| soa
  ecu -->|"CAN FD"| vhal
  vhal -->|"gRPC Stream"| aaos
  vhal -->|"VSS Signal"| grpc
  grpc -->|"TCU Bridge"| mqtt
  sovd -->|"DoIP / DoCAN"| ecu
```

### 3.3 配置図（ヘッドレス計測エンジン・UI・外部解析連携）

```mermaid id=e2e_scenarios_dep layout=./README.lucivo-layout.json
flowchart TB
  subgraph hostPc["Single PC 実行環境 (anl_engine + anl-ui)"]
    subgraph engineProc["anl_engine (Headless C++20)"]
      loader["ScenarioLoader<br/>(scenarios/topologies/*.json)"]
      runner["E2ERunner / ActiveRunSession"]
      pipe["PlatformPipeline<br/>(Stage A..D + DualClock)"]
      prof["MetricsAggregator + Perfetto / ETW"]
    end
    subgraph uiProc["anl-ui (TypeScript / Vite)"]
      anim["トポロジ＆パケットフロー SVG アニメーション"]
      charts["分位点・ホップ内訳・CCDF 分布チャート"]
    end
    subgraph artifacts["出力成果物 (work/runs/<run-id>/)"]
      outA["summary.json / metrics.csv"]
      outB["capture.pcapng / trace.pftrace"]
    end
  end

  loader --> runner
  runner --> pipe
  pipe --> prof
  prof --> outA
  prof --> outB
  runner <-->|"REST / WS Telemetry"| uiProc
```

### 3.4 パッケージ図（シナリオ・アダプタ・プロファイリング依存）

```plantuml id=e2e_scenarios_pkg layout=./README.lucivo-layout.json
@startuml
package "scenarios/topologies" as ScenPkg {
  component "9 Standard Benchmark JSONs" as JsonScen
}

package "anl_control" as CtrlPkg {
  component "ScenarioLoader" as Loader
  component "E2ERunner" as Runner
  component "ControlServer (REST/WS)" as Srv
}

package "anl_adapters" as AdPkg {
  component "someip_avtp (vsomeip / Open1722)" as SomeIp
  component "grpc_vhal (gRPC / Remote VHAL)" as GrpcVhal
  component "can_uds_doip / soa_diag_xcp / sec_v2c" as OtherAd
}

package "anl_profiling" as ProfPkg {
  component "MetricsAggregator (CCDF / Deadline)" as Agg
  component "Perfetto / Summary / ETW" as Exp
}

JsonScen --> Loader
Loader --> Runner
Srv --> Runner
Runner --> SomeIp
Runner --> GrpcVhal
Runner --> OtherAd
Runner --> Agg
Agg --> Exp
@enduml
```
