# AAOS Vehicle HAL（`vhal`）リファレンス

版: `0.1.0`  
対象モジュール: `engine/adapters/grpc_vhal/` / 標準ベンチマーク: `B-2`  
対応要求: `FR-001`〜`FR-005`, `FR-012` / 対応設計: `ARC-CORE-003`, `ARC-PROTO-003`

## 1. 対象プロトコルと参照規格

| プロトコル / 仕様      | 参照規格・基盤                                           | 本リファレンスの実装方式 |
| :--------------------- | :------------------------------------------------------- | :----------------------- |
| **Remote Vehicle HAL** | AOSP Virtualized AAOS (Trout) `RemoteVehicleHalService`  | gRPC（HTTP/2 + Protobuf、`127.0.0.1:0`）による `GetAllPropConfigs` / `GetValues` / `SetValues` / `StartPropertyValuesStream` |
| **IN-PROC AIDL 模擬**  | AOSP `VehicleProperty.aidl` / `IVehicle.aidl` 概念モデル | 同一プロセス内の `VhalPropertyEngine` 直接呼び出し（`inproc_aidl` モード） |
| **VHAL コア意味論**    | AOSP `CarPropertyManager` 準拠                           | 代表 7 プロパティ、1〜100 Hz サンプルレートクランプ、VUR（値変化時通知）重複抑制、`>= 4096 B` `LargeParcelable`（共有メモリ切替）判定 |

### 1.1 代表 7 プロパティ定義

| 定数名                    | プロパティ ID | 型 / エリア / 変更モード          | アクセス     | 備考             |
| :------------------------ | :------------ | :-------------------------------- | :----------- | :--------------- |
| `kInfoVin`                | `0x11100100`  | `STRING` / `GLOBAL` / `STATIC`    | `READ`       | 静的車両識別情報 |
| `kGearSelection`          | `0x11400400`  | `INT32` / `GLOBAL` / `ON_CHANGE`  | `READ`       | ギア選択状態     |
| `kCurrentGear`            | `0x11400401`  | `INT32` / `GLOBAL` / `ON_CHANGE`  | `READ`       | 現在ギア         |
| `kPerfVehicleSpeed`       | `0x11600207`  | `FLOAT` / `GLOBAL` / `CONTINUOUS` | `READ`       | 車速（VUR 対象・1〜100 Hz） |
| `kEvBatteryLevel`         | `0x11600309`  | `FLOAT` / `GLOBAL` / `CONTINUOUS` | `READ`       | EV バッテリ残量  |
| `kClusterNavigationState` | `0x11700803`  | `BYTES` / `GLOBAL` / `ON_CHANGE`  | `READ_WRITE` | 大容量バイナリ（`LargeParcelable` 検証用） |
| `kHvacTemperatureSet`     | `0x15600503`  | `FLOAT` / `SEAT` / `ON_CHANGE`    | `READ_WRITE` | 空調設定温度（16.0〜32.0℃ 範囲検証） |

### 1.2 異常系・特性検証シナリオ

| `scenario_mode`    | 動作内容                                                                                 |
| :----------------- | :--------------------------------------------------------------------------------------- |
| `normal`           | VUR 有効（`enable_vur=true`）で定速連続サンプルの重複通知を抑制                          |
| `vur_off`          | VUR 無効で全変化候補イベントをそのまま配送（`normal` より配送件数増）                    |
| `access_denied`    | 読み取り専用プロパティ（`PERF_VEHICLE_SPEED`）への `SetValues` で `kAccessDenied` を返却 |
| `invalid_arg`      | 範囲外温度（`45.0f`）の `HVAC_TEMPERATURE_SET` 書き込みで `kInvalidArg` を返却           |
| `large_parcelable` | 8192 B ペイロードで `>= 4096 B` の共有メモリ切替カウンタ増加を検証                       |

## 2. 使い方（テスト・CLI 実行）

```powershell
# L1 VHAL プロパティエンジン単体テスト（I/O 非依存）
ctest --preset windows-clang-cl-release -R vhal_property_test --output-on-failure

# L2 Remote VHAL gRPC 結合テスト
ctest --preset windows-clang-cl-release -R grpc_vhal_test --output-on-failure

# 単体プロトコルランナー実行（remote_grpc / inproc_aidl / 異常系）
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol vhal --mode remote_grpc --scenario-mode normal --count 20
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol vhal --mode inproc_aidl --scenario-mode vur_off --count 20
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol vhal --mode remote_grpc --scenario-mode large_parcelable --count 6

# B-2 拡張ベンチマーク（CAN-FD → Remote VHAL gRPC → AAOS IVI）
.\build\windows-clang-cl-release\bin\anl_engine.exe run --scenario scenarios/topologies/b2_canfd_vhal_grpc_aaos.json --out-dir work/runs/b2_vhal_demo
```

