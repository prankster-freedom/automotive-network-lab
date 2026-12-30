# Phase 2: Web 版 Gemini Deep Research 用プロンプト集

最終更新: 2026-12-31 01:08 JST  
使い方: 以下の **DR-1 / DR-2 / DR-3** はそれぞれ独立したプロンプトです。Web 版 Gemini Deep Research で **3 本別々（並列実行可）** に実行し、得られたレポート（Markdown 推奨）を Phase 3 のインプットとして共有してください。

---

## DR-1: 車載ネットワークプロトコルの現在・今後と E2E 組み合わせパターン

```text
あなたは車載電子アーキテクチャ（E/E アーキテクチャ）および車載ネットワークプロトコルの専門リサーチャーです。
2026 年末時点の最新動向を踏まえ、「現在および今後（〜2030 年代）の車載ネットワークプロトコル」の全体像と、実車（特に SDV / ゾーンアーキテクチャ）での E2E 組み合わせパターンを体系的に調査してください。

### 1. 調査対象プロトコル（抜け漏れがあれば追加してください）
- **制御・レガシー系**: CAN (Classic), CAN FD, CAN XL, LIN, FlexRay, SENT
- **車載 Ethernet / L2〜L3**: 10BASE-T1S, 100BASE-T1, 1000BASE-T1, Multi-Gig (2.5G/5G/10GBASE-T1), TSN (IEEE 802.1AS gPTP, 802.1Qbv, 802.1Qav, 802.1CB 等)
- **車載ミドルウェア / SOA / Pub-Sub**: SOME/IP (+ SOME/IP-SD), DDS (OMG DDS), Eclipse Zenoh, Eclipse uProtocol, ROS 2 (車載・自動運転領域での位置づけ)
- **診断・計測・適合**: UDS (ISO 14229), DoCAN (ISO 15765-2 / ISO-TP), DoIP (ISO 13400), ASAM SOVD (Service-Oriented Vehicle Diagnostics), ASAM XCP (XCP on CAN / Ethernet)
- **センサー・映像・地図配信**: AVB / AVTP (IEEE 1722), ADASIS v2 / v3
- **セキュリティ関連通信保護**: AUTOSAR SecOC, MACsec (IEEE 802.1AE), IPsec, TLS 1.3 + PQC（耐量子暗号の車載適用動向）
- **車外・クラウド連携（V2C / OTA）**: MQTT, gRPC, HTTP/3 (QUIC)

### 2. 各プロトコルについて調べてほしい項目（比較表＋解説）
1. **規格番号・標準化団体**（ISO / IEEE / AUTOSAR / ASAM / COVESA / Eclipse SDV 等）
2. **2026 年時点の位置づけ**: 「今後伸びる / 現役 / 縮小」の 3 区分と、その根拠となる最新動向（2024〜2026 年の規格改定・OEM/業界団体の採用動き）
3. **主な適用領域と典型的な性能要件**: 制御周期、レイテンシ要求、ジッタ許容、帯域、ペイロードサイズ
4. **置き換え・共存関係**: 例「FlexRay → 車載 Ethernet/TSN」「CAN FD → CAN XL vs 10BASE-T1S」「SOME/IP vs DDS vs Zenoh」「UDS/DoIP → ASAM SOVD」など

### 3. 実車（SDV / ゾーンアーキテクチャ）での E2E 組み合わせパターン
以下の 3 つの代表ユースケースについて、エッジ ECU（センサー/アクチュエータ）→ Zonal Gateway → Central Compute / Cockpit SoC → 外部（診断機・クラウド）まで、**どの区間でどのプロトコルが使われ、どこでプロトコル変換（Gateway）が起きるか**の典型パターンを 3〜5 パターン具体化してください。
- ユースケース A: 車両制御（パワートレイン・BMS・シャシー）と計測/適合
- ユースケース B: ADAS・自動運転・統合コックピット（AAOS / VHAL、QNX、ハイパーバイザ境界での通信・IPC を含む）
- ユースケース C: 故障診断・OTA / FOTA・コネクティッドサービス

### 4. 出力条件
- 事実・一次情報（規格団体・公式発表・技術記事）には出典 URL を明記してください。
- ベンダーの宣伝記事と業界標準・実績を区別し、確信が持てない点や議論が分かれている点（例: CAN XL vs 10BASE-T1S、SOME/IP vs DDS vs Zenoh の住み分け）は両論併記してください。
- 出力は日本語の Markdown 形式で、比較表を多用して構造化してください。
```

---

## DR-2: Windows + Clang 対応の C/C++ 車載プロトコル OSS 実装・仮想ネットワーク代替・プロファイリング基盤

