# SOME/IP (vsomeip)・AVTP / IEEE 1722-2025 ACF 単体リファレンス

版: `0.2.0`  
対象モジュール: `engine/adapters/someip_avtp/` / 実行 CLI: `anl_proto_runner`  
対応要求: `FR-001`〜`FR-005` / 対応設計: `ARC-PROTO-001`, `ARC-BUILD-003`

## 1. 対象プロトコルと参照規格

| 層・プロトコル    | 参照規格          | 本リファレンスの実装方式 |
| :---------------- | :---------------- | :----------------------- |
| SOME/IP + SD + TP | `AUTOSAR SOME/IP` | `COVESA/vsomeip 3.8.0`（**UDP+SOME/IP-TP 有効構成** と **TCP 構成** の双方を切替計測） |
| AVTP / ACF over UDP | `IEEE Std 1722-2025` | `COVESA/Open1722 v0.9.8`（`Avtp_Udp_t`＋NTSCF 即時／TSCF バッチ集約＋ACF-CAN/CAN-XL） |

### 1.1 模擬境界・既知制約・論文前提差（`ARC-BUILD-003` / `FR-005`）

- **SOME/IP-TP 前提差の注記**: 先行論文 `arXiv:2505.02734` では `vsomeip` は SOME/IP-TP 非実装と記載されたが、一次ソース `3.8.0` には `tp.hpp` / `tp_reassembler.hpp` が実装済であり、設定キー `"someip-tp"` と `"max-payload-size-unreliable"` を指定することで UDP 上での大容量分割・再構成が動作する。本リファレンスは UDP+TP と TCP の双方を同一条件で評価可能とする。
- **Windows `clang-cl` 動作制約**: Windows 版 `vsomeip` は `-DBOOST_ASIO_DISABLE_IOCP`（`select` ベース）でビルドされるため、Linux `epoll` 実機環境とは高接続数時のテール遅延特性が異なる。性能結果を比較する際は本制約を注記すること。
- **対象外**: NIC HW PTP (`802.1AS`) / HW 時間ゲート (`Qbv`) / L2 Preemption (`Qbu`) の物理再現、および縮小規格（`FlexRay`, `MOST`, `ADASIS v2`, `ROS 1`, `P802.3dh`）は対象外とする。

### 1.2 ワイヤ構造・UDP+TP vs TCP・NTSCF vs TSCF 比較

| 方式                      | ヘッダ構成                     | 大容量 / 高頻度時の振る舞い・トレードオフ |
| :------------------------ | :----------------------------- | :---------------------------------------- |
| **SOME/IP over UDP + TP** | IP/UDP (28 B) + SOME/IP (16 B) + **TP Header (4 B)** | 1,392 B 単位（16 B 境界）へ分割送信。パケットロス時は当該 TP メッセージのみ破棄し後続の HoL ブロッキングを回避 |
| **SOME/IP over TCP**      | IP/TCP (40 B) + SOME/IP (16 B) | 信頼性・順序保証あり。ロス発生時は TCP 再送完了まで同一接続の後続 RPC / Event が HoL 遅延 |
| **AVTP NTSCF (即時送出)** | IP/UDP (28 B) + `Avtp_Udp_t` (8 B) + NTSCF (12 B) + ACF | CAN フレーム 1 件ごとに即時送出。片道遅延最小だがパケット数・ヘッダ比率が高い |
| **AVTP TSCF (バッチ集約)** | IP/UDP (28 B) + `Avtp_Udp_t` (8 B) + TSCF (24 B) + ACF×N | 複数 CAN FD/XL フレームを 1 UDP へ集約。ヘッダ効率が高いがバッチ待機遅延が増加 |

### 1.3 6 境界（`T0〜T5`）計測ポイント対応表