## 3. 4 種図解（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（購読・VUR 抑制・LargeParcelable 判定）

```mermaid id=vhal_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant App as "AAOS CarService / VhalAdapter"
  participant Stub as "Remote VHAL gRPC Client"
  participant Svc as "RemoteVehicleHalServiceImpl"
  participant Eng as "VhalPropertyEngine"

  App->>Stub: "GetAllPropConfigs / SetValues"
  Stub->>Svc: "HTTP/2 RPC (127.0.0.1:0)"
  Svc->>Eng: "アクセス権・温度範囲検証"
  Eng-->>Svc: "kOk / kAccessDenied / kInvalidArg"
  App->>Stub: "StartPropertyValuesStream (rate, VUR)"
  loop 車両イベント列
    Svc->>Eng: "ShouldEmitEvent (レートクランプ + VUR)"
    alt 通知対象
      Eng-->>Svc: "emit=true (4096B 以上なら SHM フラグ)"
      Svc-->>App: "VhalStreamEventMsg [T0->T5]"
    else 抑制対象
      Eng-->>Svc: "emit=false (vur_filtered++ / rate_limited++)"
    end
  end
```

### 3.2 ネットワーク図（Remote VHAL vs IN-PROC AIDL）

```mermaid id=vhal_net layout=./README.lucivo-layout.json
flowchart LR
  subgraph vehicleZone["車両バス / ホスト側"]
    canfd["CAN-FD 車両信号<br/>(車速・ギア・HVAC)"]
    engine["VhalPropertyEngine<br/>(7 プロパティ / VUR / 範囲検証)"]
  end

  subgraph remotePath["Remote VHAL 経路 (Trout 模擬)"]
    grpcSvc["RemoteVehicleHalService<br/>(gRPC HTTP/2)"]
  end

  subgraph localPath["IN-PROC AIDL 模擬経路"]
    aidl["プロセス内直接呼出"]
  end

  subgraph aaosZone["AAOS ゲスト / CarService 境界"]
    pipe["PlatformPipeline<br/>(AaosVhalCarService / Stage B 無効)"]
  end

  canfd --> engine
  engine <-->|"remote_grpc"| grpcSvc
  grpcSvc --> pipe
  engine -->|"inproc_aidl"| aidl
  aidl --> pipe
```

### 3.3 配置図（PC 1 台上の実行配置と実車対応）

```mermaid id=vhal_dep layout=./README.lucivo-layout.json
flowchart TB
  subgraph host["Windows 10/11 (x64) Single PC / anl_engine"]
    subgraph hostBox["ホスト模擬層 (実車: Hypervisor Host / QNX)"]
      engMod["VhalPropertyEngine"]
      grpcMod["RemoteVehicleHalServiceImpl"]
    end
    subgraph guestBox["AAOS ゲスト模擬層 (実車: CarPropertyManager)"]
      adMod["VhalAdapter (IProtocolAdapter)"]
      profMod["PlatformPipeline (Stage B 二重適用抑止)"]
    end
    subgraph outBox["計測・出力 (work/runs/)"]
      agg["MetricsAggregator"]
      files["summary.json / metrics.csv / trace.pftrace"]
    end
  end

  engMod --> grpcMod
  grpcMod <--> adMod
  adMod --> profMod
  profMod --> agg
  agg --> files
```

### 3.4 パッケージ図（モジュール・OSS 依存）

```plantuml id=vhal_pkg layout=./README.lucivo-layout.json
@startuml
package "anl_adapter_grpc_vhal" as VhalPkg {
  component "VhalPropertyEngine (pure)" as PropEng
  component "VhalAdapter" as VhalAd
  component "RemoteVehicleHalServiceImpl" as RemoteSvc
  component "anl_proto_grpc_vhal_gen" as ProtoGen
}

package "anl_platform" as PlatPkg {
  component "PlatformPipeline" as PlatPipe
}

package "anl_gateway" as GwPkg {
  interface "IProtocolAdapter" as IProto
}

package "External OSS" as OssPkg {
  component "gRPC C++ 1.86.1 (Apache-2.0)" as GrpcLib
  component "Protobuf 7.37.1 (BSD-3)" as ProtoLib
}

VhalAd ..|> IProto
VhalAd --> PropEng
VhalAd --> RemoteSvc
VhalAd --> PlatPipe
RemoteSvc --> PropEng
RemoteSvc --> ProtoGen
ProtoGen --> GrpcLib
ProtoGen --> ProtoLib
@enduml
```
