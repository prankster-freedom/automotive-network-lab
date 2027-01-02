---
title: "A-2 標準ベンチマーク: 制御ループ ＋ XCP on Ethernet 高速 DAQ ＋ 低優先 CAN 競合"
subtitle: "シナリオ: a2_ctrl_xcp_can_contention / プロファイル: Qnx8IoSockRt"
description: "E2E 6 境界レイテンシ・スループット・CCDF テール分布の計測サマリー"
tags: ["profiling", "Qnx8IoSockRt"]
---

# A-2 標準ベンチマーク: 制御ループ ＋ XCP on Ethernet 高速 DAQ ＋ 低優先 CAN 競合

[← 全シナリオ横断サマリーへ戻る](../README.md)

高優先 CAN FD 制御フレーム（1 kHz 相当）と低優先背景 CAN フレームが仮想バス上で ID 調停競合しつつ、ZCU 上の Vector XCPlite V2.5.0 が高速 DAQ 計測イベントを UDP 配信する車載制御＋適合ベンチマーク。

- ラン ID: `a2_ctrl_xcp_can_contention-1798848017585` / シナリオ ID: `a2_ctrl_xcp_can_contention` / プロファイル: `Qnx8IoSockRt`
- ユースケース: `A-2` / トポロジ種別: `a2_ctrl_xcp_can_contention`

## エグゼクティブ KPI

- **92.08 ms ★**: E2E p99 遅延（p50: 72.16 ms / max: 92.27 ms）
- **PASS（超過 0 件）**: デッドライン 250.0 ms / ロス率 0.00%
- **1150.4 msg/s**: 有効帯域 0.576 Mbps / 計測時間 71.3 ms
- **T2-T1 Ingress（54.1%）**: p99 最大寄与区間 / 有効 82 件

## 6 境界パイプラインとトポロジ経路

送信端 `T0` から受信アプリケーションコールバック `T5` までの 5 区間に、各区間の実測 `p50` / `p99` 遅延を対応付けています。最大寄与区間は `T2-T1 Ingress`（p99 比 54.1%）です。

```mermaid
flowchart LR
  subgraph sgTopo["トポロジ構成"]
    nd0["ctrl_ecu<br/>can_fd_xl"]
    nd1["bg_can_ecu<br/>can_fd_xl"]
    nd2["zcu_xcp_slave<br/>xcp_eth"]
    nd3["cal_tool_host<br/>xcp_eth"]
    nd0 -->|"can_fd_xl"| nd2
    nd1 -->|"can_fd_xl"| nd2
    nd2 -->|"xcp_eth"| nd3
  end
  subgraph sgPipe["6 境界遅延計測 (p50 / p99)"]
    t0["T0: 送信生成"]
    t1["T1: バス/UDP 受信"]
    t2["T2: HAL Ingress"]
    t3["T3: IPC Ready"]
    t4["T4: IPC 配送"]
    t5["T5: App CB"]
    t0 -->|"T1-T0<br/>22.04 ms / 42.04 ms"| t1
    t1 -->|"T2-T1<br/>50.04 ms / 50.04 ms"| t2
    t2 -->|"T3-T2<br/>0.0 µs / 0.0 µs"| t3
    t3 -->|"T4-T3<br/>12.0 µs / 12.0 µs"| t4
    t4 -->|"T5-T4<br/>128.1 µs / 328.2 µs"| t5
  end
  classDef stage fill:#eff6ff,stroke:#2563eb,color:#0f172a
  classDef hot fill:#fef3c7,stroke:#d97706,color:#0f172a
  class t0,t1,t2,t3,t4,t5 stage
  class t2 hot
```

## 区間別遅延内訳と分位点比較

上段の 100% スタック棒グラフは `p50` と `p99` における各区間の寄与率、下段は全体（`T5-T0`）および 5 区間の `p50`・`p90`・`p99`・`max` を比較したグラフです。非ゼロ区間間の比率が 25 倍を超える場合は視認性維持のため自動で対数軸へ切り替わります。

![区間別遅延内訳と分位点比較](./latency_breakdown.svg)

## 遅延分布ヒストグラムと CCDF テール曲線

12 バケットの度数分布・累積割合（左）と、外れ値・テール遅延を捉えやすい対数縦軸の CCDF 超過確率曲線（右）です。E2E の IQR は `20.15 ms`、RFC 3550 ジッタは `5.05 ms` です。

![遅延分布ヒストグラムと CCDF テール曲線](./latency_ccdf.svg)

## 詳細統計・品質・計測環境

### 6 境界レイテンシ統計

| 区間              | 件数 | min        | p50        | p90        | p95        | p99        | p99.9      | p99.99     | max        | mean       | stddev     | IQR        | RFC3550 Jitter |
| :---------------- | ---: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | -------------: |
| `T5-T0_total`     | 82   | 50200.6 µs | 72155.1 µs | 88277.0 µs | 90308.6 µs | 92078.1 µs | 92274.7 µs | 92274.7 µs | 92274.7 µs | 70920.3 µs | 13634.4 µs | 20152.3 µs | 5051.2 µs      |
| `T1-T0_transport` | 82   | 195.3 µs   | 22036.5 µs | 38043.6 µs | 40042.5 µs | 42041.3 µs | 42041.3 µs | 42041.3 µs | 42041.3 µs | 20748.5 µs | 13604.1 µs | 20004.9 µs | 5048.8 µs      |
| `T2-T1_ingress`   | 82   | 50004.0 µs | 50036.7 µs | 50036.7 µs | 50036.7 µs | 50036.7 µs | 50036.7 µs | 50036.7 µs | 50036.7 µs | 50020.4 µs | 0.0 µs     | 0.0 µs     | 0.0 µs         |
| `T3-T2_hal_rate`  | 82   | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs         |
| `T4-T3_ipc`       | 82   | 12.0 µs    | 12.0 µs    | 12.0 µs    | 12.0 µs    | 12.0 µs    | 12.0 µs    | 12.0 µs    | 12.0 µs    | 12.0 µs    | 0.0 µs     | 0.0 µs     | 0.0 µs         |
| `T5-T4_scheduler` | 82   | 10.8 µs    | 128.1 µs   | 293.1 µs   | 313.1 µs   | 328.2 µs   | 333.1 µs   | 333.1 µs   | 333.1 µs   | 146.5 µs   | 98.9 µs    | 175.8 µs   | 16.1 µs        |

### スループット・品質・リソース指標

| 指標                                     | 実測値            |
| :--------------------------------------- | :---------------- |
| 有効サンプル数 / ドロップ数 / リング破棄 | 82 / 0 / 0        |
| ウォームアップ除外 / 非単調検出          | 0 / 0             |
| 計測時間                                 | 0.071280 s        |
| スループット                             | 1150.39 msg/s     |
| 有効ペイロード帯域                       | 0.5762 Mbps       |
| ヘッダオーバーヘッド比                   | 17.49%            |
| ロス率（閾値）                           | 0.00%（<= 5.00%） |
| デッドライン超過件数 / 率                | 0 / 0.00%         |
| プロセス CPU 使用率 / Working Set        | 0.00% / 14.71 MiB |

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