```text
あなたは車載ソフトウェアおよびクロスプラットフォーム C/C++ 開発の専門リサーチャーです。
「PC 1 台（初版は Windows ネイティブ、後続でフォークして Ubuntu / WSL2 対応を追加予定）で、車載ネットワークプロトコルの単体動作確認・性能プロファイリング・E2E 組み合わせ実験を行うリポジトリ」を **C/C++（主コンパイラ: Clang、ビルド: CMake + Ninja）** で構築したいと考えています。

2026 年時点の情報に基づき、以下 4 点を実務目線で詳しく調査してください。

### 1. 各車載プロトコルの C / C++ 製 OSS 実装の比較
対象プロトコル:
- CAN / CAN FD（ソフトウェア仮想バス含む）
- SOME/IP (+ SOME/IP-SD)（例: COVESA `vsomeip`、その他 C/C++ 実装）
- DDS（例: `Eclipse Cyclone DDS`, `eProsima Fast DDS`）
- Eclipse Zenoh（`zenoh-c` / `zenoh-cpp`）
- Eclipse uProtocol（C++ 実装 `up-cpp` 等）
- UDS / ISO-TP / DoIP（例: `iso14229` C ライブラリ、C/C++ 製 DoIP 実装）
- ASAM SOVD（例: `OpenSOVD` や関連 C/C++ 実装）
- ASAM XCP（例: Vector `XCPlite` 等）
- MQTT / gRPC / HTTP/3 (QUIC)（C/C++ の定番軽量実装: `Paho MQTT C/C++`, `gRPC C++`, `msquic` / `ngtcp2` 等）
- TSN / AVTP / SecOC（ソフトウェア模擬可能な C/C++ OSS の有無）

各 OSS について以下を比較表にまとめてください:
- リポジトリ URL、ライセンス（MIT / Apache-2.0 / MPL-2.0 / GPL 等）、2025〜2026 年のメンテナンス活性度
- **Windows ネイティブでのビルド・動作実績**（特に **Clang: `clang-cl`（MSVC ABI）vs MSYS2 `CLANG64` / LLVM-MinGW** での対応状況、vcpkg / Conan でのパッケージ有無、既知のビルド上の罠）
- 将来の Ubuntu（WSL2 含む）対応の容易さ（クロスプラットフォーム性）
- Windows では動かない／大幅な制限がある場合の代替アプローチ（自前最小リファレンス実装の現実性含む）

### 2. Windows における Clang ツールチェーン選定
- C/C++ 車載 OSS 群（Boost.Asio 依存の `vsomeip` や DDS 系、Rust ビルド済み C バインディングの `zenoh-c` 等）を Windows 上で Clang ビルドする際、**`clang-cl`（Visual Studio Build Tools + vcpkg）** と **MSYS2 `CLANG64`** のどちらがトラブルが少なく現実的か、具体的な制約と推奨構成を整理してください。

### 3. PC 1 台（Windows 初版 vs 将来 Ubuntu）での仮想ネットワーク再現手段と限界
- Linux の `SocketCAN (vcan)`、`netns`、`veth`、`tc netem / taprio / cbs` に相当する機能を、**Windows 1 台だけでどこまで再現できるか**を調査してください。
  - 仮想 CAN バス（ソフトウェアブローカー、Loopback/UDP カプセル化、PCAN/Vector 仮想ドライバ等）
  - ネットワーク遅延・ジッタ・パケットロス注入（WinDivert / Clumsy 等の OS レベルツール vs アプリ/Transport 抽象化層でのソフトウェア模擬）
  - パケットキャプチャ（Npcap + Wireshark / `tshark` での SOME/IP, UDS/DoIP, DDS/RTPS, Zenoh, XCP 等の dissector 対応状況）
- **ハードウェア依存のため PC 1 台では再現不可能な限界**（TSN の HW タイムスタンプ・IEEE 802.1Qbv ゲート制御、10BASE-T1S PLCA、CAN 物理層アービトレーション等）と、現実的な割り切り・ソフトウェア模擬の境界線を明確にしてください。

### 4. C/C++ × Windows での性能プロファイリングと TypeScript UI 連携
- マイクロ秒精度のレイテンシ・ジッタ計測（`QueryPerformanceCounter` / `std::chrono::steady_clock`）の注意点（タイマー分解能、Windows スケジューラ精度 `timeBeginPeriod` 等）
- C/C++ 側の軽量プロファイリング・トレース手段（Tracy, Perfetto, ETW 等）と、計測結果（p50/p95/p99、ホップ別遅延、CPU/メモリ）を TypeScript 製 UI へ渡すための実践的な連携方式

### 5. 出力条件
- 実際の GitHub リポジトリ、CMakeLists / CI 設定、Issue・ドキュメント等の一次情報 URL を明記してください。
- 「Windows で動くことが確認されている」のか「理論上動くはず（未検証）」なのかを明確に区別してください。
- 出力は日本語の Markdown 形式でまとめてください。
```

