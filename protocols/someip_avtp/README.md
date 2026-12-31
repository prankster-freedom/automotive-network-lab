# SOME/IP (vsomeip)・AVTP / IEEE 1722-2025 ACF 単体リファレンス

版: `0.1.0`  
対象モジュール: `engine/adapters/someip_avtp/` / 実行 CLI: `anl_proto_runner`  
対応要求: `FR-001`〜`FR-005` / 対応設計: `ARC-PROTO-001`, `ARC-BUILD-003`

## 1. 対象プロトコルと参照規格

| 層・プロトコル    | 参照規格          | 本リファレンスの実装方式 |
| :---------------- | :---------------- | :----------------------- |
| SOME/IP + SD + TP | `AUTOSAR SOME/IP` | `COVESA/vsomeip 3.8.0`（**UDP+SOME/IP-TP 有効構成** と **TCP 構成** の双方を切替計測） |
| AVTP / ACF over UDP | `IEEE Std 1722-2025` | `COVESA/Open1722 v0.9.8`（`Avtp_Udp_t`＋NTSCF 即時／TSCF バッチ集約＋ACF-CAN/CAN-XL） |

### 模擬境界・既知制約・論文前提差（`ARC-BUILD-003` / `FR-005`）

- **SOME/IP-TP 前提差の注記**: 先行論文 `arXiv:2505.02734` では `vsomeip` は SOME/IP-TP 非実装と記載されたが、一次ソース `3.8.0` には `tp.hpp` / `tp_reassembler.hpp` が実装済であり、設定キー `"someip-tp"` と `"max-payload-size-unreliable"` を指定することで UDP 上での大容量分割・再構成が動作する。本リファレンスは UDP+TP と TCP の双方を同一条件で評価可能とする。
- **Windows `clang-cl` 動作制約**: Windows 版 `vsomeip` は `-DBOOST_ASIO_DISABLE_IOCP`（`select` ベース）でビルドされるため、Linux `epoll` 実機環境とは高接続数時のテール遅延特性が異なる。性能結果を比較する際は本制約を注記すること。
- **対象外**: NIC HW PTP (`802.1AS`) / HW 時間ゲート (`Qbv`) / L2 Preemption (`Qbu`) の物理再現、および縮小規格（`FlexRay`, `MOST`, `ADASIS v2`, `ROS 1`, `P802.3dh`）は対象外とする。

## 2. 使い方（`anl_proto_runner`）

```powershell
# SOME/IP: UDP + SOME/IP-TP 有効構成（4,096 B 分割・再構成）
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --config protocols/someip_avtp/config.example.yaml --out-dir work/runs/someip_udp_tp

# SOME/IP: TCP 構成へ切替（コード再ビルド不要）
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol someip --mode tcp --payload-bytes 4096 --count 3 --out-dir work/runs/someip_tcp

# SOME/IP: 異常系（サービス未起動タイムアウト）
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol someip --mode udp_tp --scenario service_unavailable --out-dir work/runs/someip_timeout

# AVTP / IEEE 1722-2025: NTSCF 即時 vs TSCF 集約
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol avtp_1722 --mode ntscf --payload-bytes 64 --count 8 --out-dir work/runs/avtp_ntscf
.\build\windows-clang-cl-release\bin\anl_proto_runner.exe --protocol avtp_1722 --mode tscf --payload-bytes 64 --count 8 --out-dir work/runs/avtp_tscf
```

## 3. 4 種図解（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（初期化・発見・正常送受信・異常系・計測点）

```mermaid id=someip_avtp_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Client as "SOME/IP Client / AVTP TX"
  participant Stack as "vsomeip 3.8.0 / Open1722"
  participant Net as "Loopback UDP / TCP"
  participant Service as "SOME/IP Service / AVTP RX"

  Client->>Stack: "offer/request_service (または ACF 投入)"
  Stack-->>Client: "Service Available"
  alt 正常系: UDP + SOME/IP-TP (4,096 B)
    Client->>Stack: "REQUEST (4,096 B) [T0]"
    Stack->>Net: "TP セグメント分割 (1,392 B 単位)"
    Net->>Service: "再構成・受信通知 [T1]"
    Service-->>Stack: "RESPONSE (4,096 B) [T3]"
    Stack-->>Client: "再構成・応答受信 [T4->T5]"
  else 正常系: AVTP TSCF バッチ集約
    Client->>Stack: "CAN FD/XL x N フレーム投入 [T0]"
    Stack->>Net: "Avtp_Udp_t + TSCF 1 パケット送出"
    Net->>Service: "復号・シーケンス欠番検査 [T1->T5]"
  else 異常系: サービス未起動 / 切り詰めパケット
    Client->>Stack: "REQUEST / 不正 AVTP フレーム"
    Stack-->>Client: "タイムアウト / AvtpDecodeStatus::kTruncated"
  end
```

