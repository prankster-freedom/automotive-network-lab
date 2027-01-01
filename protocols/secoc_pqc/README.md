# SecOC / CANsec・TLS 1.3 + PQC・HTTP/3 (QUIC) 単体リファレンス（Tier 3 セキュリティ）

版: `0.2.0`  
対象モジュール: `engine/adapters/sec_v2c/` / 標準ベンチマーク: `C-1`, `C-2`  
対応要求: `FR-001`〜`FR-004`, `FR-012`, `FR-016`, `NFR-007`, `NFR-009` / 対応設計: `ARC-PROTO-003`

## 1. 対象プロトコルと参照規格

| プロトコル / 層                | 参照規格・基盤                   | 本リファレンスの実装方式 |
| :----------------------------- | :------------------------------- | :----------------------- |
| **AUTOSAR SecOC + CANsec**     | AUTOSAR SecOC R23-11 / CiA 613-2 | `OpenSSL 3.5.10` LTS によるクリーンルーム実装（`AES-128-CMAC` + Freshness Value + 24〜64 bit Truncated MAC + CAN XL CANsec 32 B L2 オーバーヘッド比較） |
| **TLS 1.3 + ハイブリッド PQC** | RFC 8446 / FIPS 203 (`ML-KEM`) / FIPS 204 (`ML-DSA`) | `OpenSSL 3.5.10` ネイティブ PQC（`X25519` vs `X25519MLKEM768` 鍵交換、ECDSA P-256 64 B vs `ML-DSA-44` 2,420 B 署名＋DoCAN 分割負荷比較） |
| **HTTP/3 (QUIC v1)**           | RFC 9000 / RFC 9114              | `ngtcp2 1.27.1`（`openssl` backend）＋ `nghttp3 1.20.0` による UDP ループバック実 QUIC/HTTP3 疎通 |

### ライセンス清浄性・外部解析連携（`NFR-007` / `FR-016`）

- `LICENSE` ファイル不在の外部リポジトリからの流用を行わず、`OpenSSL 3.5.10`（Apache-2.0）・`ngtcp2`（MIT）・`nghttp3`（MIT）のみでクリーン実装している。
- Wireshark / `tshark` での SecOC Secured I-PDU 分解表示には、クリーンルーム実装の補助 Lua ディセクタ（[`tools/wireshark/README.md`](../../tools/wireshark/README.md)）を利用できる。

## 2. 使い方（テスト・ベンチマーク実行）

```powershell
# L1 暗号・PQC サイズ・SecOC 検証
ctest --preset windows-clang-cl-release -R "secoc_cmac_test|pqc_size_test" --output-on-failure

# L2 TLS 1.3 PQC + HTTP/3 (QUIC) 実ハンドシェイク結合テスト
ctest --preset windows-clang-cl-release -R quic_pqc_tls_test --output-on-failure

# C-1 標準ベンチマーク（HTTP/3 + SOVD + ML-DSA-44 vs P-256）
.\build\windows-clang-cl-release\bin\anl_engine.exe run --scenario scenarios/topologies/c1_h3_vs_tcp_sovd_pqc_diag.json --out-dir work/runs/c1_demo
```

## 3. 4 種図解（Lucivo 互換・サイドカー JSON 連携）

### 3.1 シーケンス図（SecOC 認証・TLS 1.3 PQC・HTTP/3 疎通）

