# automotive-network-lab

版: **0.2.0**

PC 1 台完結で車載ネットワークプロトコルの単体リファレンス実装・4 種図解（Lucivo 互換）・組み合わせ E2E 性能評価ワークベンチを提供する実験環境です。

## 対象範囲（現状）

- **完了（Phase 0〜4: Tier 1 MVP）**:
  - 調査統合・仕様書（SRS / ADS / DTP）・ビルド骨格・コア基盤 4 モジュール・Windows `clang-cl` CI
  - `engine/gateway`・Tier 1 プロトコル（`can_uds_doip`・`someip_avtp`）・単体実行 CLI `anl_proto_runner`・4 種図解＋Lucivo サイドカー JSON
  - `engine/control`（REST/WS 制御サーバー・宣言的 E2E シナリオ読込・構成差分比較・ヘッドレス CLI `anl_engine`）・最小 E2E 2 シナリオ（`CAN FD → ZCU → 1722/SOME/IP`、`DoIP → UDS/DoCAN`）
  - `ui/`（Node.js 26 LTS + TypeScript + Vite 制御・可視化ワークベンチ MVP）・L0〜L3 自動テスト（C++ L1 13 本・L2 10 本・L3 1 本、UI Vitest 8 本・Playwright L3）
- **完了（Phase 5: Tier 2 拡張）**: `engine/adapters/soa_diag_xcp`（`Fast DDS 3.6.3`・`Eclipse Zenoh 1.10.2`・`ASAM SOVD/SOVD2UDS`・`Vector XCPlite V2.5.0`）・4 種図解リファレンス（`protocols/dds_zenoh/`, `protocols/sovd_xcp/`）・標準ベンチマーク `A-2`/`B-1`
- **完了（Phase 6: Tier 3 拡張）**: `engine/adapters/sec_v2c`（`OpenSSL 3.5.10` SecOC/CANsec/PQC `X25519MLKEM768`・`ML-DSA-44`、`ngtcp2 1.27.1` + `nghttp3 1.20.0` HTTP/3 QUIC、COVESA VSS + uProtocol + `paho-mqttpp3 1.7.0` MQTT 5.0、LIN/10BASE-T1S PLCA/TSN 論理スロットモデル）・4 種図解リファレンス（`protocols/secoc_pqc/`, `protocols/vss_mqtt_uprotocol/`）・標準ベンチマーク `B-2`/`C-1`/`C-2`（全 6 種標準シナリオ完備）
- **完了（gRPC / AAOS vHAL 拡張・UI 改善・Canary 運用）**: `engine/adapters/grpc_vhal`（`gRPC 1.86.1` + `Protobuf 7.37.1` による COVESA VSS Databroker `grpc_vss` および AAOS Remote Vehicle HAL / IN-PROC AIDL 模擬 `vhal`）・4 種図解リファレンス（`protocols/grpc_vss/`, `protocols/vhal/`）・拡張シナリオ `b2_canfd_vhal_grpc_aaos` / `c2_vss_grpc_mqtt_v2c`（全 8 プロトコルリファレンス・9 シナリオ、C++ L1 17 本・L2 15 本・L3 1 スイート 9 本）

## ビルド・テスト手順（Windows 10/11 x64 初版）

前提: Visual Studio Build Tools（MSVC x64）、LLVM `clang-cl`、CMake 3.30+、Ninja、`vcpkg`（環境変数 `VCPKG_ROOT` 設定済）、`Node.js 26 LTS`。

```powershell
# C++ エンジン（Developer PowerShell for VS または vcvars64.bat 適用後）
cmake --preset windows-clang-cl-release
cmake --build --preset windows-clang-cl-release --parallel
ctest --preset windows-clang-cl-release -L L1 --output-on-failure
ctest --preset windows-clang-cl-release -L L2 --output-on-failure
ctest --preset windows-clang-cl-release -L L3 --output-on-failure

# ヘッドレス E2E 実行 / 制御サーバー起動
.\build\windows-clang-cl-release\bin\anl_engine.exe run --scenario scenarios/topologies/canfd_zcu_1722_someip.json --out-dir work/runs/demo
.\build\windows-clang-cl-release\bin\anl_engine.exe serve --port 8080 --ws-port 8081

# L0 リポジトリ整合監査（Lucivo 4 種図解・全シナリオ JSON・ライセンス清浄性・相対リンク）
node tools/audit_repo.cjs

# TypeScript UI（別ターミナル）
npm --prefix ui ci
npm --prefix ui run build
npm --prefix ui test
npm --prefix ui run test:e2e
npm --prefix ui run dev
```

