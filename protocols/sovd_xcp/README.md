# ASAM SOVD / SOVD2UDS・XCP on Ethernet 単体リファレンス（Tier 2 診断・計測）

版: `0.1.0`  
対象モジュール: `engine/adapters/soa_diag_xcp/` / 標準ベンチマーク: `A-2`, `C-1`  
対応要求: `FR-001`〜`FR-004`, `FR-011`, `FR-012` / 対応設計: `ARC-PROTO-002`, `ARC-E2E-001`

## 1. 対象プロトコルと参照規格

| プロトコル / 層           | 参照規格・基盤                               | 本リファレンスの実装方式 |
| :------------------------ | :------------------------------------------- | :----------------------- |
| **ASAM SOVD + SOVD2UDS**  | ASAM SOVD 1.0 (REST / JSON) ＋ ISO 14229 UDS | `cpp-httplib 0.73.0` ＋ `glaze 9.1.0` 上に SOVD REST API（`/vehicle/v1/components`, `/data`, `/faults`, `/operations`）と UDS 変換ブリッジ（`DoipUdsGatewayAdapter` 連携）を実装 |
| **XCP on Ethernet (UDP)** | ASAM MCD-1 XCP 1.5                           | `vectorgrp/XCPlite V2.5.0`（`FetchContent` 組込）による XCP Slave ＋ UDP クライアント（`CONNECT`, `GET_STATUS`, `DAQ` イベント計測） |

## 2. 使い方（設定例とテスト実行）

```powershell
# L2 結合・契約テスト（XCP on Ethernet DAQ / SOVD2UDS）
ctest --preset windows-clang-cl-release -R "xcp_daq_test|dds_zenoh_contract_test" --output-on-failure

# A-2 標準ベンチマーク実行（制御ループ + XCP DAQ + 低優先 CAN 競合）
.\build\windows-clang-cl-release\bin\anl_engine.exe run --scenario scenarios/topologies/a2_ctrl_xcp_can_contention.json --out-dir work/runs/a2_demo
```

## 3. 4 種図解（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（SOVD2UDS 診断変換・XCP DAQ 計測）

```mermaid id=sovd_xcp_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Client as "SOVD / XCP クライアント"
  participant Bridge as "SovdUdsBridge (HTTP)"
  participant DoIP as "DoipUdsGatewayAdapter"
  participant XCP as "XcpliteAdapter (UDP)"

  alt SOVD -> SOVD2UDS -> DoIP/DoCAN/UDS
    Client->>Bridge: "GET /vehicle/v1/components/ecu1/data/vin [T0]"
    Bridge->>DoIP: "UDS 0x22 F1 90 (ReadDataByIdentifier) [T1->T3]"
    DoIP-->>Bridge: "UDS 0x62 F1 90 ... (正応答) / 0x7F NRC (異常系)"
    Bridge-->>Client: "HTTP 200 JSON (異常時は 403/404/422 変換) [T5]"
  else XCP on Ethernet (XCPlite V2.5.0)
    Client->>XCP: "UDP XCP CONNECT (0xFF) / GET_STATUS (0xFD)"
    XCP-->>Client: "RES (0xFF) + DAQ Event 計測パケット [T0->T5]"
  end
```

### 3.2 ネットワーク図（論理トポロジ・HTTP/UDP 境界）

```mermaid id=sovd_xcp_net layout=./README.lucivo-layout.json
flowchart LR
  subgraph diagClient["診断・適合ツール側 (127.0.0.1)"]
    sovdCli["SOVD HTTP Client<br/>REST / JSON"]
    xcpMaster["XCP Master (UDP)<br/>CONNECT / DAQ 受信"]
  end

  subgraph zcuZone["ZCU / HPC Gateway"]
    sovdSrv["SovdUdsBridge<br/>(cpp-httplib + glaze)"]
    doipGw["DoipUdsGatewayAdapter<br/>(DoIP + iso14229)"]
    xcpSlave["XCPlite V2.5.0 Slave<br/>(UDP Server + DAQ Queue)"]
  end

  subgraph busZone["車内 CAN バス"]
    vcan["VirtualCanBroker<br/>高優先制御 + 低優先競合"]
  end

  sovdCli <-->|"HTTP/1.1 Loopback"| sovdSrv
  sovdSrv <-->|"UDS PDU"| doipGw
  doipGw <-->|"DoCAN ISO-TP"| vcan
  xcpMaster <-->|"XCP on UDP"| xcpSlave
  vcan -->|"制御変数同期"| xcpSlave
```

### 3.3 配置図（PC 1 台上の実行配置と実車対応）

```mermaid id=sovd_xcp_dep layout=./README.lucivo-layout.json
flowchart TB
  subgraph pc["Windows 10/11 (x64) Single PC / anl_engine"]
    subgraph sovdBox["SOVD2UDS 層 (実車: HPC SOVD サーバ -> ZCU DoIP GW)"]
      sovdMod["SovdUdsBridge<br/>(cpp-httplib 0.73.0 + glaze 9.1.0)"]
    end
    subgraph xcpBox["XCP 計測層 (実車: 制御 ECU / ZCU XCPlite)"]
      xcpMod["XcpliteAdapter<br/>(Vector XCPlite V2.5.0)"]
    end
    subgraph profBox["プロファイリング出力 (work/runs/)"]
      agg["MetricsAggregator"]
      outFiles["summary.json / capture.pcapng / trace.pftrace"]
    end
  end

  sovdMod --> agg
  xcpMod --> agg
  agg --> outFiles
```

### 3.4 パッケージ図（モジュール・HAL・OSS 依存）

```plantuml id=sovd_xcp_pkg layout=./README.lucivo-layout.json
@startuml
package "anl_adapter_soa_diag_xcp" as Tier2Pkg {
  component "SovdUdsBridge" as SovdBr
  component "SovdUdsMapper" as SovdMap
  component "XcpliteAdapter" as XcpAd
}

package "anl_adapter_can_uds_doip" as Tier1Diag {
  component "DoipUdsGatewayAdapter" as DoipGw
}

package "External OSS" as OssPkg {
  component "cpp-httplib 0.73.0 (MIT)" as HttpLib
  component "glaze 9.1.0 (MIT)" as GlazeLib
  component "Vector XCPlite V2.5.0 (MIT)" as XcpLib
}

package "anl_gateway" as GwPkg {
  interface "IProtocolAdapter" as IProto
}

SovdBr ..|> IProto
XcpAd ..|> IProto
SovdBr --> SovdMap
SovdBr --> DoipGw
SovdBr --> HttpLib
SovdBr --> GlazeLib
XcpAd --> XcpLib
@enduml
```
