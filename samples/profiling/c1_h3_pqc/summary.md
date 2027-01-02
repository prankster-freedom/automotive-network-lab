---
title: "C-1 標準ベンチマーク: HTTP/3 vs TCP ＋ SOVD→DoIP→DoCAN/UDS ＋ P-256 vs ML-DSA-44 署名"
subtitle: "シナリオ: c1_h3_vs_tcp_sovd_pqc_diag / プロファイル: NativeBaseline"
description: "E2E 6 境界レイテンシ・スループット・CCDF テール分布の計測サマリー"
tags: ["profiling", "NativeBaseline"]
---

# C-1 標準ベンチマーク: HTTP/3 vs TCP ＋ SOVD→DoIP→DoCAN/UDS ＋ P-256 vs ML-DSA-44 署名

[← 全シナリオ横断サマリーへ戻る](../README.md)

遠隔診断・OTA 配布を模擬し、TLS 1.3 ハイブリッド PQC（X25519MLKEM768）＋ HTTP/3 (QUIC) / TCP、SOVD→SOVD2UDS→DoIP→DoCAN/UDS 中継、および古典 ECDSA P-256 (64 B) vs 耐量子 ML-DSA-44 (2,420 B) 署名の転送・検証コストを比較する標準ベンチマーク。

- ラン ID: `c1_h3_vs_tcp_sovd_pqc_diag-1798848018073` / シナリオ ID: `c1_h3_vs_tcp_sovd_pqc_diag` / プロファイル: `NativeBaseline`
- ユースケース: `C-1` / トポロジ種別: `c1_h3_vs_tcp_sovd_pqc_diag`

## エグゼクティブ KPI

- **140.5 ms ★**: E2E p99 遅延（p50: 1.76 ms / max: 140.5 ms）
- **PASS（超過 0 件）**: デッドライン 500.0 ms / ロス率 0.00%
- **752.0 msg/s**: 有効帯域 9.770 Mbps / 計測時間 16.0 ms
- **T5-T4 Scheduler（60.3%）**: p99 最大寄与区間 / 有効 12 件

## 6 境界パイプラインとトポロジ経路

送信端 `T0` から受信アプリケーションコールバック `T5` までの 5 区間に、各区間の実測 `p50` / `p99` 遅延を対応付けています。最大寄与区間は `T5-T4 Scheduler`（p99 比 60.3%）です。

```mermaid
flowchart LR
  subgraph sgTopo["トポロジ構成"]
    nd0["ota_cloud_client<br/>http3_quic"]
    nd1["tcu_sovd_gw<br/>sovd_uds"]
    nd2["target_ecu_docan<br/>can_uds_doip"]
    nd0 -->|"http3_quic"| nd1
    nd1 -->|"sovd_uds"| nd2
  end
  subgraph sgPipe["6 境界遅延計測 (p50 / p99)"]
    t0["T0: 送信生成"]
    t1["T1: バス/UDP 受信"]
    t2["T2: HAL Ingress"]
    t3["T3: IPC Ready"]
    t4["T4: IPC 配送"]
    t5["T5: App CB"]
    t0 -->|"T1-T0<br/>1.76 ms / 55.80 ms"| t1
    t1 -->|"T2-T1<br/>0.0 µs / 0.0 µs"| t2
    t2 -->|"T3-T2<br/>0.0 µs / 0.0 µs"| t3
    t3 -->|"T4-T3<br/>0.0 µs / 0.0 µs"| t4
    t4 -->|"T5-T4<br/>0.0 µs / 84.74 ms"| t5
  end
  classDef stage fill:#eff6ff,stroke:#2563eb,color:#0f172a
  classDef hot fill:#fef3c7,stroke:#d97706,color:#0f172a
  class t0,t1,t2,t3,t4,t5 stage
  class t5 hot
```

## 区間別遅延内訳と分位点比較

上段の 100% スタック棒グラフは `p50` と `p99` における各区間の寄与率、下段は全体（`T5-T0`）および 5 区間の `p50`・`p90`・`p99`・`max` を比較したグラフです。非ゼロ区間間の比率が 25 倍を超える場合は視認性維持のため自動で対数軸へ切り替わります。

![区間別遅延内訳と分位点比較](./latency_breakdown.svg)

## 遅延分布ヒストグラムと CCDF テール曲線

