# 検証成果物・L4 確認サンプル一覧（共有用ブランチ）

作成日時: 2027-01-01 03:07 JST  
対象版: `v0.1.0`（`main` `e4fc349`）

ローカルの `work/` に生成されたテスト結果・L4 目視確認用サンプル・DTP ゲラ画像を、他端末およびリモートエージェントから参照できるように格納した共有フォルダです（ローカルツールチェーン `work/toolchains/` と PR 下書き `work/pr_bodies/` は除外しています）。

## フォルダ構成

| パス                       | 内容                                                                                                                                      | 主な確認ツール |
| :------------------------- | :---------------------------------------------------------------------------------------------------------------------------------------- | :------------- |
| `test-results/l4_samples/` | 全 7 標準シナリオ（`A-1`, `DoIP/UDS`, `A-2`, `B-1`, `B-2`, `C-1`, `C-2`）の `capture.pcapng` / `trace.pftrace` / `summary.json` / `metrics.csv` | Wireshark / Perfetto UI (`ui.perfetto.dev`) |
| `test-results/dtp_review/` | UI デザインゲラ校正レポート（`2026-12-31-e2e-workbench-ui.md`）および初校（`galley_rev1/`）・再校（`galley/`）スクリーンショット PNG 6 枚 | 画像ビューア   |
| `test-results/test/`       | L2 結合テスト（`doip_uds_docan`, `perfetto_export`, `vcan_pcapng`, `someip_*`）の出力サンプル                                             | Wireshark / Perfetto UI / テキストエディタ |
| `test-results/test_result/` | Tier 1 テスト実施記録（`2026-12-31-tier1-protocols.md`）                                                                                 | Markdown ビューア |