| 区間      | 境界の意味（`someip_avtp` 固有）                           | 主な変動要因                           |
| :-------- | :--------------------------------------------------------- | :------------------------------------- |
| `T0 → T1` | SOME/IP-TP 分割（または AVTP ACF 梱包）〜UDP/TCP ループバック着信 | セグメント数（例: 4,096 B → 3 分割）、TCP 再送・HoL 待ち |
| `T1 → T2` | `vsomeip` `select` ループ起床・`tp_reassembler` 再構成完了 | 分割セグメント欠損タイムアウト、Windows `select` 制約 |
| `T2 → T3` | ZCU ゲートウェイでの信号変換・AVTP バッチ解除（TSCF 窓）   | TSCF 集約窓サイズ、CAN ⇔ SOME/IP マッピング処理 |
| `T3 → T4` | Service メソッド処理・応答 SOME/IP-TP 分割・IPC 受け渡し   | ペイロード長、Platform Profile Stage C |
| `T4 → T5` | Client `on_message` コールバック起床・アプリ完了           | ディスパッチャキュー滞留、サービス未起動タイムアウト |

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

## 3. 4 種図解＋ワイヤ構造図（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（SOME/IP-SD・UDP+TP 分割再構成 vs TCP・AVTP・異常系）

```mermaid id=someip_avtp_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Client as "SOME/IP Client / AVTP TX"
  participant Stack as "vsomeip 3.8.0 / Open1722"
  participant Net as "Loopback UDP / TCP"
  participant Service as "SOME/IP Service / AVTP RX"

  Service->>Stack: "SOME/IP-SD OfferService (0x4545:0x0421)"
  Client->>Stack: "SOME/IP-SD FindService / SubscribeEventgroup"
  Stack-->>Client: "SubscribeEventgroupAck / Service Available"
  alt 正常系: UDP + SOME/IP-TP (4,096 B)
    Client->>Stack: "REQUEST (4,096 B, MsgType=0x20 TP) [T0]"
    Stack->>Net: "Seg#0 (Offset=0, More=1, 1,392 B)"
    Stack->>Net: "Seg#1 (Offset=1392, More=1, 1,392 B)"
    Stack->>Net: "Seg#2 (Offset=2784, More=0, 1,312 B)"
    Net->>Service: "tp_reassembler 再構成完了 [T1->T2]"
    Service-->>Stack: "RESPONSE (4,096 B, TP 分割送出) [T3]"
    Stack-->>Client: "再構成・on_message 到達 [T4->T5]"
  else 正常系: TCP Reliable (4,096 B)
    Client->>Net: "TCP Stream (SOME/IP 16B + 4,096 B) [T0->T1]"
    Net->>Service: "ストリーム組立・処理 [T2->T3]"
    Service-->>Client: "TCP RESPONSE [T4->T5]"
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
      agg["MetricsAggregator<br/>(HdrHistogram + CCDF)"]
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

### 3.5 SOME/IP-TP・AVTP ACF ワイヤ構造図

```mermaid id=someip_avtp_frame layout=./README.lucivo-layout.json
flowchart LR
  subgraph someipTp["SOME/IP over UDP + TP パケット"]
    sUdp["IP/UDP<br/>28 B"]
    sHdr["SOME/IP Header 16 B<br/>(ServiceID/MethodID/Len/ReqID/MsgType=0x20)"]
    tpHdr["TP Header 4 B<br/>(Offset 28b | Res 3b | More 1b)"]
    sPay["Payload Segment<br/>最大 1,392 B (16B 単位)"]
  end

  subgraph avtpFrame["AVTP IEEE 1722-2025 over UDP"]
    aUdp["IP/UDP<br/>28 B"]
    aEnc["Avtp_Udp_t<br/>8 B (Encap Seq)"]
    aHdr["NTSCF 12B / TSCF 24B<br/>(StreamID / Timestamp)"]
    aAcf["ACF-CAN / CAN-XL x N<br/>(BusID / CAN ID / DLC / Data)"]
  end

  sUdp --> sHdr --> tpHdr --> sPay
  aUdp --> aEnc --> aHdr --> aAcf
```
