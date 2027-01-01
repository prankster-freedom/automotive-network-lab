# COVESA VSS / gRPC Databroker（`grpc_vss`）リファレンス

版: `0.2.0`  
対象モジュール: `engine/adapters/grpc_vhal/` / 標準ベンチマーク: `B-2`, `C-2`  
対応要求: `FR-001`〜`FR-005`, `FR-012` / 対応設計: `ARC-CORE-003`, `ARC-PROTO-003`

## 1. 対象プロトコルと参照規格

| プロトコル / 仕様         | 参照規格・基盤                                         | 本リファレンスの実装方式 |
| :------------------------ | :----------------------------------------------------- | :----------------------- |
| **gRPC (HTTP/2)**         | gRPC C++ `1.86.1`（`vcpkg` `grpc-vhal` 機能）          | `127.0.0.1:0` 非特権ループバック上の実 HTTP/2 + `InsecureServerCredentials` 通信 |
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

### 1.2 ワイヤ構造・ヘッダオーバーヘッドと RPC モード比較

gRPC は HTTP/2 ストリーム多重化（単一 TCP 接続上の複数仮想ストリーム）と Protobuf バイナリ符号化を組み合わせます。単発の `Unary` 呼び出しでは毎回の `HEADERS` + `DATA` + `TRAILERS` 往復が支配的になる一方、`Server-Stream` / `Client-Stream` ではストリーム確立後に 9 B HTTP/2 DATA ヘッダ＋5 B gRPC Length-Prefixed Prefix のみで連続送信できるため、高頻度テレメトリの効率が大きく改善します。

| 層 / 要素                | 典型サイズ / 構成                                  | 遅延・効率への影響         |
| :----------------------- | :------------------------------------------------- | :------------------------- |
| TCP / IPv4 ループバック  | 40 B（IP 20 B + TCP 20 B）                         | 単一 TCP 接続を多重化共有（TCP パケットロス時は HTTP/2 全ストリーム HoL） |
| HTTP/2 Frame Header      | 9 B（Length 24b, Type 8b, Flags 8b, StreamID 31b） | 1 ストリーム内で複数 DATA フレームへ自動分割（既定 max frame 16 KiB） |
| HPACK Headers / Trailers | 初回 ~60〜120 B、2 回目以降数 B（動的テーブル）    | `:path`, `grpc-timeout`, `grpc-status` を圧縮伝送 |
| gRPC Message Prefix      | 5 B（Compressed-Flag 1 B + Message-Length 4 B）    | メッセージ境界フレーミング |
| Protobuf Payload         | Varint Tag + Length-Delimited 値                   | JSON 比較で 30〜60% 軽量・スキーマ進化（後方互換）に強い |

### 1.3 6 境界（`T0〜T5`）計測ポイント対応表

| 区間      | 境界の意味（`grpc_vss` 固有）                               | 主な変動要因                                          |
| :-------- | :---------------------------------------------------------- | :---------------------------------------------------- |
| `T0 → T1` | Protobuf シリアライズ〜HTTP/2 `DATA` 送信〜サーバー着信     | ペイロード長、Unary vs Streaming のヘッダ往復有無     |
| `T1 → T2` | サーバー受信キュー・HTTP/2 フロー制御・デシリアライズ       | 同時ストリーム数、ウィンドウ更新（`WINDOW_UPDATE`）   |
| `T2 → T3` | Databroker ルーティング・権限チェック（`Actuate` 保護判定） | VSS パス照合・読み取り専用拒否（`PERMISSION_DENIED`） |
| `T3 → T4` | 応答 Protobuf 構築・ストリーム書込・IPC 転送（`AaosVhal` 併用時） | `LargeParcelable` / Binder 境界、シリアライズコピー量 |
| `T4 → T5` | クライアント完了キュー起床・アプリコールバック到達          | スレッドプール競合、`DEADLINE_EXCEEDED` タイムアウト監視 |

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

## 3. 4 種図解＋フレーム構造図（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（Unary / Server-Stream / Client-Stream / 異常系）

```mermaid id=grpc_vss_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Client as "GrpcVssAdapter (Client)"
  participant Channel as "HTTP/2 Loopback Channel"
  participant Server as "VssDatabrokerServiceImpl"

  alt Unary (PublishValue -> GetValue)
    Client->>Channel: "HEADERS + DATA (PublishValue, grpc-timeout) [T0]"
    Channel->>Server: "Protobuf Decode + Store Update [T1->T2]"
    Server-->>Client: "OK + TRAILERS (grpc-status=0) [T3->T5]"
  else Server-Streaming (SubscribeSignals)
    Client->>Channel: "SubscribeSignals (vss_paths, interval) [T0]"
    loop 連続信号配信
      Server-->>Channel: "DATA Frame (5B Prefix + VssSignalValue) [T1]"
      Channel-->>Client: "OnRead コールバック到達 [T4->T5]"
    end
  else Client-Streaming (PushSignalStream)
    loop バッチアップロード
      Client->>Channel: "DATA Frame (VssSignalValue x N) [T0->T1]"
    end
    Client->>Server: "HALF_CLOSE (END_STREAM)"
    Server-->>Client: "PushSummary (count, total_bytes) [T5]"
  else 異常系 (deadline_exceeded / permission_denied / unavailable)
    Client->>Channel: "Actuate(Vehicle.Speed) または低 deadline RPC"
    Server--xClient: "PERMISSION_DENIED / DEADLINE_EXCEEDED / UNAVAILABLE"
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
    stub["GrpcVssAdapter Stub<br/>(unary / server_stream / client_stream)"]
  end

  subgraph v2cZone["V2C 比較経路 (C-2)"]
    mqtt["VssUprotocolMqttAdapter<br/>(MQTT 5.0)"]
  end

  vhal -->|"VSS Signal"| broker
  broker <-->|"gRPC HTTP/2 127.0.0.1:0"| stub
  broker -->|"V2C 比較対象"| mqtt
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
      agg["MetricsAggregator (HdrHistogram + CCDF)"]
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

package "External OSS (vcpkg grpc-vhal)" as OssPkg {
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

### 3.5 HTTP/2 + gRPC Length-Prefixed フレーム構造図

```mermaid id=grpc_vss_frame layout=./README.lucivo-layout.json
flowchart LR
  subgraph wireFrame["gRPC over HTTP/2 ワイヤ構造"]
    tcp["IP/TCP Header<br/>40 B"]
    h2["HTTP/2 Frame Header<br/>9 B (Type=DATA, StreamID)"]
    gpref["gRPC Prefix<br/>5 B (Comp 1B + Len 4B)"]
    pbuf["Protobuf VssSignalValue<br/>vss_path + timestamp_ns + payload"]
    trail["HTTP/2 TRAILERS<br/>grpc-status / grpc-message"]
  end

  tcp --> h2 --> gpref --> pbuf --> trail
```