---

## DR-3: AAOS / VHAL・QNX・ハイパーバイザの通信性能影響と PC 1 台での模擬アプローチ

```text
あなたは車載ソフトウェアプラットフォーム（AAOS / QNX / 車載ハイパーバイザ）およびリアルタイム通信性能評価の専門リサーチャーです。
将来的に「PC 1 台の車載ネットワーク評価環境（C/C++ ベース）上で、プロトコル自体の性能だけでなく、**AAOS / VHAL、QNX、車載ハイパーバイザ** といった実行基盤が通信のレイテンシ・ジッタ・スループットに与える性能影響を模擬・比較できるようにする」ための基礎調査を行ってください。

### 1. 各プラットフォームが車載通信に与える性能影響の構造と定量目安
以下 3 つの基盤それぞれについて、通信パス上のボトルネック要因と、公開論文・技術資料・ベンチマークから得られる**レイテンシ・ジッタ・オーバーヘッドの定量的なオーダー（目安）**を調査してください。

1. **AAOS（Android Automotive OS）と VHAL（Vehicle HAL）**
   - 通信経路の例: `外部 ECU (CAN / SOME/IP) → Vehicle Network Service / VHAL (AIDL / Binder IPC) → CarService → Android App`、および 2026 年に発表された AAOS SDV における SOME/IP 連携
   - 影響要因: Binder IPC のコンテキストスイッチ・シリアライズ、Java/ART GC や非リアルタイムスケジューリングによるテールレイテンシ（p99/max ジッタ）、VHAL のバッチング/スロットリング等
2. **QNX Neutrino RTOS**
   - 通信経路の例: QNX `io-sock`（FreeBSD ベースの新ネットワークスタック、旧 `io-pkt` からの移行含む）、QNX マイクロカーネル IPC（`MsgSend` / `MsgReceive` / 共有メモリ）、リソースマネージャ構成
   - 影響要因: 優先度ベースプリエンプティブスケジューリングによる確定性（低ジッタ）と、マイクロカーネル IPC のメッセージコピー/コンテキストスイッチコスト
3. **車載ハイパーバイザ（Type-1: QNX Hypervisor, Green Hills INTEGRITY Multivisor, Xen, Jailhouse, KVM 等）**
   - 通信経路の例: ゲスト OS（AAOS 等）↔ ホスト/安全側 OS（QNX / RTOS）間の `virtio-net`、`virtio-can`、共有メモリ IPC（`ivshmem` / `virtio-vsock` / OpenAMP / RPMsg 等）
   - 影響要因: VM Exit / VM Entry オーバーヘッド、vCPU スケジューリング遅延、仮想 NIC（`virtio-net`）の割り込み遅延・コピーコスト vs 共有メモリ/パススルー（SR-IOV 等）の差

### 2. PC 1 台（Windows / 将来 Ubuntu）での模擬アプローチ比較
実機 SoC や商用ライセンス（QNX / 商用ハイパーバイザ）がない PC 1 台の環境で、これらの性能影響を模擬・評価するためのアプローチを比較してください。
- **アプローチ A（ソフトウェア統計・確率モデル注入）**: C/C++ の通信パイプライン上に「Platform Profile（固定オーバーヘッド＋分布モデルによるジッタ＋GC/プリエンプション模擬のスパイク遅延＋バッチング/キュー制約）」を注入する方式
- **アプローチ B（軽量エミュレーション・仮想化）**: QEMU / KVM / WSL2 / コンテナ + `virtio-net` / `virtio-vsock` や Android Automotive Emulator（Cuttlefish / AVD）を用いた半実機模擬
- **アプローチ C（ハイブリッド）**: 初版はアプローチ A（再現性・比較容易性重視）で設計し、後続の Ubuntu 環境でアプローチ B（Cuttlefish / QEMU + virtio 実測）でプロファイルパラメータをキャリブレーションする方式

各アプローチの**再現精度・構築コスト・Windows/Ubuntu 対応可否・プロファイリング比較のしやすさ**を比較表にまとめてください。

### 3. アーキテクチャ設計への示唆（初版に入れておくべき拡張ポイント）
初版のプロトコル評価環境（C/C++）を設計する段階で、後から上記の性能影響模擬を綺麗に差し込むために用意しておくべき抽象化インターフェースや計測ポイント（例: フック位置、タイムスタンプ境界、プロファイル定義パラメータ）を提案してください。

### 4. 出力条件
- 公開ベンチマーク・学術論文・公式ドキュメント（AOSP, QNX, Virtio, OpenAMP, AUTOSAR 等）の出典 URL を明記してください。
- 定量値が公知の一次情報から得られない項目は「一次情報なし（一般論・推定レンジ）」と明記し、数値を捏造しないでください。
- 出力は日本語の Markdown 形式でまとめてください。
```
