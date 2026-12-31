# COVESA VSS / gRPC Databroker（`grpc_vss`）リファレンス

版: `0.1.0`  
対象モジュール: `engine/adapters/grpc_vhal/` / 標準ベンチマーク: `B-2`, `C-2`  
対応要求: `FR-001`〜`FR-005`, `FR-012` / 対応設計: `ARC-CORE-003`, `ARC-PROTO-003`

## 1. 対象プロトコルと参照規格

| プロトコル / 仕様         | 参照規格・基盤                                         | 本リファレンスの実装方式 |
| :------------------------ | :----------------------------------------------------- | :----------------------- |
| **gRPC (HTTP/2)**         | gRPC C++ `1.86.1`（`vcpkg` `grpc_vhal` 機能）          | `127.0.0.1:0` 非特権ループバック上の実 HTTP/2 + `InsecureServerCredentials` 通信 |
| **Protocol Buffers**      | Protobuf `7.37.1` (`automotive_vss_vhal.proto`)        | `protobuf::protoc` + `gRPC::grpc_cpp_plugin` による C++ スタブ生成 |
| **COVESA VSS Databroker** | COVESA VSS 4.x / Eclipse Kuksa.val v2 互換サービス契約 | `VssDatabrokerService`: `PublishValue` / `GetValue` / `SubscribeSignals` / `PushSignalStream` / `Actuate` |

### 1.1 対応 RPC モードと異常系シナリオ

| 分類       | 値                  | 説明                                                                            |
| :--------- | :------------------ | :------------------------------------------------------------------------------ |
| RPC モード | `unary`             | `PublishValue` → `GetValue` 往復でペイロード一致と RTT を計測                   |
| RPC モード | `server_stream`     | `SubscribeSignals` の Server-Streaming で連続イベントを受信                     |
| RPC モード | `client_stream`     | `PushSignalStream` の Client-Streaming で一括アップロード件数・バイト数を検証   |
| 異常系     | `deadline_exceeded` | サーバー遅延注入により `DEADLINE_EXCEEDED` を誘発してエラー検出を確認           |
| 異常系     | `permission_denied` | 読み取り専用パス（`Vehicle.Speed`）への `Actuate` で `PERMISSION_DENIED` を確認 |
| 異常系     | `unavailable`       | 未起動ポート接続により `UNAVAILABLE` を確実に返すことを確認                     |

## 2. 使い方（テスト・CLI 実行）

```powershell
# L2 実 gRPC 結合テスト
ctest --preset windows-clang-cl-release -R grpc_vhal_test --output-on-failure

# 単体プロトコルランナー実行（server_stream / unary / client_stream / 異常系）
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol grpc_vss --mode server_stream --count 12 --payload-bytes 128
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol grpc_vss --mode unary --count 8
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol grpc_vss --mode client_stream --count 10
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol grpc_vss --scenario-mode deadline_exceeded

# C-2 拡張ベンチマーク（VSS gRPC vs MQTT 5.0 比較）
.\build\windows-clang-cl-release\bin\anl_engine.exe run --scenario scenarios/topologies/c2_vss_grpc_mqtt_v2c.json --out-dir work/runs/c2_grpc_demo
```

## 3. 4 種図解（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（Unary / Server-Streaming / 異常系）

```mermaid id=grpc_vss_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Client as "GrpcVssAdapter (Client)"
  participant Channel as "HTTP/2 Loopback Channel"
  participant Server as "VssDatabrokerServiceImpl"

  Client->>Channel: "PublishValue / SubscribeSignals (deadline) [T0]"
  Channel->>Server: "Protobuf Frame (127.0.0.1:0) [T1]"
  alt normal
    Server-->>Client: "OK / VssSignalValue Stream [T1->T5]"
  else deadline_exceeded
    Server--xClient: "CANCELLED / Client DEADLINE_EXCEEDED"
  else permission_denied (Actuate Vehicle.Speed)
    Server--xClient: "PERMISSION_DENIED"
  end
```

### 3.2 ネットワーク図（VSS Databroker と V2C 連携）

```mermaid id=grpc_vss_net layout=./README.lucivo-layout.json
flowchart LR
  subgraph vehicleZone["車内 SDV ゾーン"]
    vhal["Remote VHAL / CAN-FD"]
    broker["VssDatabrokerService<br/>(gRPC HTTP/2)"]
  end

  subgraph clientZone["購読クライアント"]
    stub["GrpcVssAdapter Stub<br/>(unary / stream)"]
  end

  subgraph v2cZone["V2C 比較経路 (C-2)"]
    mqtt["VssUprotocolMqttAdapter<br/>(MQTT 5.0)"]
  end

  vhal -->|"VSS Signal"| broker
  broker <-->|"gRPC 127.0.0.1:0"| stub
  broker -->|"比較対象"| mqtt
```

### 3.3 配置図（PC 1 台上の実行配置と実車対応）

```mermaid id=grpc_vss_dep layout=./README.lucivo-layout.json
flowchart TB
  subgraph host["Windows 10/11 (x64) Single PC / anl_engine"]
    subgraph protoGen["生成コード層 (CMake Build)"]
      pb["automotive_vss_vhal.pb / .grpc.pb"]
    end
    subgraph grpcBox["gRPC プロセス内ループバック (実車: HPC ↔ IVI / TCU)"]
      srv["VssDatabrokerServiceImpl (ephemeral port)"]
      cli["GrpcVssAdapter (IProtocolAdapter)"]
    end
    subgraph metricsBox["計測・出力 (work/runs/)"]
      agg["MetricsAggregator"]
      outFiles["summary.json / metrics.csv / trace.pftrace"]
    end
  end

  pb --> srv
  pb --> cli
  cli <--> srv
  cli --> agg
  agg --> outFiles
```

### 3.4 パッケージ図（モジュール・OSS 依存）

```plantuml id=grpc_vss_pkg layout=./README.lucivo-layout.json
@startuml
package "anl_adapter_grpc_vhal" as GrpcPkg {
  component "GrpcVssAdapter" as GrpcAd
  component "VssDatabrokerServiceImpl" as SvcImpl
  component "anl_proto_grpc_vhal_gen" as ProtoGen
}

package "External OSS (vcpkg grpc_vhal)" as OssPkg {
  component "gRPC C++ 1.86.1 (Apache-2.0)" as GrpcLib
  component "Protobuf 7.37.1 (BSD-3)" as ProtoLib
}

package "anl_gateway" as GwPkg {
  interface "IProtocolAdapter" as IProto
}

GrpcAd ..|> IProto
GrpcAd --> SvcImpl
GrpcAd --> ProtoGen
SvcImpl --> ProtoGen
ProtoGen --> GrpcLib
ProtoGen --> ProtoLib
@enduml
```
