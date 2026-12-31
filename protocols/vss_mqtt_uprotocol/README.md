# COVESA VSS・uProtocol・MQTT 5.0・低層スロットモデル（LIN / 10BASE-T1S / TSN）リファレンス

版: `0.1.0`  
対象モジュール: `engine/adapters/sec_v2c/` / 標準ベンチマーク: `C-2`  
対応要求: `FR-001`〜`FR-005`, `FR-012` / 対応設計: `ARC-CORE-003`, `ARC-PROTO-003`

## 1. 対象プロトコル・モデルと参照規格

| プロトコル / モデル             | 参照規格・基盤                                        | 本リファレンスの実装方式 |
| :------------------------------ | :---------------------------------------------------- | :----------------------- |
| **COVESA VSS + uProtocol**      | COVESA VSS 4.x / Eclipse uProtocol `UUri`・`UMessage` | 共通 VSS 信号エンベロープ＋`UUri`（authority / ue_id / resource_id）・`UMessage` 封入層 |
| **MQTT 5.0**                    | OASIS MQTT v5.0                                       | `paho-mqttpp3 1.7.0`（`PAHO_MQTTPP_IMPORTS` 適用）＋内蔵ローカル MQTT 5.0 ループバックブローカー（外部 `mosquitto.exe` 任意接続対応・リポジトリ非同梱） |
| **LIN / 10BASE-T1S PLCA / TSN** | ISO 17987 / IEEE 802.3cg・802.3da / IEEE 802.1Qav・802.1Qbv | PC 1 台上の数理・論理スロット近似モデル（19.2 kbps スケジュール表、10 Mbps PLCA ラウンドロビン送信機会、CBS クレジット＋Qbv 時間ゲート優先保護） |

## 2. 使い方（テスト・ベンチマーク実行）

```powershell
# L2 実 Paho MQTT 5.0 クライアント + VSS / uProtocol 結合テスト
ctest --preset windows-clang-cl-release -R vss_mqtt_test --output-on-failure

# C-2 標準ベンチマーク（VSS -> uProtocol -> MQTT 5.0 V2C 集約）
.\build\windows-clang-cl-release\bin\anl_engine.exe run --scenario scenarios/topologies/c2_vss_uprotocol_mqtt_v2c.json --out-dir work/runs/c2_demo
```

## 3. 4 種図解（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（VSS → uProtocol → MQTT 5.0 V2C 配信）

```mermaid id=vss_mqtt_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Sensor as "車内 VSS Feeder (LIN/10BASE-T1S)"
  participant Bridge as "TCU uProtocol Bridge"
  participant Mqtt as "Paho MQTT 5.0 Client"
  participant Broker as "MQTT 5.0 Broker (Loopback / Mosquitto)"

  Sensor->>Bridge: "VSS Signal (Vehicle.Speed) + スロット調停 [T0->T1]"
  Bridge->>Bridge: "uProtocol UUri / UMessage 封入 [T2]"
  Bridge->>Mqtt: "MQTT 5.0 PUBLISH (QoS 1 + User Properties) [T3]"
  Mqtt->>Broker: "TCP MQTTv5 CONNECT / PUBLISH / PUBACK [T4]"
  Broker-->>Mqtt: "PUBACK / Subscriber 配信完了 [T5]"
```

### 3.2 ネットワーク図（車内低層バス〜V2C ブローカー）

```mermaid id=vss_mqtt_net layout=./README.lucivo-layout.json
flowchart LR
  subgraph edgeZone["車内低層・ゾーン側"]
    linBus["LIN 2.2A スケジュールモデル<br/>(19.2 kbps)"]
    t1sBus["10BASE-T1S PLCA モデル<br/>(10 Mbps ラウンドロビン)"]
    tsnSw["TSN 論理スロット<br/>(CBS + Qbv 優先ゲート)"]
  end

  subgraph tcuZone["TCU / V2C 集約層"]
    uproto["uProtocol 封入<br/>(UUri / UMessage)"]
    paho["Paho MQTT 5.0 C++<br/>(paho-mqttpp3 1.7.0)"]
  end

  subgraph cloudZone["ローカル / 外部ブローカー (127.0.0.1)"]
    broker["LocalMqtt5LoopbackBroker<br/>(または外部 mosquitto.exe)"]
  end

  linBus --> tsnSw
  t1sBus --> tsnSw
  tsnSw -->|"VSS Signal"| uproto
  uproto -->|"MQTT v5 Payload"| paho
  paho <-->|"TCP 127.0.0.1"| broker
```

### 3.3 配置図（PC 1 台上の実行配置と実車対応）

```mermaid id=vss_mqtt_dep layout=./README.lucivo-layout.json
flowchart TB
  subgraph pc["Windows 10/11 (x64) Single PC / anl_engine"]
    subgraph modelBox["低層論理スロットモデル (実車: PHY/MAC/Switch)"]
      slotMod["LinScheduleModel / Plca10BaseT1sModel / TsnSlotModel"]
    end
    subgraph v2cBox["V2C メッセージング層 (実車: TCU + クラウド)"]
      vssMod["VssUprotocolMqttAdapter<br/>(paho-mqttpp3 1.7.0)"]
      brokerMod["LocalMqtt5LoopbackBroker (非特権 TCP)"]
    end
    subgraph profBox["プロファイリング出力 (work/runs/)"]
      agg["MetricsAggregator"]
      outFiles["summary.json / metrics.csv / trace.pftrace"]
    end
  end

  slotMod --> vssMod
  vssMod <--> brokerMod
  vssMod --> agg
  agg --> outFiles
```

### 3.4 パッケージ図（モジュール・HAL・OSS 依存）

```plantuml id=vss_mqtt_pkg layout=./README.lucivo-layout.json
@startuml
package "anl_adapter_sec_v2c" as Tier3Pkg {
  component "VssUprotocolMqttAdapter" as MqttAd
  component "LocalMqtt5LoopbackBroker" as Broker
  component "UProtocolCodec" as UProto
  component "BusSlotModels (LIN/T1S/TSN)" as SlotMod
}

package "External OSS" as OssPkg {
  component "Paho MQTT C++ 1.7.0 (EPL-2.0 / BSD-3)" as PahoLib
  component "glaze 9.1.0 (MIT)" as GlazeLib
}

package "anl_gateway" as GwPkg {
  interface "IProtocolAdapter" as IProto
}

MqttAd ..|> IProto
MqttAd --> PahoLib
MqttAd --> Broker
MqttAd --> UProto
UProto --> GlazeLib
SlotMod --> MqttAd
@enduml
```