### 3.2 ネットワーク図（論理トポロジ・スタック・ポート）

```mermaid id=someip_avtp_net layout=./README.lucivo-layout.json
flowchart LR
  subgraph txZone["送信側 / ZCU (127.0.0.10)"]
    sipCli["vsomeip Client<br/>(UDP+TP / TCP)"]
    avtpTx["Open1722UdpAdapter TX<br/>(NTSCF / TSCF)"]
  end

  subgraph ethZone["車載 Ethernet 模擬 (Loopback)"]
    udpPath["UDP 30509 / Ephemeral<br/>(SOME/IP-TP / AVTP-UDP)"]
    tcpPath["TCP 30509<br/>(SOME/IP Reliable)"]
  end

  subgraph rxZone["受信側 / Central HPC (127.0.0.20)"]
    sipSvc["vsomeip Service<br/>(0x4545 / 0x0421)"]
    avtpRx["Open1722UdpAdapter RX<br/>(ACF-CAN / CAN-XL 復号)"]
  end

  sipCli <-->|"UDP+TP"| udpPath
  sipCli <-->|"TCP"| tcpPath
  udpPath <-->|"Service Call"| sipSvc
  tcpPath <-->|"Service Call"| sipSvc
  avtpTx -->|"Avtp_Udp_t"| udpPath
  udpPath -->|"ACF Frames"| avtpRx
```

### 3.3 配置図（PC 1 台上の実行配置と実車対応）

```mermaid id=someip_avtp_dep layout=./README.lucivo-layout.json
flowchart TB
  subgraph pc["Windows 10/11 (x64) Single PC / anl_proto_runner.exe"]
    subgraph sipProc["SOME/IP 層 (実車: ZCU <-> Central HPC)"]
      vsDll["vsomeip3.dll (v3.8.0)<br/>BOOST_ASIO_DISABLE_IOCP (select)"]
      vsCfg["vsomeip_config.json<br/>(someip-tp / reliable 動的生成)"]
    end
    subgraph avtpProc["AVTP 層 (実車: ZCU ゲートウェイ幹線)"]
      codec["avtp_acf_codec<br/>(Open1722 v0.9.8)"]
      udpEp["ITransportEndpoint<br/>(WinSock2 + FaultInjectionQueue)"]
    end
    subgraph outProc["計測・出力 (work/runs/)"]
      agg["MetricsAggregator<br/>(HdrHistogram_c)"]
      files["summary.json / metrics.csv<br/>trace.pftrace"]
    end
  end

  vsCfg --> vsDll
  codec --> udpEp
  vsDll --> agg
  udpEp --> agg
  agg --> files
```

### 3.4 パッケージ図（モジュール・HAL・OSS 依存）

```plantuml id=someip_avtp_pkg layout=./README.lucivo-layout.json
@startuml
package "anl_adapter_someip_avtp" as SaPkg {
  component "VsomeipAdapter" as VsAd
  component "Open1722UdpAdapter" as AvAd
  component "avtp_acf_codec" as AvCodec
}

package "anl_gateway" as GwPkg {
  interface "IProtocolAdapter" as IProto
  component "ProtocolAdapterRegistry" as Reg
}

package "anl_transport" as HalPkg {
  interface "ITransportEndpoint" as ITrans
  component "FaultInjectionQueue" as FaultQ
}

package "External OSS" as OssPkg {
  component "vsomeip 3.8.0 (MPL-2.0)" as VsLib
  component "Open1722 v0.9.8 (BSD-3-Clause)" as O17Lib
  component "Boost 1.92.0 (vcpkg)" as BoostLib
}

package "anl_profiling" as ProfPkg {
  component "MetricsAggregator" as Agg
}

VsAd ..|> IProto
AvAd ..|> IProto
Reg --> IProto
VsAd --> VsLib
VsLib --> BoostLib
AvAd --> AvCodec
AvCodec --> O17Lib
AvAd --> ITrans
AvAd --> FaultQ
VsAd --> Agg
AvAd --> Agg
@enduml
```
