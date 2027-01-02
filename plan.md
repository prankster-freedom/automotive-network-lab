# 作業計画書: automotive-network-lab 仕様策定・環境構築

最終更新: 2027-01-01 21:20 JST  
対象リポジトリ: https://github.com/prankster-freedom/automotive-network-lab  
参照ナレッジベース: https://github.com/prankster-freedom/prankster-freedom-knowledgebase（`main` ブランチ）

## 1. 目的（達成したいゴール）

車載で現在および今後使われるネットワークプロトコルについて、以下 2 点を本リポジトリに構築するための具体仕様を策定・実装する。

1. **プロトコル単体リファレンス環境**: PC 1 台のみで動作確認と性能プロファイリングができるリファレンス実装と実行環境、および 4 種の図解（シーケンス図・ネットワーク図・配置図・パッケージ図）による動作・依存関係解説。
2. **E2E 組み合わせ評価環境**: 1 で実装したプロトコルをある程度自由に組み合わせて、PC 1 台のみで E2E 動作確認と性能プロファイリングができる環境。

## 2. 確定済みの前提条件

| 項目                                     | 決定事項                                                                                                                                                               |
| :--------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 実行・開発環境                           | 初版は **Windows 10/11 (x64)**。後続でフォークし **Ubuntu 24.04+（WSL2 含む）** 対応を追加                                                                             |
| リファレンス実装の主言語・ツールチェーン | **C17 / C++20**、**`clang-cl`（MSVC ABI、VS 2026 `14.52` では `22.1+` 必須）** + Visual Studio Build Tools + **CMake 3.30+** + **Ninja** + **vcpkg（`x64-windows`）** |
| テスト・可視化 UI                        | **Node.js 26 LTS + TypeScript + Vite**（ヘッドレス C/C++ エンジンとは REST / WebSocket / JSON 境界で分離）                                                             |
| OS・仮想化層の性能影響模擬               | アプローチ C 第 1 段階として、初版は 4 段直列 `Platform Profile`（統計・状態モデル注入＋デュアルクロック）を組み込み、将来 Ubuntu で実測較正                           |
| 図解・ドキュメント化                     | **Mermaid / PlantUML** を基本とし、**Lucivo** 互換・外部サイドカー JSON（`<文書名>.lucivo-layout.json`）で配置管理                                                    |
| ブランチ運用（`0.y.z`）                  | **`main` + `canary`（短期） + `feature/*`（および `fix/*`）の 2 段階運用**（`release.yml` / `canary-release.yml` 自動配布・`vcpkg.json` 単一版参照導入済み）        |
| リポジトリ可視性                         | `public`（GitHub Actions `windows-latest` 無制限利用可）                                                                                                               |
| 利用 AI ツール・契約形態                 | **Antigravity（Pro / Ultra）** ＋ **Claude Code** 併用                                                                                                                 |

## 3. 参照する既存ナレッジ（knowledgebase `main` ブランチ）

- `knowledge/technology-map/technology-catalog.md`（車載通信・診断、組込み、実行基盤、言語、セキュリティの区分）
- `knowledge/technology-map/technology-use-cases.md`（車載 3 大ユースケース: つながる車 / 車を動かす制御 / 運転支援とコックピット）
- `knowledge/technology-map/automotive-software-companies.md`（関連企業・基盤 SW・ツール一覧）
- `topics/work-history-2001-2017.md`（普遍的な車載システム工学の背景・設計根拠のみ一般化して参照。公開文書へ個人情報は非露出）

## 4. 全体フェーズと進捗

