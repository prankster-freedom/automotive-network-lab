# ユーザー確認事項チェックリスト（Phase 4〜6 完了時点）

作成日時: 2027-01-01 00:55 JST  
対象 `main` コミット: `3013789`（PR #1〜#7 全 Rebase マージ・CI 全 PASS 済）

夜間自律実行にて **Phase 4（Step 4-4 UI/DTP）→ Phase 5（Tier 2）→ Phase 6（Tier 3・全 6 標準ベンチマーク完備）→ Phase 6 補完（L0 自動監査・UI トポロジ表示・L4 サンプル出力）** まで完走し、`main` へ統合済みです。  
外部 GUI ツールでの目視確認（L4）および次の方針判断が必要な事項を以下にまとめます。

---

## 1. L4 マイルストーン目視確認（外部 GUI ツール）

ローカルの **`m:\repos\automotive-network-lab\work\l4_samples\`** に、全 7 シナリオの実計測成果物（`capture.pcapng`, `trace.pftrace`, `summary.json`, `metrics.csv`）をあらかじめ出力済みです。

> 再生成したい場合（PowerShell）:
> ```powershell
> .\work\toolchains\invoke-dev.ps1 -Command "`$env:ANL_EXPORT_L4_SAMPLES_DIR = 'M:\repos\automotive-network-lab\work\l4_samples'; ctest --preset windows-clang-cl-release -R headless_scenarios_test --output-on-failure"
> ```

### 1.1 Wireshark での `.pcapng` 実デコード確認
- [ ] `work/l4_samples/a1_canfd_zcu_1722_someip/full_with_someip/capture.pcapng`（3,516 B）を Wireshark で開き、SocketCAN / CAN FD フレーム（32 フレーム）が正常デコードされることを確認
- [ ] `work/l4_samples/doip_uds_docan/capture.pcapng`（2,844 B）を Wireshark で開き、DoCAN / ISO-TP / UDS（`0x22 F1 90` 要求・応答）フレームが正常デコードされることを確認
- [ ] `work/l4_samples/a2_ctrl_xcp_can/capture.pcapng`（7,996 B）を Wireshark で開き、高優先制御 ID (`0x100` 系) と背景競合 ID (`0x600` 系) の CAN FD 調停順序を確認
- [ ] `work/l4_samples/b2_qnx_vs_hv_aaos/qnx_rt/capture.pcapng` および `hv_aaos/capture.pcapng`（各 4,028 B）を確認

### 1.2 Perfetto UI での `.pftrace` タイムライン実描画確認
[https://ui.perfetto.dev/](https://ui.perfetto.dev/) に以下をドラッグ＆ドロップし、6 境界（`T0〜T5`）スライスと区間遅延が視認できることを確認:
- [ ] `work/l4_samples/a1_canfd_zcu_1722_someip/full_with_someip/trace.pftrace`（12,186 B）
- [ ] `work/l4_samples/a2_ctrl_xcp_can/trace.pftrace`（28,291 B）
- [ ] `work/l4_samples/b1_adasis_dds_zenoh/fastdds/trace.pftrace` vs `zenoh/trace.pftrace`（各 5,295 B）
- [ ] `work/l4_samples/b2_qnx_vs_hv_aaos/qnx_rt/trace.pftrace` vs `hv_aaos/trace.pftrace`（各 ~11.7 KB）
- [ ] `work/l4_samples/c1_h3_pqc_sovd/hybrid_pqc/trace.pftrace` vs `classical/trace.pftrace`（各 ~2.8 KB）
- [ ] `work/l4_samples/c2_vss_uprotocol_mqtt/trace.pftrace`（3,835 B）

### 1.3 Lucivo での 4 種図解＋サイドカー JSON 実表示確認（全 6 プロトコル単位）
`tools/audit_repo.cjs` により全 6 単位の図 ID・サイドカー JSON 整合は L0 自動検査済みです。Lucivo（Web / VS Code 拡張等）で実描画と手動配置保存を確認してください:
- [ ] Tier 1: `protocols/can_uds_doip/README.md`（+ `README.lucivo-layout.json`）
- [ ] Tier 1: `protocols/someip_avtp/README.md`（+ `README.lucivo-layout.json`）
- [ ] Tier 2: `protocols/dds_zenoh/README.md`（+ `README.lucivo-layout.json`）
- [ ] Tier 2: `protocols/sovd_xcp/README.md`（+ `README.lucivo-layout.json`）
- [ ] Tier 3: `protocols/secoc_pqc/README.md`（+ `README.lucivo-layout.json`）
- [ ] Tier 3: `protocols/vss_mqtt_uprotocol/README.md`（+ `README.lucivo-layout.json`）

### 1.4 UI デザイン仕様（DTP）およびゲラ目視確認
- [ ] `doc/DTP/README.md` および `doc/DTP/features/e2e-workbench-ui.md` のデザイン方針確認
- [ ] ゲラ校正レポート: `work/dtp_review/2026-12-31-e2e-workbench-ui.md` および `work/dtp_review/galley/` 内の PNG（Light 1440 / Dark 1440 / Dark 900）を確認
- [ ] 必要に応じて PR #7 で追加したシナリオトポロジ構成プレビューカードを含めた実ブラウザ確認（`npm --prefix ui run dev`）

---

## 2. 環境・運用上の確認事項

### 2.1 ローカル Windows 端末の実行制御（未署名 CLI ブロック）
- **現象**: 本 PC では PowerShell から直接 `.\build\windows-clang-cl-release\bin\anl_engine.exe` や `anl_proto_runner.exe` を起動すると `Access is denied` となります。
- **判明した回避策**: **`ctest.exe`（VS Build Tools / CMake 配下プロセス）経由での起動はすべて許可される**ことを確認済みです（全 C++ テスト 31 本・`work/l4_samples/` 出力ともにローカル成功）。また GitHub Actions Windows ランナー CI では `anl_engine.exe` 直接起動で全 7 シナリオのスモーク通過を確認済みです。
- **確認事項**: ローカルで `anl_engine.exe serve` を常駐起動して実ブラウザから UI 操作したい場合、セキュリティソフト／WDAC 例外設定（`M:\repos\automotive-network-lab\build\` 配下の許可）を行うかご判断ください。

### 2.2 任意オプション機能（優先度判断）
以下は今回意図的に最小・安全構成（CI タイムアウト回避・ライセンス清浄性確保）として切り離した任意項目です。必要であれば次フェーズで追加できます:
1. **`gRPC 1.86.1` + `Protobuf 7.37.1`（vcpkg feature）**: Windows での初回ビルドが 30〜50 分かかり CI 45 分上限に抵触するリスクがあったため未導入。C-2 は `OpenSSL 3.5` SecOC + `uProtocol` バイナリ封入 + `paho-mqttpp3 1.7.0` MQTT 5.0 で完全実装済。gRPC ホップ比較や `up-spec` 公式 `.proto` 生成が必要かご判断ください。
2. **比較用オプション OSS**: `Cyclone DDS 11.1.1`（Fast-DDS との対比用）、`msquic 2.4.8`（ngtcp2 との対比用）、外部 `mosquitto.exe` / `WinDivert`（非同梱・手動連携）。
3. **リリース版管理**: 現在 `0.1.0` 開発中です。L4 目視確認が完了したタイミングで `v0.1.0` リリースタグ作成および GitHub Release 発行を行うか、Phase 7（Ubuntu 24.04+ フォーク）へ進むかご判断ください。