## ビルド・テスト手順（Linux 開発・事前検証用）

前提: `clang-19+` / `clang++-19+`（`glaze 9.1.0` が C++23 `<expected>` / `__cpp_concepts >= 202002L` を要求するため `clang 18` 以前は不可）、CMake 3.30+、Ninja、`vcpkg`（環境変数 `VCPKG_ROOT` 設定済）。

```bash
cmake --preset linux-clang-release
cmake --build --preset linux-clang-release --parallel
ctest --preset linux-clang-release -L L1 --output-on-failure
ctest --preset linux-clang-release -L L2 --output-on-failure
ctest --preset linux-clang-release -L L3 --output-on-failure
```

## 主なドキュメント

- 要求仕様書: [`doc/SRS.md`](doc/SRS.md)
- アーキテクチャ設計仕様書: [`doc/ADS.md`](doc/ADS.md)
- UI デザイン仕様書（DTP）: [`doc/DTP/README.md`](doc/DTP/README.md)
- テスト仕様書目次: [`doc/5.test_spec/README.md`](doc/5.test_spec/README.md)
- Tier 1 単体リファレンス: [`protocols/can_uds_doip/README.md`](protocols/can_uds_doip/README.md) / [`protocols/someip_avtp/README.md`](protocols/someip_avtp/README.md)
- Tier 2 単体リファレンス: [`protocols/dds_zenoh/README.md`](protocols/dds_zenoh/README.md) / [`protocols/sovd_xcp/README.md`](protocols/sovd_xcp/README.md)
- Tier 3 単体リファレンス: [`protocols/secoc_pqc/README.md`](protocols/secoc_pqc/README.md) / [`protocols/vss_mqtt_uprotocol/README.md`](protocols/vss_mqtt_uprotocol/README.md)
- gRPC / AAOS vHAL リファレンス: [`protocols/grpc_vss/README.md`](protocols/grpc_vss/README.md) / [`protocols/vhal/README.md`](protocols/vhal/README.md)
- プロファイリング実測サンプル集（Lucivo 対応レポート・グラフ）: [`samples/profiling/README.md`](samples/profiling/README.md)
- リポジトリ固有規約: [`AGENTS.repo.md`](AGENTS.repo.md)
- 調査統合レポート: [`web-investigation/phase3-synthesis.md`](web-investigation/phase3-synthesis.md)

## リリースノート

全履歴は [release-notes.md](release-notes.md) を参照してください。

### 0.2.0（2027-01-01）

- feat: COVESA VSS（Kuksa.val v2 互換）gRPC Databroker および Virtualized AAOS Vehicle HAL（Remote gRPC / IN-PROC AIDL 模擬）の単体リファレンス実装、4 種図解リファレンス、および E2E 比較シナリオ 2 種を追加しました
- feat: ヘッドレス計測エンジンおよび単体プロトコル実行 CLI にバージョン表示オプション（`--version` / `-V`）を追加しました
- fix: Web ワークベンチ UI において、リアルタイム計測中の操作状態（フォーカス・スライダ操作・系列表示切替）の維持、実行中の開始条件ロック、単一サンプル受信時のグラフ描画、大遅延時の表示単位（`µs` / `ms`）自動統一、ジッタ注入・副統計表示・過去ラン成果物の参照とパスコピー・再接続導線、およびタブレット・モバイル幅でのレスポンシブ表示を改善しました

### 0.1.0（2027-01-01）

- feat: CAN/FD/XL・UDS/DoCAN・DoIP・SOME/IP・IEEE 1722 ACF・Fast DDS・Zenoh・ASAM SOVD/SOVD2UDS・XCP・SecOC/PQC・HTTP/3 (QUIC)・VSS/uProtocol/MQTT 5.0 の単体リファレンス実装および 4 種図解リファレンスを追加しました
- feat: 6 境界遅延計測・Platform Profile 模擬・動的障害注入・構成差し替え差分比較・全 6 種の標準ベンチマークシナリオに対応したヘッドレス E2E 計測エンジンおよび Web ワークベンチ UI を追加しました
- feat: Wireshark（`.pcapng`）・Perfetto UI（`.pftrace`）・JSON/CSV 向けの計測アーティファクト出力機能を追加しました
