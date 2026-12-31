# CAN / FD / XL・ISO-TP / UDS・DoIP 単体リファレンス

版: `0.1.0`  
対象モジュール: `engine/adapters/can_uds_doip/` / 実行 CLI: `anl_proto_runner`  
対応要求: `FR-001`〜`FR-006` / 対応設計: `ARC-HAL-002`, `ARC-PROTO-001`

## 1. 対象プロトコルと参照規格

| 層・プロトコル        | 参照規格                               | 本リファレンスの実装方式                                       |
| :-------------------- | :------------------------------------- | :------------------------------------------------------------- |
| CAN / CAN FD / CAN XL | `ISO 11898-1/-2:2024`, `CiA 610〜613`  | `VirtualCanBroker`（小 ID 優先度キュー＋理論バス占有時間計算） |
| DoCAN (ISO-TP) + UDS  | `ISO 15765-2:2024`, `ISO 14229-1:2026` | `driftregion/iso14229 0.11.0`（単一 C/H 組込、`0.10.1+` 必須） |
| DoIP                  | `ISO 13400-2:2025`（第 3 版）          | `ITransportEndpoint` 上の自前最小実装（`0x0001`/`0x0004`/`0x0005`/`0x0006`/`0x8001`〜`0x8003`） |

### 模擬境界・対象外境界（`FR-005` / `ARC-CORE-003`）

- **本環境で検証する論理境界**: Classic (8 B) / FD (64 B, BRS) / XL (最大 2,048 B, SDT/VCID/SEC) のフレーム長検証、CAN ID 昇順調停、理論占有時間、ISO-TP マルチフレーム分割再構成、UDS セッション・SecurityAccess (`0x27`)・保護 DID (`0x0100`) 制御、DoIP 発見・ルーティング有効化・診断中継。
- **対象外（物理層・縮小規格）**: ワイヤード AND 1 ビット非破壊調停、スタッフビット、BRS 物理切替、Bus-Off 電気挙動、および縮小規格（`FlexRay`, `MOST`, `ADASIS v2`, `ROS 1`, `P802.3dh`）は新規プロトコル実装の対象外とする。

## 2. 使い方（`anl_proto_runner`）

```powershell
# 最短実行（設定例 YAML で DoIP → DoCAN / UDS 往復を実行し、成果物を保存）
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --config protocols/can_uds_doip/config.example.yaml --out-dir work/runs/doip_normal

# 異常系: ルーティング未有効化 SA（Negative ACK 0x02）
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol can_uds_doip --scenario unactivated_sa --out-dir work/runs/doip_unactivated

# 異常系: SecurityAccess 未解除のまま保護 DID 0x0100 へ書込（NRC 0x33）
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol can_uds_doip --scenario security_denied --out-dir work/runs/doip_sec_denied

# CAN / FD / XL 単体送出と .pcapng 出力
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol can_fd_xl --payload-bytes 64 --count 10 --out-dir work/runs/can_fd
```

出力アーティファクト（`--out-dir` 配下）:

- `capture.pcapng`: `LINKTYPE_CAN_SOCKETCAN` 形式（Wireshark で実デコード確認）
- `summary.json` / `metrics.csv`: 全体＋5 区間（`T1-T0`〜`T5-T4`）分位点・タイマー診断値
- `trace.pftrace`: Perfetto UI（`ui.perfetto.dev`）で確認可能な相関トレース

## 3. 4 種図解（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（初期化・発見・正常送受信・異常系・計測点）

```mermaid id=can_uds_doip_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Tester as "診断テスター (0x0E80)"
  participant GW as "DoIP エッジ GW (0x0100)"
  participant Bus as "VirtualCanBroker (DoCAN)"
  participant ECU as "仮想 ECU (UdsServerNode)"

  Tester->>GW: "UDP 0x0001 Vehicle ID Request [T0]"
  GW-->>Tester: "UDP 0x0004 Vehicle Announcement (VIN/LA)"
  Tester->>GW: "TCP 0x0005 Routing Activation Request"
  GW-->>Tester: "TCP 0x0006 Response (0x10 Success)"
  alt 正常系 (0x22 F190 VIN 読出)
    Tester->>GW: "TCP 0x8001 Diagnostic Message [T1]"
    GW->>Bus: "ISO-TP SF/FF/CF (0x7E0) [T2]"
    Bus->>ECU: "ID昇順調停・占有時間シリアライズ"
    ECU-->>Bus: "ISO-TP 0x62 F190... (0x7E8) [T3]"
    Bus-->>GW: "再構成完了"
    GW-->>Tester: "TCP 0x8001 応答 [T4->T5]"
  else 異常系 (未有効化 SA / 未認証 0x2E 0100)
    Tester->>GW: "TCP 0x8001 Diagnostic Message"
    GW-->>Tester: "0x8003 NACK (0x02) または NRC 0x33 / 0x35"
  end
```

