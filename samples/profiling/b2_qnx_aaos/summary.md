---
title: "B-2 標準ベンチマーク: 単一 SoC QNX 安全メータ vs Hypervisor VirtIO + AAOS IVI 対比"
subtitle: "シナリオ: b2_qnx_meter_vs_hv_aaos_ivi / プロファイル: AaosVhalCarService"
description: "E2E 6 境界レイテンシ・スループット・CCDF テール分布の計測サマリー"
tags: ["profiling", "AaosVhalCarService"]
---

# B-2 標準ベンチマーク: 単一 SoC QNX 安全メータ vs Hypervisor VirtIO + AAOS IVI 対比

[← 全シナリオ横断サマリーへ戻る](../README.md)

同一トラフィック・同一シードに対して、QNX 8 io-sock RT 安全クラスタ経路と Type-1 Hypervisor VirtIO + AAOS VHAL/CarService ゲスト経路の 6 境界遅延（特に T4-T3 IPC / T5-T4 競合・GC テール）を対比評価する標準ベンチマーク。

- ラン ID: `b2_qnx_meter_vs_hv_aaos_ivi-1798848017975` / シナリオ ID: `b2_qnx_meter_vs_hv_aaos_ivi` / プロファイル: `AaosVhalCarService`
- ユースケース: `B-2` / トポロジ種別: `b2_qnx_meter_vs_hv_aaos_ivi`

## エグゼクティブ KPI

- **484.2 ms ★**: E2E p99 遅延（p50: 293.1 ms / max: 484.2 ms）
- **PASS（超過 0 件）**: デッドライン 500.0 ms / ロス率 0.00%
- **12972.8 msg/s**: 有効帯域 0.000 Mbps / 計測時間 2.5 ms
- **T1-T0 Transport（89.5%）**: p99 最大寄与区間 / 有効 32 件

## 6 境界パイプラインとトポロジ経路

送信端 `T0` から受信アプリケーションコールバック `T5` までの 5 区間に、各区間の実測 `p50` / `p99` 遅延を対応付けています。最大寄与区間は `T1-T0 Transport`（p99 比 89.5%）です。

```mermaid
flowchart LR
  subgraph sgTopo["トポロジ構成"]
    nd0["qnx_host_gw<br/>can_fd_xl"]
    nd1["qnx_safety_cluster<br/>avtp_1722"]
    nd2["aaos_ivi_guest<br/>avtp_1722"]
    nd0 -->|"avtp_1722"| nd1
    nd0 -->|"avtp_1722"| nd2
  end
  subgraph sgPipe["6 境界遅延計測 (p50 / p99)"]
    t0["T0: 送信生成"]
    t1["T1: バス/UDP 受信"]
    t2["T2: HAL Ingress"]
    t3["T3: IPC Ready"]
    t4["T4: IPC 配送"]
    t5["T5: App CB"]
    t0 -->|"T1-T0<br/>242.5 ms / 434.4 ms"| t1
    t1 -->|"T2-T1<br/>50.04 ms / 50.04 ms"| t2
    t2 -->|"T3-T2<br/>0.0 µs / 0.0 µs"| t3
    t3 -->|"T4-T3<br/>22.0 µs / 22.0 µs"| t4
    t4 -->|"T5-T4<br/>477.2 µs / 833.5 µs"| t5
  end
  classDef stage fill:#eff6ff,stroke:#2563eb,color:#0f172a
  classDef hot fill:#fef3c7,stroke:#d97706,color:#0f172a
  class t0,t1,t2,t3,t4,t5 stage
  class t1 hot
```

## 区間別遅延内訳と分位点比較

上段の 100% スタック棒グラフは `p50` と `p99` における各区間の寄与率、下段は全体（`T5-T0`）および 5 区間の `p50`・`p90`・`p99`・`max` を比較したグラフです。非ゼロ区間間の比率が 25 倍を超える場合は視認性維持のため自動で対数軸へ切り替わります。

![区間別遅延内訳と分位点比較](./latency_breakdown.svg)

## 遅延分布ヒストグラムと CCDF テール曲線

12 バケットの度数分布・累積割合（左）と、外れ値・テール遅延を捉えやすい対数縦軸の CCDF 超過確率曲線（右）です。E2E の IQR は `191.2 ms`、RFC 3550 ジッタは `10.34 ms` です。

![遅延分布ヒストグラムと CCDF テール曲線](./latency_ccdf.svg)

## 詳細統計・品質・計測環境

### 6 境界レイテンシ統計

| 区間              | 件数 | min        | p50         | p90         | p95         | p99         | p99.9       | p99.99      | max         | mean        | stddev      | IQR         | RFC3550 Jitter |
| :---------------- | ---: | ---------: | ----------: | ----------: | ----------: | ----------: | ----------: | ----------: | ----------: | ----------: | ----------: | ----------: | -------------: |
| `T5-T0_total`     | 32   | 113573.9 µs | 293077.0 µs | 448790.5 µs | 460849.2 µs | 484180.0 µs | 484180.0 µs | 484180.0 µs | 484180.0 µs | 299010.0 µs | 110420.6 µs | 191234.0 µs | 10343.2 µs    |
| `T1-T0_transport` | 32   | 62750.7 µs | 242483.2 µs | 398458.9 µs | 410255.4 µs | 434372.6 µs | 434372.6 µs | 434372.6 µs | 434372.6 µs | 248463.9 µs | 110618.1 µs | 191758.3 µs | 10359.5 µs     |
| `T2-T1_ingress`   | 32   | 50004.0 µs | 50036.7 µs  | 50036.7 µs  | 50036.7 µs  | 50036.7 µs  | 50036.7 µs  | 50036.7 µs  | 50036.7 µs  | 50020.4 µs  | 0.0 µs      | 0.0 µs      | 0.0 µs         |
| `T3-T2_hal_rate`  | 32   | 0.0 µs     | 0.0 µs      | 0.0 µs      | 0.0 µs      | 0.0 µs      | 0.0 µs      | 0.0 µs      | 0.0 µs      | 0.0 µs      | 0.0 µs      | 0.0 µs      | 0.0 µs         |
| `T4-T3_ipc`       | 32   | 22.0 µs    | 22.0 µs     | 22.0 µs     | 22.0 µs     | 22.0 µs     | 22.0 µs     | 22.0 µs     | 22.0 µs     | 22.0 µs     | 0.0 µs      | 0.0 µs      | 0.0 µs         |
| `T5-T4_scheduler` | 32   | 24.0 µs    | 477.2 µs    | 818.7 µs    | 823.8 µs    | 833.5 µs    | 833.5 µs    | 833.5 µs    | 833.5 µs    | 517.4 µs    | 213.8 µs    | 404.7 µs    | 23.8 µs        |

### スループット・品質・リソース指標

| 指標                                     | 実測値            |
| :--------------------------------------- | :---------------- |
| 有効サンプル数 / ドロップ数 / リング破棄 | 32 / 0 / 0        |
| ウォームアップ除外 / 非単調検出          | 0 / 0             |
| 計測時間                                 | 0.002467 s        |
| スループット                             | 12972.80 msg/s    |
| 有効ペイロード帯域                       | 0.0000 Mbps       |
| ヘッダオーバーヘッド比                   | 0.00%             |
| ロス率（閾値）                           | 0.00%（<= 5.00%） |
| デッドライン超過件数 / 率                | 0 / 0.00%         |
| プロセス CPU 使用率 / Working Set        | 0.00% / 14.68 MiB |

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