```mermaid id=secoc_pqc_seq layout=./README.lucivo-layout.json
sequenceDiagram
  participant Cloud as "OTA / 遠隔診断クライアント"
  participant TCU as "TCU (HTTP/3 + TLS 1.3 PQC)"
  participant GW as "ZCU SecOC / SOVD2UDS GW"
  participant ECU as "ターゲット ECU (DoCAN / SecOC)"

  Cloud->>TCU: "QUIC Initial + TLS 1.3 ClientHello (X25519MLKEM768) [T0]"
  TCU-->>Cloud: "QUIC Handshake + ServerHello + Finished [T1]"
  Cloud->>TCU: "HTTP/3 POST (ML-DSA-44 2,420 B 署名付 OTA/診断要求)"
  TCU->>GW: "ML-DSA-44 検証 + SOVD2UDS 変換 [T2->T3]"
  alt 正常系 (SecOC Freshness & CMAC 一致)
    GW->>ECU: "Secured PDU (Payload + FV + TruncMAC) [T4]"
    ECU-->>GW: "MAC 検証 OK・正応答 [T5]"
  else 異常系 (改ざん / リプレイ Freshness 逆行)
    GW->>ECU: "改ざんフレームまたは旧 FV 再送"
    ECU-->>GW: "認証失敗廃棄 (secoc_auth_failed)"
  end
```

### 3.2 ネットワーク図（論理トポロジ・暗号終端境界）

```mermaid id=secoc_pqc_net layout=./README.lucivo-layout.json
flowchart LR
  subgraph extZone["V2C / OTA クラウド側 (127.0.0.1)"]
    h3Cli["ngtcp2 + nghttp3 Client<br/>TLS 1.3 (X25519 / X25519MLKEM768)"]
  end

  subgraph tcuZone["TCU 暗号終端・診断 GW"]
    h3Srv["ngtcp2 + nghttp3 Server<br/>OpenSSL 3.5.10 LTS"]
    pqcVer["ML-DSA-44 / P-256 署名検証"]
    secTx["SecOC AES-128-CMAC 生成"]
  end

  subgraph inVeh["車内 CAN FD / XL バス"]
    vcan["VirtualCanBroker<br/>SecOC (8 B) / CANsec (32 B)"]
    ecuRx["ECU SecOC 検証・リプレイ防止"]
  end

  h3Cli <-->|"UDP QUIC v1 / HTTP/3"| h3Srv
  h3Srv --> pqcVer
  pqcVer --> secTx
  secTx -->|"Secured Frame"| vcan
  vcan --> ecuRx
```

### 3.3 配置図（PC 1 台上の実行配置と実車対応）

```mermaid id=secoc_pqc_dep layout=./README.lucivo-layout.json
flowchart TB
  subgraph pc["Windows 10/11 (x64) Single PC / anl_engine"]
    subgraph cryptoBox["暗号・PQC 層 (実車: HSM / TCU 暗号モジュール)"]
      ossl["OpenSSL 3.5.10 LTS<br/>CMAC / X25519MLKEM768 / ML-DSA-44"]
    end
    subgraph quicBox["V2C QUIC 層 (実車: 5G モデム / TCU)"]
      h3Mod["Http3QuicAdapter<br/>(ngtcp2 1.27.1 + nghttp3 1.20.0)"]
    end
    subgraph profBox["プロファイリング出力 (work/runs/)"]
      agg["MetricsAggregator"]
      outFiles["summary.json / trace.pftrace"]
    end
  end

  h3Mod --> ossl
  ossl --> agg
  h3Mod --> agg
  agg --> outFiles
```

### 3.4 パッケージ図（モジュール・HAL・OSS 依存）

```plantuml id=secoc_pqc_pkg layout=./README.lucivo-layout.json
@startuml
package "anl_adapter_sec_v2c" as Tier3Pkg {
  component "SecOcAuthenticator" as SecOc
  component "PqcTlsBenchmark" as PqcTls
  component "Http3QuicAdapter" as H3Ad
}

package "External OSS" as OssPkg {
  component "OpenSSL 3.5.10 LTS (Apache-2.0)" as OsslLib
  component "ngtcp2 1.27.1 (MIT)" as Ngtcp2Lib
  component "nghttp3 1.20.0 (MIT)" as Nghttp3Lib
}

package "anl_gateway" as GwPkg {
  interface "IProtocolAdapter" as IProto
}

H3Ad ..|> IProto
SecOc --> OsslLib
PqcTls --> OsslLib
H3Ad --> Ngtcp2Lib
H3Ad --> Nghttp3Lib
H3Ad --> OsslLib
@enduml
```
