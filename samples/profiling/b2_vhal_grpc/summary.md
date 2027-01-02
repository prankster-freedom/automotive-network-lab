---
title: "B-2 拡張ベンチマーク: CAN-FD → Remote VHAL (gRPC) → AAOS IVI 対比"
subtitle: "シナリオ: b2_canfd_vhal_grpc_aaos / プロファイル: AaosVhalCarService"
description: "E2E 6 境界レイテンシ・スループット・CCDF テール分布の計測サマリー"
tags: ["profiling", "AaosVhalCarService"]
---

# B-2 拡張ベンチマーク: CAN-FD → Remote VHAL (gRPC) → AAOS IVI 対比

[← 全シナリオ横断サマリーへ戻る](../README.md)

仮想化 AAOS（Trout Remote VHAL 構成）を想定し、CAN-FD 相当の車速・ギア・HVAC 信号を Remote VHAL（gRPC）および IN-PROC AIDL 経路で配送し、VUR（値変化時通知）・レート制限・LargeParcelable 閾値・AaosVhalCarService 境界遅延を評価するシナリオ。

- ラン ID: `b2_canfd_vhal_grpc_aaos-1798848018010` / シナリオ ID: `b2_canfd_vhal_grpc_aaos` / プロファイル: `AaosVhalCarService`
- ユースケース: `B-2` / トポロジ種別: `b2_canfd_vhal_grpc_aaos`

## エグゼクティブ KPI

- **50.40 ms ★**: E2E p99 遅延（p50: 20.32 ms / max: 50.40 ms）
- **PASS（超過 0 件）**: デッドライン 500.0 ms / ロス率 0.00%
- **958.1 msg/s**: 有効帯域 0.463 Mbps / 計測時間 23.0 ms
- **T2-T1 Ingress（99.0%）**: p99 最大寄与区間 / 有効 22 件

## 6 境界パイプラインとトポロジ経路

送信端 `T0` から受信アプリケーションコールバック `T5` までの 5 区間に、各区間の実測 `p50` / `p99` 遅延を対応付けています。最大寄与区間は `T2-T1 Ingress`（p99 比 99.0%）です。

```mermaid
flowchart LR
  subgraph sgTopo["トポロジ構成"]
    nd0["canfd_vehicle_bus<br/>can_fd_xl"]
    nd1["remote_vhal_host<br/>vhal"]
    nd2["aaos_vss_consumer<br/>grpc_vss"]
    nd0 -->|"vhal"| nd1
    nd1 -->|"grpc_vss"| nd2
  end
  subgraph sgPipe["6 境界遅延計測 (p50 / p99)"]
    t0["T0: 送信生成"]
    t1["T1: バス/UDP 受信"]
    t2["T2: HAL Ingress"]
    t3["T3: IPC Ready"]
    t4["T4: IPC 配送"]
    t5["T5: App CB"]
    t0 -->|"T1-T0<br/>285.7 µs / 351.5 µs"| t1
    t1 -->|"T2-T1<br/>19.89 ms / 50.04 ms"| t2
    t2 -->|"T3-T2<br/>0.0 µs / 0.0 µs"| t3
    t3 -->|"T4-T3<br/>48.0 µs / 48.2 µs"| t4
    t4 -->|"T5-T4<br/>46.1 µs / 114.0 µs"| t5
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

12 バケットの度数分布・累積割合（左）と、外れ値・テール遅延を捉えやすい対数縦軸の CCDF 超過確率曲線（右）です。E2E の IQR は `30.02 ms`、RFC 3550 ジッタは `1.08 ms` です。

![遅延分布ヒストグラムと CCDF テール曲線](./latency_ccdf.svg)

## 詳細統計・品質・計測環境

### 6 境界レイテンシ統計

| 区間              | 件数 | min        | p50        | p90        | p95        | p99        | p99.9      | p99.99     | max        | mean       | stddev     | IQR        | RFC3550 Jitter |
| :---------------- | ---: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | -------------: |
| `T5-T0_total`     | 22   | 20234.2 µs | 20316.2 µs | 50331.6 µs | 50364.4 µs | 50397.2 µs | 50397.2 µs | 50397.2 µs | 50397.2 µs | 33930.5 µs | 14948.2 µs | 30015.5 µs | 1078.7 µs      |
| `T1-T0_transport` | 22   | 146.4 µs   | 285.7 µs   | 337.1 µs   | 338.2 µs   | 351.5 µs   | 351.5 µs   | 351.5 µs   | 351.5 µs   | 248.4 µs   | 74.4 µs    | 141.6 µs   | 18.2 µs        |
| `T2-T1_ingress`   | 22   | 19824.6 µs | 19890.2 µs | 50036.7 µs | 50036.7 µs | 50036.7 µs | 50036.7 µs | 50036.7 µs | 50036.7 µs | 33577.5 µs | 15010.2 µs | 30146.6 µs | 1058.2 µs      |
| `T3-T2_hal_rate`  | 22   | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs         |
| `T4-T3_ipc`       | 22   | 48.0 µs    | 48.0 µs    | 48.2 µs    | 48.2 µs    | 48.2 µs    | 48.2 µs    | 48.2 µs    | 48.2 µs    | 48.1 µs    | 0.1 µs     | 0.1 µs     | 0.0 µs         |
| `T5-T4_scheduler` | 22   | 14.3 µs    | 46.1 µs    | 83.1 µs    | 114.0 µs   | 114.0 µs   | 114.0 µs   | 114.0 µs   | 114.0 µs   | 53.7 µs    | 27.8 µs    | 38.5 µs    | 22.7 µs        |

### スループット・品質・リソース指標

| 指標                                     | 実測値            |
| :--------------------------------------- | :---------------- |
| 有効サンプル数 / ドロップ数 / リング破棄 | 22 / 0 / 0        |
| ウォームアップ除外 / 非単調検出          | 0 / 0             |
| 計測時間                                 | 0.022962 s        |
| スループット                             | 958.10 msg/s      |
| 有効ペイロード帯域                       | 0.4627 Mbps       |
| ヘッダオーバーヘッド比                   | 31.97%            |
| ロス率（閾値）                           | 0.00%（<= 5.00%） |
| デッドライン超過件数 / 率                | 0 / 0.00%         |
| プロセス CPU 使用率 / Working Set        | 0.00% / 18.83 MiB |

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
