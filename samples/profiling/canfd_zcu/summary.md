---
title: "A-1 最小 E2E: CAN FD → ZCU → IEEE 1722 ACF / SOME/IP"
subtitle: "シナリオ: canfd_zcu_1722_someip / プロファイル: NativeBaseline"
description: "E2E 6 境界レイテンシ・スループット・CCDF テール分布の計測サマリー"
tags: ["profiling", "NativeBaseline"]
---

# A-1 最小 E2E: CAN FD → ZCU → IEEE 1722 ACF / SOME/IP

[← 全シナリオ横断サマリーへ戻る](../README.md)

車載制御フレームを CAN FD 仮想バスから ZCU Gateway で受信し、Platform Profile（6 境界模擬）を経由して IEEE 1722 ACF-CAN (UDP) および SOME/IP へ中継する最小 E2E トポロジ。

- ラン ID: `canfd_zcu_1722_someip-1798848017378` / シナリオ ID: `canfd_zcu_1722_someip` / プロファイル: `NativeBaseline`
- ユースケース: `A-1` / トポロジ種別: `canfd_zcu_1722_someip`

## エグゼクティブ KPI

- **32.01 ms ★**: E2E p99 遅延（p50: 15.01 ms / max: 32.01 ms）
- **PASS（超過 0 件）**: デッドライン 250.0 ms / ロス率 0.00%
- **243.8 msg/s**: 有効帯域 0.007 Mbps / 計測時間 139.4 ms
- **T1-T0 Transport（99.6%）**: p99 最大寄与区間 / 有効 34 件

## 6 境界パイプラインとトポロジ経路

送信端 `T0` から受信アプリケーションコールバック `T5` までの 5 区間に、各区間の実測 `p50` / `p99` 遅延を対応付けています。最大寄与区間は `T1-T0 Transport`（p99 比 99.6%）です。

```mermaid
flowchart LR
  subgraph sgTopo["トポロジ構成"]
    nd0["ecu_ctrl<br/>can_fd_xl"]
    nd1["zcu_gw<br/>avtp_1722"]
    nd2["central_hpc<br/>someip"]
    nd0 -->|"can_fd_xl"| nd1
    nd1 -->|"avtp_1722"| nd2
  end
  subgraph sgPipe["6 境界遅延計測 (p50 / p99)"]
    t0["T0: 送信生成"]
    t1["T1: バス/UDP 受信"]
    t2["T2: HAL Ingress"]
    t3["T3: IPC Ready"]
    t4["T4: IPC 配送"]
    t5["T5: App CB"]
    t0 -->|"T1-T0<br/>15.01 ms / 32.01 ms"| t1
    t1 -->|"T2-T1<br/>0.0 µs / 0.0 µs"| t2
    t2 -->|"T3-T2<br/>0.0 µs / 0.0 µs"| t3
    t3 -->|"T4-T3<br/>0.0 µs / 140.9 µs"| t4
    t4 -->|"T5-T4<br/>0.0 µs / 0.0 µs"| t5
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

12 バケットの度数分布・累積割合（左）と、外れ値・テール遅延を捉えやすい対数縦軸の CCDF 超過確率曲線（右）です。E2E の IQR は `17.00 ms`、RFC 3550 ジッタは `807.1 µs` です。

![遅延分布ヒストグラムと CCDF テール曲線](./latency_ccdf.svg)

## 詳細統計・品質・計測環境

### 6 境界レイテンシ統計

| 区間              | 件数 | min      | p50        | p90        | p95        | p99        | p99.9      | p99.99     | max        | mean       | stddev    | IQR        | RFC3550 Jitter |
| :---------------- | ---: | -------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | ---------: | --------: | ---------: | -------------: |
| `T5-T0_total`     | 34   | 221.1 µs | 15007.7 µs | 29016.1 µs | 30015.5 µs | 32014.3 µs | 32014.3 µs | 32014.3 µs | 32014.3 µs | 15552.2 µs | 9724.9 µs | 17002.5 µs | 807.1 µs       |
| `T1-T0_transport` | 34   | 150.0 µs | 15007.7 µs | 29016.1 µs | 30015.5 µs | 32014.3 µs | 32014.3 µs | 32014.3 µs | 32014.3 µs | 15546.0 µs | 9734.6 µs | 17002.5 µs | 811.0 µs       |
| `T2-T1_ingress`   | 34   | 0.0 µs   | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs    | 0.0 µs     | 0.0 µs         |
| `T3-T2_hal_rate`  | 34   | 0.0 µs   | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs    | 0.0 µs     | 0.0 µs         |
| `T4-T3_ipc`       | 34   | 0.0 µs   | 0.0 µs     | 0.0 µs     | 0.0 µs     | 140.9 µs   | 140.9 µs   | 140.9 µs   | 140.9 µs   | 6.2 µs     | 26.3 µs   | 0.0 µs     | 12.6 µs        |
| `T5-T4_scheduler` | 34   | 0.0 µs   | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs     | 0.0 µs    | 0.0 µs     | 0.0 µs         |

### スループット・品質・リソース指標

| 指標                                     | 実測値            |
| :--------------------------------------- | :---------------- |
| 有効サンプル数 / ドロップ数 / リング破棄 | 34 / 0 / 0        |
| ウォームアップ除外 / 非単調検出          | 0 / 0             |
| 計測時間                                 | 0.139435 s        |
| スループット                             | 243.84 msg/s      |
| 有効ペイロード帯域                       | 0.0073 Mbps       |
| ヘッダオーバーヘッド比                   | 20.00%            |
| ロス率（閾値）                           | 0.00%（<= 5.00%） |
| デッドライン超過件数 / 率                | 0 / 0.00%         |
| プロセス CPU 使用率 / Working Set        | 0.00% / 18.07 MiB |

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

| ファイル                                                       | 用途                                           |
| :------------------------------------------------------------- | :--------------------------------------------- |
| [`summary.json`](./summary.json)                               | 機械可読な集計 JSON（比較 CLI・外部連携用）    |
| [`metrics.csv`](./metrics.csv)                                 | 全体＋5 区間の統計 CSV                         |
| [`trace.pftrace`](./trace.pftrace)                             | Perfetto UI 相関トレース                       |
| [`capture.pcapng`](./capture.pcapng)                           | Wireshark パケットキャプチャ                   |
| [`latency_breakdown.svg`](./latency_breakdown.svg)             | 区間別寄与率・分位点比較グラフ（SVG）          |
| [`latency_ccdf.svg`](./latency_ccdf.svg)                       | ヒストグラム・CCDF テール曲線グラフ（SVG）     |
| [`vsomeip/vsomeip_config.json`](./vsomeip/vsomeip_config.json) | 動的生成された vsomeip 設定（SOME/IP-TP 含む） |

※ Wireshark や Perfetto UI のスクリーンショットを `.png` や `.jxl`（JPEG XL）で同フォルダへ保存し、標準 Markdown の画像リンクで追記すると Lucivo でそのまま統合閲覧できます。
