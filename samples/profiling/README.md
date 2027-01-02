---
title: "プロファイリング実測サンプル集（全 9 シナリオ）"
subtitle: "6 境界 E2E レイテンシ横断比較と Lucivo 個別レポート集"
description: "automotive-network-lab 全標準シナリオの計測サマリー MD・SVG グラフ・Perfetto/Wireshark 成果物"
tags: ["profiling", "benchmarks", "lucivo"]
---

# プロファイリング実測サンプル集（全 9 標準シナリオ）

採取日時: `2027-01-02 09:00 JST`（クラウド Windows ランナー: GitHub Actions `windows-latest` / CI Run `#53219180801` / `clang-cl` リリースビルド）

## エグゼクティブ KPI

- **9 / 9 PASS ★**: デッドライン超過 0 件・最大ロス率 0.00%
- **114.1 µs 〜 484.2 ms**: E2E 遅延レンジ（最小 p50〜最大 p99）
- **252 件**: 全 9 シナリオ合計の有効計測サンプル数
- **7 種 / シナリオ**: `summary.md`・SVG 2 種・JSON・CSV・`pftrace`・`pcapng`

## ベンチマーク体系とシナリオマップ

各ユースケース（制御系 `A-1/A-2`、ゾーン/コックピット系 `B-1/B-2`、診断/V2C 系 `C-1/C-2`）の標準シナリオを 1 フォルダ 1 ランで整理しています。各ノードに実測 `p50 / p99` を付記しています。

```mermaid
flowchart LR
  subgraph sgA["A 系: 制御 / ZCU / XCP"]
    sgAn0["a2_xcp (A-2)<br/>p50 72.16 ms / p99 92.08 ms"]
    sgAn1["canfd_zcu (A-1)<br/>p50 15.01 ms / p99 32.01 ms"]
  end
  subgraph sgB["B 系: ADASIS / QNX / AAOS / vHAL"]
    sgBn0["b1_adasis (B-1)<br/>p50 114.1 µs / p99 122.3 µs"]
    sgBn1["b2_qnx_aaos (B-2)<br/>p50 293.1 ms / p99 484.2 ms"]
    sgBn2["b2_vhal_grpc (B-2)<br/>p50 20.32 ms / p99 50.40 ms"]
  end
  subgraph sgC["C 系: DoIP / HTTP/3 / VSS / V2C"]
    sgCn0["c1_h3_pqc (C-1)<br/>p50 1.76 ms / p99 140.5 ms"]
    sgCn1["c2_vss_grpc (C-2)<br/>p50 504.1 µs / p99 2.71 ms"]
    sgCn2["c2_vss_mqtt (C-2)<br/>p50 2.40 ms / p99 2.46 ms"]
    sgCn3["doip_uds (C-1)<br/>p50 55.80 ms / p99 55.80 ms"]
  end
  classDef ok fill:#eff6ff,stroke:#2563eb,color:#0f172a
```

## 全 9 シナリオ E2E 遅延横断比較（対数スケール）

最小の `b1_adasis`（百 µs 帯）から最大の `b2_qnx_aaos`（数百 ms 帯）まで 3 桁以上の差を同一画面で比較できるよう、対数横軸で `p50`・`p90`・`p99`・`max` と各 `Deadline` 閾値を重ねています。

![全 9 シナリオ E2E 遅延横断比較](./overview_latency_comparison.svg)

## 5 区間ボトルネック寄与率の横断比較

E2E の `p99` 遅延を 5 区間（`T1-T0`〜`T5-T4`）に分解した 100% スタック棒グラフです。通信経路が支配的なシナリオと、`T2-T1 Ingress` や `T4-T3 IPC` がボトルネックとなるシナリオの違いを一目で判別できます。

![全 9 シナリオ 5 区間寄与率比較](./overview_segment_share.svg)

## 注目アーキテクチャ対比（vHAL / gRPC / MQTT / Hypervisor）

`b2_vhal_grpc` は Stage B 二重適用抑止により `T3-T2_hal_rate` が正確に `0.0 µs` となり、`T2-T1`（受信バッチ）と `T4-T3`（Binder/SHM）を分離観測できます。`c2_vss_grpc` は `c2_vss_mqtt` と比較して低い中央値 `p50` と異なるテール分布を示します。

![注目アーキテクチャ対比](./overview_protocol_pairs.svg)

## シナリオ別サマリー・詳細レポート一覧

