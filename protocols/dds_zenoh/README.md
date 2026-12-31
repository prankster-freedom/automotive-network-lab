# Fast DDS・Eclipse Zenoh 単体リファレンス（Tier 2 SOA）

版: `0.1.0`  
対象モジュール: `engine/adapters/soa_diag_xcp/` / 標準ベンチマーク: `B-1`  
対応要求: `FR-001`〜`FR-004`, `FR-011`, `FR-012` / 対応設計: `ARC-PROTO-002`, `ARC-E2E-001`

## 1. 対象プロトコルと参照規格

| プロトコル / 層   | 参照規格・基盤          | 本リファレンスの実装方式 |
| :---------------- | :---------------------- | :----------------------- |
| **DDS / RTPS**    | OMG DDS 1.4 / RTPS 2.5  | `eProsima/Fast-DDS 3.6.3`（vcpkg 標準、`DataWriter` / `DataReader` + `fastcdr` シリアライズ、Reliable / BestEffort QoS 切替） |
| **Eclipse Zenoh** | Zenoh 1.x Wire Protocol | `eclipse-zenoh/zenoh-c 1.10.2` 公式 `windows-msvc` バイナリ ＋ `zenoh-cpp 1.10.2`（Peer-to-Peer Pub/Sub・Queryable、Rust ツールチェーン不要） |

### 比較設計の着目点（`B-1`: ADASIS v3 道路線形＋ego 座標系配信）

- **SOME/IP (`vsomeip`) vs Fast DDS vs Zenoh**: 1 KB 級の道路線形（Horizon Path / Curvature / Slope / Ego Position）を同一トラフィック・同一シードで配信し、発見・接続オーバヘッド、Reliable / BestEffort のテール遅延差、およびヘッダ効率を横並び比較する。
- **対象外（`FR-005`）**: ADASIS v2（CAN レガシー）や ROS 1 は新規プロトコル実装の対象外とする。

## 2. 使い方（設定例とテスト実行）

```powershell
# L2 結合・契約テスト（Fast DDS 3.6.3 + Zenoh 1.10.2 + SOVD2UDS）
ctest --preset windows-clang-cl-release -R dds_zenoh_contract_test --output-on-failure

# B-1 標準ベンチマーク実行（ヘッドレス CLI）
.\build\windows-clang-cl-release\bin\anl_engine.exe run --scenario scenarios/topologies/b1_adasis_someip_dds_zenoh.json --out-dir work/runs/b1_demo
```

## 3. 4 種図解（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（発見・Pub/Sub 疎通・異常系・6 境界計測点）

```mermaid id=dds_zenoh_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Prov as "ADASIS v3 Provider"
  participant DDS as "FastDDSAdapter (RTPS)"
  participant Zen as "ZenohAdapter (Peer)"
  participant Sub as "Cockpit / ADAS HPC"

  Prov->>DDS: "DomainParticipant / Topic 生成"
  DDS-->>Sub: "SPDP / SEDP エンドポイント発見"
  alt 正常系 (Fast DDS Reliable / BestEffort)
    Prov->>DDS: "Publish(SignalEnvelope) [T0]"
    DDS->>Sub: "RTPS DATA (fastcdr) [T1->T5]"
  else 異常系 (Subscriber 未接続タイムアウト)
    Prov->>DDS: "Publish(timeout_ms 超過)"
    DDS-->>Prov: "timed_out = true 記録"
  end

  Prov->>Zen: "Session::open(peer) / Publisher 宣言"
  Zen->>Sub: "put(keyexpr, payload) [T0->T5]"
  Sub-->>Zen: "Subscriber コールバック受信・6 境界記録"
```

### 3.2 ネットワーク図（論理トポロジ・ドメイン・キー空間）

```mermaid id=dds_zenoh_net layout=./README.lucivo-layout.json
flowchart LR
  subgraph pubZone["ADASIS v3 Provider (127.0.0.1)"]
    ddsPub["FastDDS DataWriter<br/>Topic: anl/adasis/horizon"]
    zenPub["Zenoh Publisher<br/>Key: anl/adasis/horizon"]
  end

  subgraph busZone["ローカルループバック / 共有空間"]
    rtps["RTPS UDPv4 (Domain ID 分離)"]
    zenNet["Zenoh Peer Session (TCP/UDP 127.0.0.1)"]
  end

  subgraph subZone["Cockpit / ADAS HPC"]
    ddsSub["FastDDS DataReader<br/>Reliable / BestEffort QoS"]
    zenSub["Zenoh Subscriber<br/>KeyExpr Wildcard"]
  end

  ddsPub -->|"RTPS DATA"| rtps
  rtps -->|"CDR Payload"| ddsSub
  zenPub -->|"Zenoh Frame"| zenNet
  zenNet -->|"Zero-Copy Slice"| zenSub
```

### 3.3 配置図（PC 1 台上の実行配置と実車対応）

```mermaid id=dds_zenoh_dep layout=./README.lucivo-layout.json
flowchart TB
  subgraph pc["Windows 10/11 (x64) Single PC / anl_engine"]
    subgraph ddsProc["DDS 空間 (実車: ADAS SoC / HPC 間)"]
      fdds["FastDdsAdapter<br/>(eProsima Fast-DDS 3.6.3)"]
    end
    subgraph zenProc["Zenoh 空間 (実車: ZCU - HPC - V2C 統一ファブリック)"]
      zenMod["ZenohAdapter<br/>(zenoh-c / zenoh-cpp 1.10.2)"]
    end
    subgraph profProc["共通プロファイリング (work/runs/)"]
      agg["MetricsAggregator<br/>(HdrHistogram_c)"]
      arts["summary.json / metrics.csv / trace.pftrace"]
    end
  end

  fdds -->|"TraceTimestamps"| agg
  zenMod -->|"TraceTimestamps"| agg
  agg --> arts
```

### 3.4 パッケージ図（モジュール・HAL・OSS 依存）

```plantuml id=dds_zenoh_pkg layout=./README.lucivo-layout.json
@startuml
package "anl_adapter_soa_diag_xcp" as Tier2Pkg {
  component "FastDdsAdapter" as DdsAd
  component "ZenohAdapter" as ZenAd
  component "AdasisHorizonCodec" as AdasisCodec
}

package "anl_gateway" as GwPkg {
  interface "IProtocolAdapter" as IProto
  component "ProtocolAdapterRegistry" as Reg
}

package "External OSS" as OssPkg {
  component "eProsima Fast-DDS 3.6.3 (Apache-2.0)" as FastDdsLib
  component "Eclipse zenoh-c / cpp 1.10.2 (EPL-2.0 / Apache-2.0)" as ZenohLib
}

package "anl_profiling" as ProfPkg {
  component "MetricsAggregator" as Agg
}

DdsAd ..|> IProto
ZenAd ..|> IProto
Reg --> IProto
DdsAd --> FastDdsLib
ZenAd --> ZenohLib
DdsAd --> AdasisCodec
ZenAd --> AdasisCodec
DdsAd --> Agg
ZenAd --> Agg
@enduml
```
