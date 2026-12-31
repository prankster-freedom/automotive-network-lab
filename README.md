# automotive-network-lab

版: **0.1.0**（MVP 開発中・未リリース）

PC 1 台完結で車載ネットワークプロトコルの単体リファレンス実装・4 種図解（Lucivo 互換）・組み合わせ E2E 性能評価ワークベンチを提供する実験環境です。

## 対象範囲（現状）

- **完了（Phase 0〜3）**: 調査統合・`AGENTS.repo.md`・`doc/SRS.md`・`doc/SRS/features/*.md`・`doc/ADS.md`
- **実装中（Phase 4 / Step 4-2）**: ビルド骨格（CMake 3.30+ / Ninja / vcpkg）、`engine/core`・`engine/transport`・`engine/platform`・`engine/profiling` 基盤、L1/L2 テスト、Windows `clang-cl` CI
- **次工程（Step 4-3 以降）**: Tier 1 プロトコル（CAN/FD/XL・ISO-TP/UDS・DoIP・SOME/IP・Open1722）および 4 種図解、E2E Gateway、TypeScript UI MVP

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
- リポジトリ固有規約: [`AGENTS.repo.md`](AGENTS.repo.md)
- 調査統合レポート: [`web-investigation/phase3-synthesis.md`](web-investigation/phase3-synthesis.md)

## リリースノート

### 未リリース（0.1.0 開発中）

- build: CMake 3.30+ / Ninja / vcpkg（`hdr-histogram`・`glaze`・`gtest`・`Perfetto C SDK v60.0`）ビルド骨格と Windows `clang-cl` CI を追加
- feat(engine): `engine/core`・`engine/transport`・`engine/platform`・`engine/profiling` 基盤と L1/L2 テスト 13 スイートを実装
- doc: 要求仕様書・設計書・テスト仕様書・リポジトリ固有規約を追加