12 バケットの度数分布・累積割合（左）と、外れ値・テール遅延を捉えやすい対数縦軸の CCDF 超過確率曲線（右）です。E2E の IQR は `54.13 ms`、RFC 3550 ジッタは `11.85 ms` です。

![遅延分布ヒストグラムと CCDF テール曲線](./latency_ccdf.svg)

## 詳細統計・品質・計測環境

### 6 境界レイテンシ統計

| 区間              | 件数 | min       | p50       | p90        | p95        | p99        | p99.9      | p99.99     | max        | mean       | stddev     | IQR        | RFC3550 Jitter |
| :---------------- | ---: | --------: | --------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | -------------: |
| `T5-T0_total`     | 12   | 1652.7 µs | 1758.2 µs | 64716.8 µs | 64716.8 µs | 140509.2 µs | 140509.2 µs | 140509.2 µs | 140509.2 µs | 27542.4 µs | 41888.6 µs | 54131.7 µs | 11851.1 µs |
| `T1-T0_transport` | 12   | 1652.7 µs | 1758.2 µs | 55803.9 µs | 55803.9 µs | 55803.9 µs | 55803.9 µs | 55803.9 µs | 55803.9 µs | 19663.1 µs | 25371.3 µs | 53148.7 µs | 2917.8 µs      |
| `T2-T1_ingress`   | 12   | 0.0 µs    | 0.0 µs    | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs         |
| `T3-T2_hal_rate`  | 12   | 0.0 µs    | 0.0 µs    | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs         |
| `T4-T3_ipc`       | 12   | 0.0 µs    | 0.0 µs    | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs         |
| `T5-T4_scheduler` | 12   | 0.0 µs    | 0.0 µs    | 9904.1 µs  | 9904.1 µs  | 84738.0 µs | 84738.0 µs | 84738.0 µs | 84738.0 µs | 7883.8 µs  | 23322.3 µs | 0.0 µs     | 9050.5 µs      |

### スループット・品質・リソース指標

| 指標                                     | 実測値            |
| :--------------------------------------- | :---------------- |
| 有効サンプル数 / ドロップ数 / リング破棄 | 12 / 0 / 0        |
| ウォームアップ除外 / 非単調検出          | 0 / 0             |
| 計測時間                                 | 0.015957 s        |
| スループット                             | 752.00 msg/s      |
| 有効ペイロード帯域                       | 9.7700 Mbps       |
| ヘッダオーバーヘッド比                   | 4.02%             |
| ロス率（閾値）                           | 0.00%（<= 5.00%） |
| デッドライン超過件数 / 率                | 0 / 0.00%         |
| プロセス CPU 使用率 / Working Set        | 0.00% / 18.95 MiB |

### 計測環境・タイマー自己診断（`clock_diag`）

| 項目                                                         | 値                                   |
| :----------------------------------------------------------- | :----------------------------------- |
| OS プラットフォーム                                          | `Windows`                            |
| クロック周波数                                               | 10,000,000 Hz                        |
| 呼び出しコスト（median / p99）                               | 0 ns / 100 ns                        |
| 不確かさ Tick                                                | 100 ns                               |
| TSC 由来推定 / 1 ms 周期 / スロットル解除 / 高分解能タイマー | yes / no / no / yes                  |
| 方式メモ                                                     | QPC + WaitableTimerExW + spin hybrid |

### 同梱アーティファクト

| ファイル                                           | 用途                                        |
| :------------------------------------------------- | :------------------------------------------ |
| [`summary.json`](./summary.json)                   | 機械可読な集計 JSON（比較 CLI・外部連携用） |
| [`metrics.csv`](./metrics.csv)                     | 全体＋5 区間の統計 CSV                      |
| [`trace.pftrace`](./trace.pftrace)                 | Perfetto UI 相関トレース                    |
| [`capture.pcapng`](./capture.pcapng)               | Wireshark パケットキャプチャ                |
| [`latency_breakdown.svg`](./latency_breakdown.svg) | 区間別寄与率・分位点比較グラフ（SVG）       |
| [`latency_ccdf.svg`](./latency_ccdf.svg)           | ヒストグラム・CCDF テール曲線グラフ（SVG）  |

※ Wireshark や Perfetto UI のスクリーンショットを `.png` や `.jxl`（JPEG XL）で同フォルダへ保存し、標準 Markdown の画像リンクで追記すると Lucivo でそのまま統合閲覧できます。
