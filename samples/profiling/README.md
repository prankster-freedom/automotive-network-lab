# プロファイリング実測サンプル集（全 9 標準シナリオ）

採取日時: `2027-01-02 09:00 JST`（GitHub Actions Windows ランナー `windows-latest` / CI Run `#53219180801`）  
対象エンジン: `canary`（増分 1 反映済み: `0.0 µs` ゼロ遅延精度・`p90`/`p99.99`・CCDF 12 バケット・デッドライン超過統計・`E2E_total`/`packet_dropped` 付き Perfetto 出力）

## 1. 格納ファイル構成

各シナリオフォルダ配下に、以下の 4 成果物（`canfd_zcu` は動的生成 `vsomeip/vsomeip_config.json` 含む）を格納しています。

- `summary.json`: 全体＋5 区間（`T1-T0`〜`T5-T4`）の統計（`min / p50 / p90 / p95 / p99 / p99.9 / p99.99 / max / mean / stddev / IQR / RFC3550 jitter`）、デッドライン統計、`latency_histogram`（CCDF）、タイマー自己診断（`clock_diag`）
- `metrics.csv`: 全体＋5 区間の CSV 統計表（Excel / Python 等での直接解析用）
- `trace.pftrace`: [Perfetto UI](https://ui.perfetto.dev/) へドラッグ＆ドロップして 6 境界タイムラインと `E2E_total` / `packet_dropped` を確認可能
- `capture.pcapng`: Wireshark で開けるパケットキャプチャ（SecOC は [`tools/wireshark/README.md`](../../tools/wireshark/README.md) の補助 Lua ディセクタ併用可）

## 2. 全 9 シナリオ実測サマリー

| フォルダ                       | シナリオ ID                  | Platform Profile     | 件数 | `p50` (µs) | `p90` (µs) | `p99` (µs) | `max` (µs) | Deadline (µs) | 逸脱数 | CCDF バケット |
| :----------------------------- | :--------------------------- | :------------------- | ---: | ---------: | ---------: | ---------: | ---------: | ------------: | -----: | ------------: |
| [`a2_xcp/`](a2_xcp/)           | `a2_ctrl_xcp_can_contention` | `Qnx8IoSockRt`       | 82   | 72,155.1   | 88,277.0   | 92,078.1   | 92,274.7   | 250,000       | 0      | 12            |
| [`b1_adasis/`](b1_adasis/)     | `b1_adasis_someip_dds_zenoh` | `NativeBaseline`     | 24   | 114.1      | 120.8      | 122.3      | 122.3      | 300,000       | 0      | 12            |
| [`b2_qnx_aaos/`](b2_qnx_aaos/) | `b2_qnx_meter_vs_hv_aaos_ivi` | `AaosVhalCarService` | 32  | 293,077.0  | 448,790.5  | 484,180.0  | 484,180.0  | 500,000       | 0      | 12            |
| [`b2_vhal_grpc/`](b2_vhal_grpc/) | `b2_canfd_vhal_grpc_aaos`  | `AaosVhalCarService` | 22   | 20,316.2   | 50,331.6   | 50,397.2   | 50,397.2   | 500,000       | 0      | 12            |
| [`c1_h3_pqc/`](c1_h3_pqc/)     | `c1_h3_vs_tcp_sovd_pqc_diag` | `NativeBaseline`     | 12   | 1,758.2    | 64,716.8   | 140,509.2  | 140,509.2  | 500,000       | 0      | 12            |
| [`c2_vss_grpc/`](c2_vss_grpc/) | `c2_vss_grpc_mqtt_v2c`       | `NativeBaseline`     | 18   | 504.1      | 2,652.2    | 2,705.4    | 2,705.4    | 500,000       | 0      | 12            |
| [`c2_vss_mqtt/`](c2_vss_mqtt/) | `c2_vss_uprotocol_mqtt_v2c`  | `NativeBaseline`     | 16   | 2,402.3    | 2,439.2    | 2,463.7    | 2,463.7    | 500,000       | 0      | 12            |
| [`canfd_zcu/`](canfd_zcu/)     | `canfd_zcu_1722_someip`      | `NativeBaseline`     | 34   | 15,007.7   | 29,016.1   | 32,014.3   | 32,014.3   | 250,000       | 0      | 12            |
| [`doip_uds/`](doip_uds/)       | `doip_uds_docan`             | `NativeBaseline`     | 12   | 55,803.9   | 55,803.9   | 55,803.9   | 55,803.9   | 500,000       | 0      | 12            |

## 3. 注目ポイント（`gRPC` / `vHAL` / `SOME/IP`）

- **`b2_vhal_grpc`（[`summary.json`](b2_vhal_grpc/summary.json) / [`metrics.csv`](b2_vhal_grpc/metrics.csv)）**: Stage B 二重適用抑止により `T3-T2_hal_rate` が正確に `0.000 µs` として記録され、`T2-T1_ingress`（VirtIO/受信バッチ）と `T4-T3_ipc`（Binder/SHM）の寄与が分離確認できます。
- **`c2_vss_grpc`（[`summary.json`](c2_vss_grpc/summary.json)）**: `c2_vss_mqtt` との比較で、VSS gRPC Databroker 経由の `p50`（504.1 µs）とテール分布（12 バケット CCDF）を確認できます。
- **`canfd_zcu`（[`summary.json`](canfd_zcu/summary.json) / [`vsomeip/vsomeip_config.json`](canfd_zcu/vsomeip/vsomeip_config.json)）**: `vsomeip` の動的生成設定（SOME/IP-TP 含む）と ZCU→HPC 間の 6 境界計測結果を確認できます。
