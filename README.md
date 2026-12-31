# automotive-network-lab

版: **0.1.0**（MVP 開発中・未リリース）

PC 1 台完結で車載ネットワークプロトコルの単体リファレンス実装・4 種図解（Lucivo 互換）・組み合わせ E2E 性能評価ワークベンチを提供する実験環境です。

## 対象範囲（現状）

- **完了（Phase 0〜3・Step 4-1〜4-2）**: 調査統合・仕様書（SRS/ADS）・ビルド骨格・コア基盤 4 モジュール（L1 8 本・L2 5 本）・Windows `clang-cl` CI
- **実装中（Phase 4 / Step 4-3）**: `engine/gateway`・Tier 1 プロトコル（`can_uds_doip`・`someip_avtp`）・単体実行 CLI `anl_proto_runner`・4 種図解＋Lucivo サイドカー JSON（L1 11 本・L2 9 本）
- **次工程（Step 4-4）**: 最小 E2E ワークベンチ・REST/WS 制御サーバー・TypeScript UI MVP・L3 検証

## ビルド・テスト手順（Windows 10/11 x64 初版）

前提: Visual Studio Build Tools（MSVC x64）、LLVM `clang-cl`、CMake 3.30+、Ninja、`vcpkg`（環境変数 `VCPKG_ROOT` 設定済）。

```powershell
# Developer PowerShell for VS（または vcvars64.bat 適用後）
cmake --preset windows-clang-cl-release
cmake --build --preset windows-clang-cl-release --parallel
ctest --preset windows-clang-cl-release -L L1 --output-on-failure
ctest --preset windows-clang-cl-release -L L2 --output-on-failure
```

## ビルド・テスト手順（Linux 開発・事前検証用）

前提: `clang-19+` / `clang++-19+`（`glaze 9.1.0` が C++23 `<expected>` / `__cpp_concepts >= 202002L` を要求するため `clang 18` 以前は不可）、CMake 3.30+、Ninja、`vcpkg`（環境変数 `VCPKG_ROOT` 設定済）。

```bash
cmake --preset linux-clang-release
cmake --build --preset linux-clang-release --parallel
ctest --preset linux-clang-release -L L1 --output-on-failure
ctest --preset linux-clang-release -L L2 --output-on-failure
```

## 主なドキュメント

- 要求仕様書: [`doc/SRS.md`](doc/SRS.md)
- アーキテクチャ設計仕様書: [`doc/ADS.md`](doc/ADS.md)
- テスト仕様書目次: [`doc/5.test_spec/README.md`](doc/5.test_spec/README.md)
- Tier 1 単体リファレンス: [`protocols/can_uds_doip/README.md`](protocols/can_uds_doip/README.md) / [`protocols/someip_avtp/README.md`](protocols/someip_avtp/README.md)
- リポジトリ固有規約: [`AGENTS.repo.md`](AGENTS.repo.md)
- 調査統合レポート: [`web-investigation/phase3-synthesis.md`](web-investigation/phase3-synthesis.md)

## リリースノート

### 未リリース（0.1.0 開発中）

- build: CMake 3.30+ / Ninja / vcpkg（`hdr-histogram`・`glaze`・`gtest`・Boost・`Perfetto C SDK v60.0`・`iso14229 0.11.0`・`Open1722 v0.9.8`・`vsomeip 3.8.0`）ビルド骨格と Windows `clang-cl` CI を追加
- feat(engine): コア基盤 4 モジュール、`engine/gateway`、Tier 1 プロトコル 2 単位（`can_uds_doip`・`someip_avtp`）、単体実行 CLI `anl_proto_runner`、L1 11 本 / L2 9 本のテストを実装
- doc: 要求仕様書・設計書・テスト仕様書・リポジトリ固有規約・Tier 1 プロトコル 4 種図解リファレンスを追加