### 3.2 ネットワーク図（論理トポロジ・ポート・仮想バス）

```mermaid id=can_uds_doip_net layout=./README.lucivo-layout.json
flowchart LR
  subgraph testerZone["外部診断機側 (127.0.0.10 / .11)"]
    tUdp["DoIP UDP Client<br/>発見 (0x0001/0x0004)"]
    tTcp["DoIP TCP Client<br/>診断 (0x0005/0x8001)"]
  end

  subgraph gwZone["エッジ GW (127.0.0.20 / .21)"]
    gUdp["DoIP UDP Server"]
    gTcp["DoIP TCP Server"]
    isoCli["UdsClientNode<br/>(iso14229 ISO-TP)"]
  end

  subgraph canZone["車内仮想 CAN バス"]
    vcan["VirtualCanBroker<br/>500 kbps / FD 2 Mbps"]
    ecu["UdsServerNode<br/>(0x7E0 RX / 0x7E8 TX / 0x7DF Func)"]
  end

  tUdp -->|"UDP Loopback"| gUdp
  tTcp <-->|"TCP Loopback"| gTcp
  gTcp <-->|"Signal / UDS PDU"| isoCli
  isoCli <-->|"0x7E0 / 0x7E8"| vcan
  vcan <-->|"DoCAN Frames"| ecu
```

### 3.3 配置図（PC 1 台上の実行配置と実車対応）

```mermaid id=can_uds_doip_dep layout=./README.lucivo-layout.json
flowchart TB
  subgraph pc["Windows 10/11 (x64) Single PC / anl_proto_runner.exe"]
    subgraph procA["アダプタ層 (実車: 外部テスター + CGW/ZCU)"]
      doipMod["DoipUdsGatewayAdapter<br/>(doip_codec + WinSock2)"]
    end
    subgraph procB["仮想バス・ECU 層 (実車: CAN バス + ボディ/制御 ECU)"]
      vcanMod["VirtualCanBroker<br/>+ PcapngCanWriter"]
      udsMod["UdsServerNode / UdsClientNode<br/>(iso14229 0.11.0)"]
    end
    subgraph procC["計測・成果物 (work/runs/)"]
      agg["MetricsAggregator<br/>(HdrHistogram_c)"]
      outFiles["capture.pcapng<br/>summary.json / trace.pftrace"]
    end
  end

  doipMod <-->|"TCP/UDP 127.0.0.x"| udsMod
  udsMod <-->|"ICanTransport"| vcanMod
  vcanMod --> outFiles
  doipMod --> agg
  agg --> outFiles
```

### 3.4 パッケージ図（モジュール・HAL・OSS 依存）

```plantuml id=can_uds_doip_pkg layout=./README.lucivo-layout.json
@startuml
package "anl_adapter_can_uds_doip" as AdaptPkg {
  component "DoipUdsGatewayAdapter" as DoipAd
  component "CanBusAdapter" as CanAd
  component "doip_codec" as Codec
  component "uds_isotp_node" as UdsNode
}

package "anl_gateway" as GwPkg {
  interface "IProtocolAdapter" as IProto
  component "ProtocolAdapterRegistry" as Reg
}

package "anl_transport" as HalPkg {
  interface "ICanTransport" as ICan
  interface "ITransportEndpoint" as ITrans
  component "VirtualCanBroker" as VCan
}

package "External OSS" as OssPkg {
  component "iso14229 0.11.0 (MIT)" as IsoLib
}

package "anl_profiling" as ProfPkg {
  component "MetricsAggregator" as Agg
}

DoipAd ..|> IProto
CanAd ..|> IProto
Reg --> IProto
DoipAd --> Codec
DoipAd --> UdsNode
DoipAd --> ITrans
CanAd --> VCan
UdsNode --> ICan
UdsNode --> IsoLib
VCan ..|> ICan
DoipAd --> Agg
@enduml
```