| フェーズ                                        | 担当         | 内容                                                                                                                                    | 状態         | 成果物                                                                                                                |
| :---------------------------------------------- | :----------- | :-------------------------------------------------------------------------------------------------------------------------------------- | :----------- | :-------------------------------------------------------------------------------------------------------------------- |
| **Phase 0: リポジトリ初期整備**                 | 開発環境     | `remote-board`（orphan）作成、`main` への共通ルール・スキル一式移植                                                                   | **完了**     | `main` (`b62e511`), `remote-board:plan.md`                                                                            |
| **Phase 1: 調査設計・DR プロンプト作成**        | 開発環境     | 初期スコープ案と Deep Research 用プロンプト（DR-1 / DR-2 / DR-3）の作成                                                                 | **完了**     | `remote-board:phase1-scope.md`, `remote-board:deep-research-prompts.md`                                               |
| **Phase 2: 広域サーベイ**                       | 広域調査     | DR-1 / DR-2 / DR-3 を 3 本別々に実行し `feature/web-investigation` へ格納                                                               | **完了**     | `feature/web-investigation` (`ce3b15c`): `DR-1.md`〜`DR-3.md`                                                         |
| **Phase 3: 結果統合・補完調査・仕様確定**       | 開発環境     | DR 結果と既存ナレッジ統合、規格/GitHub/vcpkg 一次検証、具体仕様書初版（SRS・ADS・`AGENTS.repo.md`）策定                               | **完了**     | `main` (`61c7284`, PR #1 Rebase マージ済)                                                                             |
| **Phase 4: 実装開始（MVP: Tier 1）**            | 開発環境     | コア基盤・Tier 1 プロトコル・REST/WS 制御サーバー・TypeScript UI MVP・DTP 設計/校正・CI 整備                                           | **完了**     | `main` (`92a51b0`, PR #2 / #3 / #4 Rebase マージ済)                                                                   |
| **Phase 5: Tier 2 プロトコル拡張**              | 開発環境     | Fast DDS `3.6.3`・Zenoh `1.10.2`・ASAM SOVD/SOVD2UDS・XCPlite `V2.5.0`・4 種図解・標準シナリオ `A-2`/`B-1`                              | **完了**     | `main` (`e56dffc`, PR #5 Rebase マージ済, Run `#52982062649` PASS)                                                    |
| **Phase 6: Tier 3 セキュリティ・V2C 拡張**      | 開発環境     | OpenSSL `3.5.10` SecOC/PQC・`ngtcp2`/`nghttp3` HTTP/3・VSS/uProtocol/`paho-mqttpp3`・バスモデル・`B-2`/`C-1`/`C-2`                      | **完了**     | `main` (`d15d8db`, PR #6 Rebase マージ済, Run `#52988179211` PASS)                                                    |
| **Phase 6 補完: 品質監査・UI 拡張・L4 準備**    | 開発環境     | L0 自動監査 `tools/audit_repo.cjs`・CI 重複抑止・UI トポロジ構成表示・L4 目視サンプル出力対応                                           | **完了**     | `main` (`3013789`, PR #7 Rebase マージ済, Run `#52993611632` PASS, `user-review-items.md` 作成済)                     |
| **Phase 7: gRPC/vHAL・UI 修正・`v0.2.0` 公開**  | 開発環境     | COVESA VSS gRPC Databroker・AAOS vHAL・UI 修正（Issue `#9`〜`#13` 全件クローズ）・単一版参照・`release.yml`/`canary-release.yml` 整備 | **完了**     | `main` (`7be9913`, PR #14〜#17 統合済, Official `v0.2.0` / 追従 Canary `v0.2.270101885` 公開済)                       |
| **Phase 8（次期フォーク）: Tier 4 Ubuntu 対応** | 後続フォーク | Ubuntu 24.04+（WSL2 含む）・SocketCAN/vcan・実機較正・`tc netem`・`msquic` オプション拡張                                               | **未着手**   | 次期開発ブランチ（`canary` 新設またはフォーク）で着手                                                                 |

## 5. マージ済み PR 履歴

| PR     | 統合先   | 内容                                                                           | SHA       | CI Run（最終通過）                                                                                                                                                                                                           |
| :----- | :------- | :----------------------------------------------------------------------------- | :-------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| PR #1  | `main`   | Phase 3 調査統合・SRS/ADS/規約・仕様策定                                       | `61c7284` | —（文書・仕様フェーズ）                                                                                                                                                                                                      |
| PR #2  | `main`   | Step 4-2 ビルド骨格・コア基盤 4 モジュール・L1/L2・Windows CI                  | `0664c01` | [Run #52918817926](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/52918817926)                                                                                                                     |
| PR #3  | `main`   | Step 4-3 Gateway 層・Tier 1 プロトコル（CAN/UDS/DoIP, SOME/IP, 1722）          | `f33de15` | [Run #52946142379](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/52946142379)                                                                                                                     |
| PR #4  | `main`   | Step 4-4 E2E ワークベンチ・REST/WS 制御サーバー・TypeScript UI・DTP            | `92a51b0` | [Run #52971577389](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/52971577389)（6m16s）                                                                                                             |
| PR #5  | `main`   | Phase 5 Tier 2（Fast DDS・Zenoh・SOVD2UDS・XCPlite・`A-2`/`B-1`）              | `e56dffc` | [Run #52982062649](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/52982062649)（25m / 初回キャッシュ生成）                                                                                          |
| PR #6  | `main`   | Phase 6 Tier 3（SecOC/PQC・HTTP/3 QUIC・VSS/uProtocol/MQTT5・`B-2`/`C-1`/`C-2`） | `d15d8db` | [Run #52988179211](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/52988179211)（30m57s / Tier 3 キャッシュ生成）                                                                                    |
| PR #7  | `main`   | L0 リポジトリ監査・CI 重複起動抑止・UI トポロジ表示・L4 サンプル出力           | `3013789` | [Run #52993611632](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/52993611632)（5m45s / キャッシュヒット）                                                                                          |
| PR #8  | `main`   | 初版 `v0.1.0` リリース（`README.md` 版・リリースノート確定）                   | `e4fc349` | [Run #53012458093](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/53012458093)（5m37s） / [Release v0.1.0](https://github.com/prankster-freedom/automotive-network-lab/releases/tag/v0.1.0)         |
| PR #14 | `canary` | gRPC（VSS Databroker）・AAOS vHAL リファレンス・UI 修正・Canary 配布基盤       | `0c54669` | [Run #53033163313](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/53033163313) / [Canary Run #53049149303](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/53049149303)      |
| PR #15 | `canary` | 単一版定義 `vcpkg.json` 参照同期・`release.yml`・`release-body.cjs`・変更検知 | `1075374` | [Run #53115817146](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/53115817146)（6m46s） / [Canary Run #53116568687](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/53116568687)（6m25s） |
| PR #16 | `main`   | `canary` 昇格（4 論理単位コミット整理・ツリー完全一致検証・Issue `#9`〜`#13` 解消） | `5ed577b` | [Run #53117368016](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/53117368016)（1h12m12s） / `Release` スキップ [Run #53125057722](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/53125057722) |
| PR #17 | `main`   | `chore(release): automotive-network-lab v0.2.0`（版・文書 3 ファイルのみ）     | `7be9913` | [Run #53125137140](https://github.com/prankster-freedom/automotive-network-lab/actions/runs/53125137140)（L0 30s / 重量テスト skip） / [Release v0.2.0](https://github.com/prankster-freedom/automotive-network-lab/releases/tag/automotive-network-lab-v0.2.0) / [Canary v0.2.270101885](https://github.com/prankster-freedom/automotive-network-lab/releases/tag/automotive-network-lab-canary-v0.2.270101885) |

## 6. 実証済み技術知見（Phase 4〜6 集約）

- **Windows ローカル環境**:
  - **VS 2026（MSVC `14.52`）**: `STL1000` 回避のため **Clang `22+`** が必須。VS Build Tools 同梱の署名済 `clang-cl 22.1.3` / `clang-format 22.1.3` を `work/toolchains/invoke-dev.ps1` 経由で利用する。
  - **ローカル実行制御（重要発見）**: 本 Windows 端末では PowerShell から未署名バイナリ（`anl_engine.exe` / `headless_scenarios_test.exe` 等）を直接起動すると `Access is denied` となるが、**`ctest.exe`（VS/CMake 配下プロセス）経由での起動はすべて許可される**。ローカルでの実実行・サンプル生成は `ctest --preset windows-clang-cl-release ...` 経由で行い、CLI 直接起動は GitHub Actions Windows ランナー CI で全 7 シナリオを継続検証する。
- **外部 OSS 統合知見（Tier 1〜3）**:
  - **Tier 1**:
    - `iso14229 0.11.0`: 単一 C/H を SHA256 固定取得＋`clang-cl` 用 `ISOTP_PACKED_STRUCT` 置換。Negative Response (`0x7F`) は `UDS_EVT_Err` 経由で `recv_buf[0] == 0x7F` を捕捉。
    - `Open1722 v0.9.8`: `GIT_REPOSITORY` + `SOURCE_SUBDIR` スキップで `InlineExports.c` を静的ビルド。
    - `vsomeip 3.8.0`: Boost `1.92.0` 最小構成＋`-DBOOST_ASIO_DISABLE_IOCP`（`select` 動作）。SOME/IP-TP 公式 JSON キーは `"someip-tp"` / `"max-payload-size-unreliable"`。
    - `ixwebsocket 13.0.0` + `glaze 9.1.0`: Windows `mbedtls` 静的リンクに `bcrypt` 必須。`glaze` DTO 構造体は無名名前空間禁止（`namespace detail` へ配置）。
  - **Tier 2**:
    - `Fast-DDS 3.6.3`: GitHub Actions Windows で `MAX_PATH`（260 文字）超過が発生するため、CI Configure 時に `"-DVCPKG_INSTALL_OPTIONS=--x-buildtrees-root=D:/vb"` が必須。
    - `Eclipse Zenoh 1.10.2`: 公式 `windows-msvc-standalone.zip` 内の `zenohc::static` を利用し Rust ツールチェーン不要で静的リンク。
    - `Vector XCPlite V2.5.0`: Windows では `XCPLITE_CONFIGURATION="default"` が必須（`no_a2l` は ELF/Mach-O セクション属性依存のため不可）。
  - **Tier 3**:
    - `OpenSSL 3.5.10` LTS: 追加ライブラリなしで AES-128-CMAC（SecOC）、`ML-DSA-44`（2,420 B 署名）、ハイブリッド PQC TLS 1.3（`X25519MLKEM768`）が動作。
    - `ngtcp2 1.27.1` + `ngtcp2_crypto_ossl` + `nghttp3 1.20.0`: クライアント側に `recv_retry = ngtcp2_crypto_recv_retry_cb`、および `SSL_set_connect_state` / `SSL_set_accept_state` の明示設定が必須。
    - `paho-mqttpp3 1.7.0`: Windows 動的リンク時は `PAHO_MQTTPP_IMPORTS` 定義が必須（`ARC-BUILD-003`）。GPL/EPL バイナリ非同梱方針（`NFR-007`）に基づき、内蔵ローカル MQTT 5.0 ループバックブローカー上で実 Paho クライアントを検証。
  - **時刻軸とパイプライン**:
    - 実時間（`SteadyNowNs`）で計測した QUIC ホップと仮想時間（`VirtualClockStrategy`）の下流 DoIP/UDS ホップを同一 `PlatformPipeline` へ流す際は、相対遅延を保持したまま仮想時刻軸へ写像する必要がある。
    - `AaosVhalCarService` プリセットは Stage B に VHAL 100 Hz（10 ms 最小間隔）フィルタを持つため、複数信号トラフィック時は各パケットに固有 `signal_id` と物理到着時刻 `t1_bus_rx_ns` を渡す。
  - **Phase 7（gRPC / vHAL・`v0.2.0` 正式リリース基盤）**:
    - `vcpkg.json` の feature 名は英小文字・数字・ハイフンのみ許容のため `grpc-vhal` を使用。`CMakeLists.txt` と `ui/vite.config.ts`（`with { type: 'json' }`）から `vcpkg.json` の `version-semver` を単一参照化済み。
    - Windows + Ninja + `VERBATIM` では `protoc` の `--plugin=protoc-gen-grpc=$<TARGET_FILE:...>` に内側クォートを付けないこと（付けるとパス不正エラー）。
    - `grpc` / `protobuf` の Windows 初回ソースビルドは約 70〜118 分（`timeout-minutes: 150` 設定）。`actions/cache/restore@v6` と Configure 直後の `actions/cache/save@v6`（`if: always()`）へ分離し、`refs/heads/main` に 1,282 MB の vcpkg キャッシュを保存済み（後続の追従 Canary ビルドは 4 分 14 秒で完了）。
    - `ci.yml` の `changes` ジョブで文書・`vcpkg.json` 版番号のみの変更時は重量テストを自動スキップ（PR #17 で `L0 Static` 30 秒・重量テスト 2 ジョブ skip を実証済み）。
    - `canary` → `main` 昇格 PR #16 統合により Issue `#9`〜`#13` は全件 `CLOSED`、旧 `0.1.*` Canary も自動削除済み。

## 7. Phase 7 確認環境とツール実測バージョン（セキュリティ情報非露出）

端末名・ホスト名・マシン固有パス・内部アドレス・認証情報等は非掲載。

| 確認環境 | OS / イメージ | 主要ツール・実測バージョン | 確認内容 |
| :------- | :------------ | :--------------------------- | :------- |
| GitHub Actions クラウド Windows（`windows-latest`） | Microsoft Windows Server 2025 Datacenter（`10.0.26100` / `windows-2025-vs2026` `20261213.340.1`） | SDK/UCRT `10.0.26100.0`、VS `18.0`（MSVC `14.52.37025`）、`clang-cl` `22.1.3`、CMake `4.5.0`、Ninja `1.13.2`、Node.js `v26.15.1`、npm `11.21.3` | PR #15 CI Run `#53115817146`（6m46s）・PR #16 CI Run `#53117368016`（1h12m12s）: L1 `17/17`・L2 `15/15`・L3 `1/1`・全 9 シナリオ CLI スモーク成功。正式版 Release Run `#53125256089`（`0.2.0 (build id: 53125256089)`、`refs/heads/main` 1,282 MB キャッシュ保存・ZIP 梱包・公開成功）、追従 Canary Run `#53136974487`（4m14s）成功 |
| GitHub Actions クラウド Ubuntu（`ubuntu-latest`） | Ubuntu 26.04.1 LTS（`ubuntu-26.04` `20261214.36.1` / `20261220.41.1`） | Node.js `v26.15.0` / `v26.15.1`、npm `11.21.3`、TypeScript `7.1.2`、Vite `8.4.6`、Vitest `5.1.2`、Playwright `1.66.1`、`clang-format` `1:21.1.6-71` | PR #15・#16 の `Detect Code Changes` / `L0 Static` / UI ビルド・Vitest `4 files / 12 passed`・Playwright `2 passed` 成功、PR #17（Run `#53125137140`）変更検知スキップ（`L0 Static` 30s・重量テスト skip）成功 |
| クラウド Linux 開発・目視校正環境 | Ubuntu 24.04.5 LTS（`x86_64`） | Node.js `v22.23.5`、npm `12.2.2`、TypeScript `7.1.2`、Vite `8.4.6`、Vitest `5.1.2`、Playwright `1.66.1`、`clang-format` `18.1.3` | `audit_repo`（`errors=0, warnings=0`）・`skill-lint`（エラー 0・警告 0）・`release-body.cjs` 正常/異常系・UI ビルド警告 0・Vitest・Playwright・DTP 画面スクリーンショット 8 枚×2 ラウンド確認 |

## 8. 公開済みリリースと次工程引き継ぎ

- **最新正式リリース（`Latest`）**: [`automotive-network-lab 0.2.0`](https://github.com/prankster-freedom/automotive-network-lab/releases/tag/automotive-network-lab-v0.2.0)（タグ: `automotive-network-lab-v0.2.0`、`2027-01-01 21:14 JST`、`0.2.0 (build id: 53125256089)`）
  - 配布アセット: `automotive-network-lab-windows-x64-0.2.0.zip`（25,592,654 bytes / SHA256 `84a7de1e65928bcfb6ea406f096d8eb9ff6bda70280c34faee83c69a0e8aca0d`）
- **最新追従 Canary（`Pre-release`）**: [`automotive-network-lab Canary 0.2.270101885-canary (build id: 53136974487)`](https://github.com/prankster-freedom/automotive-network-lab/releases/tag/automotive-network-lab-canary-v0.2.270101885)（`2027-01-01 21:19 JST`、旧 `0.1.*` Canary 自動削除済み）
  - 配布アセット: `automotive-network-lab-canary-windows-x64-0.2.270101885.zip`（25,592,568 bytes / SHA256 `2916f2709af0b9b0defcf466cde52f1aea919f6713f2d8b9f2eb7aade9673bf1`）
- **既存の L4 チェックリスト**: 本ブランチの **[`user-review-items.md`](user-review-items.md)** を参照。
- **次工程（Phase 8）**: Windows 実機での `0.2.0` / 最新 Canary 動作確認、`canary` → `main` 昇格（`v0.3.0` 検討）、または Ubuntu 24.04+（WSL2 含む / Tier 4: SocketCAN/vcan・実機較正・`tc netem`・`msquic` 任意拡張）に着手する。

## 9. Phase 8 先行拡充（2027-01-02 04:53 JST 時点、`canary` 統合済）

Ubuntu 対応以外で優先実施したプロファイリング・プロトコル図解・アニメーション＆UI 拡充を 3 増分で `canary`（`42e4015`）へ統合完了。

- **増分 1（PR #18 / CI 全 PASS・Windows 4m32s）**: `MetricsAggregator` の `+1 ns` オフセットによる `0.0 µs` 精度保持、`p90` / `p99.99`・対数ヒストグラム＆CCDF バケット・ウォームアップ除外・単調性違反カウント・デッドライン超過統計（`e2e_runner.cpp` 連携）、`Perfetto` 親スライス `E2E_total`＆ドロップイベント `packet_dropped`、Windows ETW オプトイン（`ANL_ENABLE_ETW`）、SecOC Wireshark Lua ディセクタ（`tools/wireshark/`）。
- **増分 2（PR #19 / CI 全 PASS・Windows 5m36s）**: 重点 3 プロトコル（`grpc_vss` / `vhal` / `someip_avtp`）のワイヤ構造・比較表・6 境界対応表・詳細シーケンス図・追加構造図を拡充、`scenarios/README.md`＋サイドカー JSON 新設、`tools/audit_repo.cjs` の自動監査対象拡張。
- **増分 3（PR #20 / CI 全 PASS・Playwright 34s・Windows 6m40s）**: リアルタイム・トポロジ＆パケットフロー SVG アニメーション（`TopologyFlow.ts`、`prefers-reduced-motion` 対応）、プロトコル図解・6 境界ステップ再生プレイヤー（`ProtocolDiagramPlayer.ts` / `protocolExplorer.ts`、gRPC / vHAL / SOME/IP 重点・シナリオ連動）、遅延分布ヒストグラム＆CCDF テール曲線（`Charts.ts`）、`doc/DTP/features/e2e-workbench-ui.md`（`DTP-UI-009` / `010`）・Vitest（17 件）・Playwright（3 シナリオ）拡充。
- **サンプル格納（PR #21〜#22 / `canary` `9daa18d`）**: Windows CI（Run `#53219180801`）で採取した全 9 標準シナリオの `summary.json`・`metrics.csv`・`trace.pftrace`・`capture.pcapng` を `samples/profiling/` へ格納。
- **増分 4（PR #23 / CI Run `#53225513357` 全 4 ジョブ PASS・Windows 6m29s / `canary` `4a7fd72`、`2027-01-02 10:03 JST`）**:
  - **エンジン自動出力（7 アーティファクト化）**: `engine/profiling/report_exporter.cpp` を追加し、`anl_engine`・`ControlServer`（`text/markdown; charset=utf-8` / `image/svg+xml`）・`anl_proto_runner`・UI 案内文を `summary.md`・`latency_breakdown.svg`・`latency_ccdf.svg` を含む 7 ファイルへ拡張（L1 `17/17`・L2 `15/15`・L3 `1/1`、UI Vitest `17/17`・Playwright `3/3` 全 PASS）。
  - **既存全 9 サンプル適用と横断ポータル**: `tools/generate_profiling_reports.cjs` により既存実測生データを保持したまま全 9 シナリオへ `summary.md`・SVG 2 種を生成し、`samples/profiling/README.md` へ横断比較 SVG 3 種（`overview_latency_comparison.svg` / `overview_segment_share.svg` / `overview_protocol_pairs.svg`）を埋め込み。`audit_repo` に `samples/` MD リンク・SVG 妥当性監査を追加（`markdown_files=43, relative_links=231, sample_svgs=21, errors=0, warnings=0`）。Windows CI 生成 `windows-profiling-samples` でも `md=10, svg=21, bad=0` を確認済み。
  - **配布 ZIP 同梱・最新 Canary**: `canary-release.yml` / `release.yml` で `samples/` を同梱。Canary Release Run `#53226377658`（4m33s）により [`automotive-network-lab Canary 0.2.270102416-canary (build id: 53226377658)`](https://github.com/prankster-freedom/automotive-network-lab/releases/tag/automotive-network-lab-canary-v0.2.270102416)（`automotive-network-lab-canary-windows-x64-0.2.270102416.zip` / 25,847,858 bytes / SHA256 `e7d3ded26e661d633d97140f2c0506c563be45490f1f18eaa50457c770d39a88`）を公開済み。
  - **確認環境（端末名・内部識別情報なし）**: GitHub Actions クラウド Windows（Microsoft Windows Server 2025 Datacenter `10.0.26100` / `clang-cl` `22.1.3` / CMake `4.5.0` / Ninja `1.13.2`）、クラウド Ubuntu（Ubuntu 26.04.1 LTS / `clang-format` `1:21.1.6-71` / Node.js `v26.15.1` / npm `11.21.3` / TypeScript `7.1.2` / Vite `8.4.6` / Vitest `5.1.2` / Playwright `1.66.1`）、クラウド Linux 検証環境（Ubuntu 24.04.5 LTS / clang `18.1.3` / clang-format `18.1.3` / Node.js `v22.23.5`）。