| シナリオ      | UC    | Profile              | 件数 | p50      | p90      | p99      | max      | Deadline | 判定 | 個別レポート / 成果物                                                                                                                                                                  |
| :------------ | :---- | :------------------- | ---: | -------: | -------: | -------: | -------: | -------: | :--- | :------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `a2_xcp`      | `A-2` | `Qnx8IoSockRt`       | 82   | 72.16 ms | 88.28 ms | 92.08 ms | 92.27 ms | 250.0 ms | PASS | [summary.md](a2_xcp/summary.md) / [JSON](a2_xcp/summary.json) / [CSV](a2_xcp/metrics.csv) / [pftrace](a2_xcp/trace.pftrace) / [pcapng](a2_xcp/capture.pcapng)                          |
| `b1_adasis`   | `B-1` | `NativeBaseline`     | 24   | 114.1 µs | 120.8 µs | 122.3 µs | 122.3 µs | 300.0 ms | PASS | [summary.md](b1_adasis/summary.md) / [JSON](b1_adasis/summary.json) / [CSV](b1_adasis/metrics.csv) / [pftrace](b1_adasis/trace.pftrace) / [pcapng](b1_adasis/capture.pcapng)           |
| `b2_qnx_aaos` | `B-2` | `AaosVhalCarService` | 32   | 293.1 ms | 448.8 ms | 484.2 ms | 484.2 ms | 500.0 ms | PASS | [summary.md](b2_qnx_aaos/summary.md) / [JSON](b2_qnx_aaos/summary.json) / [CSV](b2_qnx_aaos/metrics.csv) / [pftrace](b2_qnx_aaos/trace.pftrace) / [pcapng](b2_qnx_aaos/capture.pcapng) |
| `b2_vhal_grpc` | `B-2` | `AaosVhalCarService` | 22  | 20.32 ms | 50.33 ms | 50.40 ms | 50.40 ms | 500.0 ms | PASS | [summary.md](b2_vhal_grpc/summary.md) / [JSON](b2_vhal_grpc/summary.json) / [CSV](b2_vhal_grpc/metrics.csv) / [pftrace](b2_vhal_grpc/trace.pftrace) / [pcapng](b2_vhal_grpc/capture.pcapng) |
| `c1_h3_pqc`   | `C-1` | `NativeBaseline`     | 12   | 1.76 ms  | 64.72 ms | 140.5 ms | 140.5 ms | 500.0 ms | PASS | [summary.md](c1_h3_pqc/summary.md) / [JSON](c1_h3_pqc/summary.json) / [CSV](c1_h3_pqc/metrics.csv) / [pftrace](c1_h3_pqc/trace.pftrace) / [pcapng](c1_h3_pqc/capture.pcapng)           |
| `c2_vss_grpc` | `C-2` | `NativeBaseline`     | 18   | 504.1 µs | 2.65 ms  | 2.71 ms  | 2.71 ms  | 500.0 ms | PASS | [summary.md](c2_vss_grpc/summary.md) / [JSON](c2_vss_grpc/summary.json) / [CSV](c2_vss_grpc/metrics.csv) / [pftrace](c2_vss_grpc/trace.pftrace) / [pcapng](c2_vss_grpc/capture.pcapng) |
| `c2_vss_mqtt` | `C-2` | `NativeBaseline`     | 16   | 2.40 ms  | 2.44 ms  | 2.46 ms  | 2.46 ms  | 500.0 ms | PASS | [summary.md](c2_vss_mqtt/summary.md) / [JSON](c2_vss_mqtt/summary.json) / [CSV](c2_vss_mqtt/metrics.csv) / [pftrace](c2_vss_mqtt/trace.pftrace) / [pcapng](c2_vss_mqtt/capture.pcapng) |
| `canfd_zcu`   | `A-1` | `NativeBaseline`     | 34   | 15.01 ms | 29.02 ms | 32.01 ms | 32.01 ms | 250.0 ms | PASS | [summary.md](canfd_zcu/summary.md) / [JSON](canfd_zcu/summary.json) / [CSV](canfd_zcu/metrics.csv) / [pftrace](canfd_zcu/trace.pftrace) / [pcapng](canfd_zcu/capture.pcapng) / [vsomeip](canfd_zcu/vsomeip/vsomeip_config.json) |
| `doip_uds`    | `C-1` | `NativeBaseline`     | 12   | 55.80 ms | 55.80 ms | 55.80 ms | 55.80 ms | 500.0 ms | PASS | [summary.md](doip_uds/summary.md) / [JSON](doip_uds/summary.json) / [CSV](doip_uds/metrics.csv) / [pftrace](doip_uds/trace.pftrace) / [pcapng](doip_uds/capture.pcapng)                |

## 計測環境と Lucivo での閲覧方法

- **計測 OS / タイマー**: `Windows` / クロック周波数 `10,000,000 Hz` / 方式 `QPC + WaitableTimerExW + spin hybrid`（端末名・内部識別情報は非記載）
- **Lucivo フォルダ閲覧**: `samples/profiling/` フォルダを Lucivo へドラッグ＆ドロップするか、GitHub の `tree` URL（`samples/profiling`）を開くと左サイドバーから本ページと全 9 シナリオの `summary.md` をワンクリックで回遊できます。
- **Visual モード活用**: 本レポートの KPI 章（4 列メトリクスカード）および解説＋図版章（左右 2 段組み）は Lucivo の Visual モード・ステージ発表へ自動昇格します。
- **画像形式補足**: グラフは全提供形態（Web / ZIP / VS Code 拡張）と PDF 印刷で崩れない自己完結型 `.svg` を標準出力しています。Wireshark / Perfetto のスクリーンショット等を `.png` や `.jxl`（JPEG XL）で追記する場合も、同フォルダへ配置して標準 Markdown 画像記法でそのまま埋め込めます。
- **外部ツール解析**: `trace.pftrace` は [Perfetto UI](https://ui.perfetto.dev/)、`capture.pcapng` は Wireshark（SecOC は [`tools/wireshark/README.md`](../../tools/wireshark/README.md) の Lua ディセクタ併用可）で確認できます。

再生成コマンド: `node tools/generate_profiling_reports.cjs`
