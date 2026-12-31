# Phase 3 調査統合・一次情報補完検証レポート

基準日: 2026-12-31（JST）  
対象ブランチ: `feature/web-investigation`  
統合元: [`DR-1.md`](DR-1.md) / [`DR-2.md`](DR-2.md) / [`DR-3.md`](DR-3.md) および既存技術ナレッジ（`technology-catalog.md` / `technology-use-cases.md` / `automotive-software-companies.md`）、ならびに 2026-12-31 時点の公式規格・GitHub・vcpkg レジストリ一次検証結果。

> [!NOTE]
> 本レポートでは、**一次情報で実証済みの事実**・**DR-1〜3 からの訂正事項**・**Windows 実機ビルド時に PoC 確認が必要な未検証点**を明確に区別する。公開範囲の都合上、出典は標準化団体・公式ドキュメント・公開論文・公開リポジトリのみを扱う。

## 1. エグゼクティブサマリと本ラボの位置づけ

### 1.1 統合結論

1. **開発・ビルド構成（Windows 初版 → Ubuntu フォーク）**: Windows 10/11 (x64) では **`clang-cl`（MSVC ABI 互換）＋ Visual Studio Build Tools ＋ CMake 3.30+ ＋ Ninja ＋ vcpkg マニフェスト（標準 `x64-windows` トリプレット）** が主要車載 OSS（`vsomeip`, `Fast DDS`, `zenoh-c`, `gRPC`, `OpenSSL 3.5 LTS`）で最もトラブルが少ない。MSYS2 `CLANG64` は ABI・CMake 判定・gRPC/vsomeip のビルド破綻リスクが高いため採らない。
2. **OS・仮想化層の性能影響模擬（アプローチ C 第 1 段階）**: 初版は **ソフトウェア統計・状態モデル注入（`Platform Profile`＋デュアルクロック）** により決定論的かつ低コストに AAOS/VHAL・QNX `io-sock`/Alloy Kore・Type-1 ハイパーバイザ VirtIO の遅延・ジッタ影響を比較し、後続の Ubuntu 24.04+ ネイティブ環境で KVM / Cuttlefish / QEMU 実測から `EmpiricalCDF` を較正する。
3. **一次情報検証での重要修正**: `COVESA/vsomeip` の SOME/IP-TP 実装実在、`open-secoc-lab` のライセンス不在に伴う流用禁止と `OpenSSL 3.5.10` LTS によるクリーンルーム実装＋PQC ネイティブ統合、vcpkg `cyclonedds`（`0.10.5`）の上流版（`11.1.1`）に対する大幅な遅れ発見と **`eProsima Fast DDS 3.6.3`（vcpkg）の第一候補化** を反映し、仕様を確定した。

### 1.2 商用エコシステムに対する本ラボの位置づけ

商用車載ツール・基盤 SW を代替するのではなく、以下 3 軸で補完する位置づけとする。

| 商用エコシステム群 | 商用側の強み（代替しない領域）                 | `automotive-network-lab` が担う補完役割 |
| :----------------- | :--------------------------------------------- | :-------------------------------------- |
| 商用 NW 検証・xILS・適合ツール<br>(Vector CANoe / CANape / vVIRTUALtarget, dSPACE SCALEXIO / VEOS, ETAS INCA, Synopsys 仮想 ECU, MathWorks) | 実機物理層・EMC、厳密な電気特性検証、ARXML / ODX / A2L フル連携、命令レベル仮想 ECU・フル HILS | **Pre-SIL 方式設計プロトタイピング＆ホワイトボックス学習**: 高額ライセンスや重厚な定義なしに PC 1 台で境界ボトルネック仮説を検証。`XCPlite`・`.pcapng`・`.pftrace` 出力で商用ツール前段を補完 |
| 商用 AUTOSAR 基盤・RTOS・ハイパーバイザ<br>(Vector MICROSAR, EB tresos / corbos, QNX / Alloy Kore, Green Hills INTEGRITY Multivisor, Wind River, Google AAOS) | ISO 26262 ASIL-B/D 認証、量産実績、SoC 固有最適化（HW MACsec、`io-sock` 統合、vCPU ピンニング） | **境界挙動の抽象プロファイル比較**: ブラックボックスになりやすい OS/仮想化境界の性能差を、公開一次データに基づく `Platform Profile` 注入層で再現し、E2E 遅延バジェットを比較可能化 |
| 次世代 SOA / Pub-Sub / ロボティクス基盤<br>(ZettaScale Zenoh, RTI / eProsima / Eclipse DDS, Apex.AI / Tier IV ROS 2, Eclipse S-CORE / OpenSOVD) | 特定ドメインへの最適化、商用サポート、製品統合 | **中立な Apples-to-Apples 横並び評価**: 同一 PC・同一 Transport 抽象層・同一 6 境界計測（`HdrHistogram_c`）・同一障害注入条件でトレードオフを決定論的に比較 |

## 2. 既存ナレッジ × DR-1〜3 統合技術マップ

### 2.1 ライフサイクル 3 区分による対象技術整理

既存技術カタログの 3 区分（**`今後伸びる`** / **`現役`** / **`縮小`** ※「縮小」は車載の長期製品寿命上、保守・移行知識が継続必要な技術を指す）を共通軸とし、カタログで一括表記されていた技術は DR-1 の世代別区分へ精緻化して統合する。

| 領域                         | 今後伸びる（新規・拡大）                                                                                                                                                                                                                            | 現役（量産主力・長期共存）                                                                                     | 縮小（保守・段階置換・撤回）                                  |
| :--------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------ |
| 制御・エッジ・センサーバス   | `CAN XL`（ISO 11898-1/-2:2024, CiA 610〜613, 10〜20 Mbps / 最大 2,048 B）                                                                                                                                                                           | `CAN FD`（最大 5〜8 Mbps / 64 B）、`LIN`（ISO 17987）、`SENT`（SAE J2716）、`PSI5`、`CXPI`（地域限定）         | `Classic CAN`（1 Mbps / 8 B）、`FlexRay`（ISO 17458）、`MOST` |
| 車載 Ethernet・TSN・高速映像 | `10BASE-T1S`＋`IEEE 802.3da-2026`＋RCP、`10GBASE-T1` / `25G`（802.3cy）、光 `802.3cz`、非対称 `P802.3dm`、`TSN`（`802.1DG-2025` / `P802.1DGei`, Qbv/Qci/CB/Qbu）、`IEEE 1722-2025`（ACF CAN XL）、`ADASIS v3`、OpenGMSL v3 / MIPI A-PHY v2 / ASA-ML | `100BASE-T1`（802.3bw）、`1000BASE-T1`（802.3bp）、`802.1AS` gPTP、独自 SerDes（FPD-Link 等・移行期現役）      | `ADASIS v2`（CAN 8 B）、`P802.3dh`（POF、2024-02 取下げ）     |
| ミドルウェア・SOA・IPC・仮想化 | `Eclipse Zenoh`（`zenoh-c/cpp`, `zenoh-pico`）、`OMG DDS`（ADAS・SDV 拡大）、`Eclipse uProtocol`、`Eclipse S-CORE 1.0` & `LoLa`、`iceoryx2`、`OASIS VirtIO v1.4`（`virtio-net`/`vsock`/`can`）、`AAOS SDV`（`ISomeIpStack`/`ISdvGateway`）、`COVESA VSS` / `Kuksa` | `SOME/IP`（＋SD/TP、量産 SOA 主力）、`ROS 2` LTS（R&D 主軸）、`AAOS` / `VHAL` / `QNX 8.0`（`io-sock`）、`Type-1 HV` | `ROS 1`（2025-05 EOL）、QNX 旧 `io-pkt`（移行中） |
| 診断・計測・適合             | `ASAM SOVD`（`ISO 17978-1/-2/-3:2026`, `OpenSOVD`, `SOVD2UDS`）、`FMI-LS-XCP` / `FMI-LS-Bus`                                                                                                                                                        | `UDS`（`ISO 14229-1:2026`）、車内 `DoCAN`（`ISO 15765-2:2024`）、`DoIP`（`ISO 13400-2:2025`）、`ASAM XCP` v1.5 | 外部 OBD 大容量用途の `DoCAN`                                 |
| セキュリティ・PQC            | `CANsec`（`CiA 613-2` DSP 1.0.0）、`SecOC` AEAD 拡張（R26-11）、`MACsec`（HW オフロード）、`PQC` ハイブリッド（`RFC 10024` `X25519MLKEM768`, `ML-DSA` / `FIPS 203〜205`）                                                                           | `AUTOSAR SecOC`（Profile 1 CMAC）、`IPsec`（IKEv2）、従来 `TLS 1.3`（P-256 鍵は将来縮小方向）                  | `MD5`/`SHA-1`、`TLS 1.0/1.1`、単独古典公開鍵の長期新規採用    |
| 車外・クラウド・開発基盤     | `HTTP/3 (QUIC)`、`MQTT 5.0`（over QUIC 拡張）、`gRPC`、`Uptane 2.1.0` / `AUTOSAR UCM`、`5G NR-V2X`、`ISO 15118-20`、`Rust`、`xILS` 仮想検証、`ISO/IEC/IEEE 29148`・`29119`                                                                          | `MQTT 5.0`（over TCP/TLS）、`REST` / `OpenAPI`、`WebSocket` / `SSE`、`C / C++20`、`TypeScript`、`CMake` / `Ninja` / `Clang` / `vcpkg` | `SOAP` / `FTP`、`IEEE 830`（廃止 → `ISO 29148`）、`IEEE 1220` |

### 2.2 技術カタログから補完反映した仕様根拠

1. **制御・パワエレの実通信要件**: モータ電流の共振抑制、角度計測・制御演算・PWM 出力の同期、および BMS の SOC/SOH 推定に由来するサブ ms〜数 ms の周期・位相・低ジッタ要求を、`A-1` / `A-2` シナリオのトラフィック定義根拠（1 kHz 制御フレーム、10〜100 Hz 状態通知）に採用する。平均値だけでなく **ジッタとテールレイテンシ（`p95`/`p99`/`p99.9`/`max`）** を第一級指標とする理由もここにある。
2. **座標系と道路形状モデル**: ADASIS v3 やセンサーフュージョン配信の模擬ペイロードに、車両固定座標系・ego 座標系・グローバル座標系・地理座標系（WGS84）およびクロソイド緩和曲線パラメータを反映する（`B-1`）。
3. **システム工学規格と分析手法の整合**: 廃止済みの `IEEE 830` ではなく **`ISO/IEC/IEEE 29148`**（要求仕様）と **`ISO/IEC/IEEE 29119`**（テスト）を参照基準とする。また、`DSM`（依存構造の単方向化）、`DRBFM`（変更点の影響切り分け）、`FTA`（遅延スパイク要因の段階分解）の考え方を、モジュール依存マップ・アブレーション評価・トレースドリルダウン導線へ反映する。
4. **カタログ側で未収録だった本ラボ必須技術**: `C / C++20`、`TypeScript`、`Clang (clang-cl)`、`CMake`、`Ninja`、`vcpkg`、ならびに `CAN FD/XL`、`10BASE-T1S`、`IEEE 1722-2025`、`SOVD`、`Zenoh`、`OpenSSL 3.5 PQC`、`HdrHistogram_c`、`Perfetto C SDK` は本リポジトリの仕様書で明示管理する。

### 2.3 車載 3 大ユースケースと標準 E2E ベンチマークシナリオ対応

| ユースケース領域              | シナリオ ID | E2E プロトコル連鎖・構成                                                                            | 主な評価指標・検証ポイント                                                      | 導入段階 |
| :---------------------------- | :---------- | :-------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------ | :------- |
| **1. 車を動かす制御**         | `A-1`       | モータ ECU (1 kHz) / BMS (10〜100 Hz) → `CAN FD (+ SecOC)` → ZCU → `IEEE 1722-2025 ACF (NTSCF 即時 vs TSCF バッチ)` or `SOME/IP` → 制御 HPC | 集約窓・SecOC 検証が付加する片道遅延・ジッタ、ホップ別内訳（`T0`〜`T5`） | Tier 1（SecOC は Tier 3） |
| **1. 車を動かす制御**         | `A-2`       | `A-1` 制御ループ ＋ `XCPlite`（XCP on Ethernet 高速 DAQ）＋ 低優先度 CAN マルチフレーム競合負荷     | 仮想 CAN 論理調停・CBS 相当優先キューによる高優先制御フレームのデッドライン保護 | Tier 2   |
| **2. 運転支援とコックピット** | `B-1`       | `ADASIS v3`（道路線形・曲率）＋ ego 座標系オブジェクト（1 KB @ 200 Hz〜数 MB）→ `SOME/IP (UDP+TP / TCP)` vs `DDS` vs `Zenoh` | 発見時間（TTFM）、スループット、小/大ペイロード別テール遅延の横並び比較 | Tier 1〜2 |
| **2. 運転支援とコックピット** | `B-2`       | 同一 SoC 統合模擬：安全メータ（`QNX RT Profile`）vs 情報 IVI（`Hypervisor VirtIO`＋`AAOS VHAL / Binder / GC`） | レート制限（1〜100 Hz）・VUR 間引き・ART GC 停止窓・vCPU プリエンプションの `p99`/`max` 対比 | Tier 3（骨格は Tier 1） |
| **3. つながる車**             | `C-1`       | クラウド ↔ `HTTP/3 (QUIC)`（vs TCP/TLS, ロス注入下）↔ TCU → `SOVD` → `SOVD2UDS` → `DoIP` → ZCU → `DoCAN / UDS`（P-256 64 B vs PQC `ML-DSA-44` 2,420 B 署名配布） | 遠隔診断・書換時間、PQC 署名サイズ増が CAN FD ISO-TP 多重分割転送時間・バス占有率に及ぼす影響 | Tier 1（DoIP/UDS）→ Tier 2（SOVD）→ Tier 3（HTTP/3・PQC） |
| **3. つながる車**             | `C-2`       | 車両信号 → `COVESA VSS` 正規化 → `gRPC` → TCU → `MQTT 5.0 (Paho)` → ローカル `Mosquitto` ブローカー | 信号正規化〜V2C 送信の遅延分布、QoS 0/1/2 比較、再接続耐性                      | Tier 3   |

## 3. 一次情報補完検証と DR-1〜3 からの訂正事項

### 3.1 重大な訂正・確定事項（5 点）

1. **`COVESA/vsomeip` の SOME/IP-TP 実装実在と版訂正**
   - *DR の記載*: `arXiv:2505.02734`（および引用した DR-1・DR-3）は「`vsomeip` は SOME/IP-TP 未実装のため大容量転送で TCP 強制（7.817 ms / 56.225 ms）」と記載。また DR-2 は最新版を `v3.8.1` と記載。
   - *一次確認結果*: `COVESA/vsomeip` 公式リポジトリの `implementation/endpoints/include/` に **`tp.hpp`・`tp_message.hpp`・`tp_reassembler.hpp` が実在**し、論文側の設定条件（未有効化または実験制約）に起因する記述である可能性が高い（なお論文 PDF 本文には "does not implement SOME/IP-TP" と明記されているため、論文引用時は前提差を注記する）。2026-12-31 時点の最新リリースタグは **`3.8.0`**（2026-12-10 更新）。
   - *設計反映*: 本ラボでは `vsomeip 3.8.0` で **UDP＋SOME/IP-TP 有効構成** と **TCP 構成** の双方を比較測定できるようにする。

2. **SecOC 参照候補 `MohamedHamed19m/open-secoc-lab` のライセンス不在**
   - *DR-2 の記載*: ライセンスを `MIT` と記載。
   - *一次確認結果*: GitHub リポジトリ上に **`LICENSE` ファイルが存在しない**（All Rights Reserved 相当でコード流用不可）。また README 上は Windows 上の WSL2 前提ツールである。
   - *設計反映*: `open-secoc-lab` のコード流用を禁止し、AUTOSAR SecOC 公開仕様（Profile 1 AES-128-CMAC＋Freshness Value、および `AUTOSAR R26-11` 追加の AEAD 秘匿オプション）に基づき、vcpkg の `openssl`（`EVP_MAC` / `EVP_CIPHER`）を用いてクリーンルームで自前軽量フィルタを実装する。

3. **vcpkg 公式レジストリの版遅れ発見と未確認ポートの確定**
   - *一次確認結果*: `eclipse-cyclonedds/cyclonedds` 上流最新が **`11.1.1`**（2026-12-29）であるのに対し、vcpkg の `cyclonedds` / `cyclonedds-cxx` は **`0.10.5`** と大幅に遅れており、依存版方針（遅れ上限：マイナー 2 つ未満）に適合しない。一方 **`eProsima/Fast-DDS`** は上流・vcpkg ともに **`3.6.3`**（`Apache-2.0`）で一致する。
   - *DR-2 で未確認だった vcpkg 収録状況*: **`hdr-histogram` (`0.12.1`)**、**`tracy` (`0.15.1`, `on-demand` feature あり)**、**`msquic` (`2.4.8`, `!mingw`)**、ローカル実験用 MQTT ブローカー **`mosquitto` (`2.0.22`)** がすべて vcpkg 公式レジストリに収録されていることを確認した（`vsomeip`, `zenoh-c` は未収録）。
   - *設計反映*: DDS の第一候補（vcpkg 経由）を **`Fast DDS 3.6.3`** とし、`Cyclone DDS 11.1.1` は比較対象として CMake `FetchContent` で上流タグを直接取得する。

4. **`OpenSSL 3.5.10` LTS による耐量子暗号（PQC）ネイティブ統合**
   - *一次確認結果*: vcpkg `openssl` は **`3.5.10`**（3.5 LTS：2025-04-08 公開、**2030-04-08 EOL**）。`ML-KEM`（FIPS 203）・`ML-DSA`（FIPS 204）・`SLH-DSA`（FIPS 205）および TLS 1.3 ハイブリッド鍵交換 `X25519MLKEM768`（`0x11EC`, `RFC 10024`）を標準内蔵している。
   - *設計反映*: 別途 `liboqs`（vcpkg `0.17.0`）を導入せず、`OpenSSL 3.5.10` 一本で SecOC・TLS 1.3・DoIP over TLS (3496)・PQC 署名サイズ/遅延評価を統合する。

5. **2026 年 12 月「P-256 / PQC 移行加速」事案の正確な適用範囲**
   - *一次確認結果*:
     - **2026-08**: IETF **`RFC 10024`**（`X25519MLKEM768`）発行（[rfc-editor.org](https://www.rfc-editor.org/info/rfc10024/)）。
     - **2026-10-27**: **`NIST IR 8547`** 最終版発行（2030 年以降古典公開鍵非推奨、2035 年以降使用不可）。
     - **2026-12-02〜03**: 米 NSA の PQC 移行加速勧告を受け、Google Chrome Security Team が **2027-03-15 以降にパブリック Web PKI 証明書チェーン内の ECDSA P-256 CA 鍵の信頼を停止する**と発表（[Google Blog](https://blog.google/security/keeping-https-connections-safe-in-chrome/)）。
     - **2026-12-25**: デジタル庁が「暗号安全確保及び PQC 移行に向けたタスクフォース（PQC TF）」を設置（[digital.go.jp](https://www.digital.go.jp/press/2b413c2c-c76c-4b3c-a3e9-41b22beb1f1d)）。
   - *適用範囲の正しい区別*: P-256 の実用的な暗号解読攻撃が公開されたわけではなく、Chrome の信頼停止対象は **パブリック CA 鍵**（車内プライベート PKI やリーフ証明書自体の即時破綻ではない）。本ラボでは過度な危機論ではなく、**V2C/OTA の証明書チェーン刷新と、`ML-DSA-44` 署名（2,420 B）の車内 CAN FD / DoCAN 分割転送負荷**という工学的影響を `C-1` で定量評価する。

### 3.2 規格・論文・OS 仕様の一次検証サマリ

| 対象                                 | 検証結果（2026-12-31 時点・一次情報確認）                                                                           | 区分・注意点                                               |
| :----------------------------------- | :------------------------------------------------------------------------------------------------------------------ | :--------------------------------------------------------- |
| UDS `ISO 14229-1:2026`               | 第 4 版（2026-06-05 発行）。2020 版＋Amd 1:2022 を統合・置換、`0x86` 修正。`0x27`/`0x29` 継続                       | **一次確認済**（ISO `87962` / ANSI / Diadrom）             |
| DoIP `ISO 13400-2:2025`              | 第 3 版（2025-06-13 発行）。2019 版＋Amd 1:2023 置換、UDP/TCP 13400・TLS 3496 継続                                  | **一次確認済**（DIN / Austrian Standards / AENOR）         |
| ASAM SOVD `ISO 17978-3:2026`         | 2026-03 発行（Part 3: API）。REST/JSON ベース                                                                       | **一次確認済**（DIN / DPS）                                |
| `IEEE 802.3da-2026` / `802.3dg-2026` | `802.3da`（10BASE-T1S マルチドロップ拡張）は 2026-03-11 発行。`802.3dg`（100M 長距離＋給電）は 2026-06-23 発行      | **一次確認済**（`standards.ieee.org`）                     |
| `IEEE P802.3dm`                      | 非対称車載 Ethernet（下り 2.5/5/7.5/10 Gbps＋上り 100 Mbps）のドラフト策定中                                        | **一次確認済**（IEEE SA、`7.5` Gbps 含む）                 |
| `IEEE Std 1722-2025` & `Open1722`    | 1722-2025 ヘッダ改定・ACF CAN XL / GISF / GBB 対応が `COVESA/Open1722 v0.9.8`（2026-11〜12）に実装済                | **一次確認済**（`Open1722` リリース・docs.rs）             |
| `IEEE 802.1DG-2025` / `P802.1DGei`   | `P802.1DGei`（Time Synchronization Amendment PAR）が IEEE 802 検討一覧に掲載                                        | **一次確認済**（`grouper.ieee.org/groups/802/PARs.shtml`） |
| `CiA 613-2` (CANsec) / `AUTOSAR R26-11` | `CiA 613-2 v1.0.0` は 2026-05-29 付 DSP（会員限定）。`AUTOSAR R26-11`（2026-11-26）で CANsec・SecOC AEAD 追加    | **一次確認済**（`can-cia.org`, `CNLM 26-4`, R26-11 解説）  |
| `ADASIS` 仕様版数                    | `ADASIS v2` 最新 `2.0.5`、`ADASIS v3` の仕様リリース番号は `4.0.0`（2024-04 内部版、2025-12 公開予定）で別採番      | **一次確認済**（`adasis.org/specification/`、DR-1 の `v5.0.0` は未確認） |
| `Eclipse S-CORE 1.0`                 | 2026-12-15 正式出荷（`Apache-2.0`）。「安全認証済」ではなく ISO 26262 適合支援証跡を提供、認証責任は採用側          | **一次確認済**（`eclipse.dev/score/`, Eclipse Newsroom）   |
| `Android 17 AAOS SDV`                | `ISomeIpStack` Stable AIDL、`ISdvGateway`、`SDV-CORE-20204`（`vsock` または Ethernet）、Cuttlefish `arm64` SDV Core | **一次確認済**（`source.android.com/docs/automotive/sdv`） |
| `QNX io-sock` & `Alloy Kore`         | `io-sock` スレッド上限 700/1,000、既定優先度 21、`iflib.rx_budget`、SDP 7.1 文書内 FreeBSD 13.5 参照。`hal-05513964`（2026-02）確認 | **一次確認済**（`55 µs` は**ベストケース値**、平均/p99 ではない） |
| `OASIS VirtIO v1.4` / `vhost-vsock` / `ACRN` | `VIRTIO v1.4 CS01`（2026-04-08）、LWN `1099769`（2026-10-10 `vsock` RX 最適化パッチ）、`arXiv:2610.17899`（RTNS 2025 著者版を 2026-10-13 公開） | **一次確認済**（DR-3 の arXiv 年号疑問を解消） |
| 論文外挿・二次ブログ数値             | ① OSDI 2026 並行 GC 値（p99 76.7〜88.8 ms）は **JVM 参考値**（ART 実測ではない）、② QNX 8.0 開発者ベンチは VM 環境、③ KVM/Firecracker ブログ値 | **推定・参考値扱い**（`Platform Profile` 初期値に幅を持たせ将来較正） |

### 3.3 候補 OSS・周辺ライブラリ一次検証マスター表（2026-12-31 時点）

| 区分              | リポジトリ / パッケージ                          | SPDX ライセンス（一次確認）   | 上流最新タグ                | vcpkg 収録版        | 採用判定・統合方式                                   | 実機 PoC で確認すべき未検証点                                         |
| :---------------- | :----------------------------------------------- | :---------------------------- | :-------------------------- | :------------------ | :--------------------------------------------------- | :-------------------------------------------------------------------- |
| SOME/IP           | `COVESA/vsomeip`                                 | `MPL-2.0`                     | `3.8.0`                     | 未収録              | **採用**（Submodule / `FetchContent`、Boost `1.92.0`） | `clang-cl` ビルド、`-DBOOST_ASIO_DISABLE_IOCP` 時の p99 天井、UDP+TP 有効化手順 |
| SOME/IP 代替      | `vtz/opensomeip`                                 | `Apache-2.0`                  | `v0.2.2`                    | 未収録              | 保留（代替候補）                                     | Winsock PAL の実装有無                                                |
| DDS (第一候補)    | `eProsima/Fast-DDS`                              | `Apache-2.0`                  | `v3.6.3`                    | `fastdds 3.6.3`     | **採用**（vcpkg `x64-windows`）                      | `clang-cl` から MSVC ビルド済ヘッダ/DLL リンク時の atomic 互換性      |
| DDS (比較候補)    | `eclipse-cyclonedds/cyclonedds`                  | `EPL-2.0 OR EDL-1.0`          | `11.1.1`                    | `0.10.5`（版遅れ）  | オプション（`FetchContent` で `11.1.1`）             | vcpkg ではなく上流直接ビルド時の Windows 設定（SHM 非対応・UDP のみ） |
| Zenoh             | `eclipse-zenoh/zenoh-c` (+`cpp`/`pico`)          | `Apache-2.0 OR EPL-2.0`       | `1.10.2`                    | 未収録              | **採用**（公式 `windows-msvc` ZIP + `zenoh-cpp`）    | プリビルド DLL と `clang-cl` のリンク・`zenoh-pico` 単体ビルド可否    |
| uProtocol         | `eclipse-uprotocol/up-cpp` / `up-spec`           | `Apache-2.0`                  | `v1.0.1` / `v1.6.0-alpha.7` | 未収録              | Tier 3（`up-spec` Protobuf 最小封入層）              | `up-cpp` 純 CMake 対応状況（現状 Conan 前提）                         |
| UDS / ISO-TP      | `driftregion/iso14229`                           | `MIT`                         | `0.11.0`                    | 未収録              | **採用**（`0.10.1+` 必須、脆弱性修正済・ソース統合） | `clang-cl` 警告ゼロ確認、高分解能タイマー時の短 `STmin` 精度          |
| DoIP              | 自前最小実装（`ISO 13400-2:2025`）               | リポジトリ準拠                | —                           | —                   | **採用**（`ITransportEndpoint` 上に実装）            | TCP 13400 / TLS 3496 (`OpenSSL 3.5`) 疎通                             |
| SOVD              | `niketdhale/sovd-toolkit` 参照                   | `MIT`                         | タグなし                    | 未収録              | Tier 2（`cpp-httplib` + `glaze` 参照設計）           | `avahi-client` 無効化・Windows `clang-cl` 移植性                      |
| XCP               | `vectorgrp/XCPlite`                              | `MIT`                         | `V2.5.0`                    | 未収録              | **採用**（`FetchContent`）                           | `clang-cl` ビルド・DAQ スループット実測                               |
| CAN 仮想バス      | 自前軽量ブローカー（＋任意 `vectorgrp/sil-kit`） | 自前 / `MIT`                  | `v5.0.9` (SIL Kit)          | 未収録              | **採用**（標準: 自前 `ICanTransport`）               | DBC 解析必要時の `dbcppp v3.2.6` 併用有無                             |
| MQTT              | `eclipse-paho/paho.mqtt.cpp` / `mosquitto`       | `EPL-2.0` / `EPL-2.0 OR BSD-3-Clause` | `v1.7.0` / `v2.1.4` | `1.7.0` / `2.0.22`  | **採用**（vcpkg）                                    | `PAHO_MQTTPP_IMPORTS` 手動定義（`vcpkg#52261`）の要否確認             |
| gRPC / Protobuf   | `grpc/grpc` / `protobuf`                         | `Apache-2.0` / `BSD-3-Clause` | `v1.86.1` / —               | `1.86.1` / `7.37.1` | **採用**（vcpkg バイナリキャッシュ推奨）             | 初回ビルド時間と静的/動的リンク境界                                   |
| HTTP/3 (QUIC)     | `ngtcp2/ngtcp2` + `nghttp3`（任意 `msquic`）     | `MIT` / `MIT`                 | `v1.27.1` / `v1.20.0` (`msquic v2.6.5`) | `1.27.1` / `1.20.0` (`2.4.8`) | **採用**（`ngtcp2[openssl]` + `nghttp3`） | OpenSSL `3.5.10` バックエンドでの QUIC 1-RTT/0-RTT 接続検証 |
| AVTP / 1722       | `COVESA/Open1722`                                | `BSD-3-Clause`                | `v0.9.8`                    | 未収録              | **採用**（`FetchContent`）                           | `clang-cl` での `__attribute__((packed))` 互換、`Avtp_Udp_t` 動作確認 |
| SecOC / TLS / PQC | `openssl`（`open-secoc-lab` は流用禁止）         | `Apache-2.0`                  | `3.5.10` (LTS)              | `openssl 3.5.10`    | **採用**（vcpkg 一元化、自前 SecOC フィルタ）        | `EVP_MAC` CMAC 性能、`X25519MLKEM768` / `ML-DSA-44` 実測              |
| 計測・トレース    | `HdrHistogram_c` / `Perfetto C SDK` / `Tracy`    | `CC0-1.0` / `Apache-2.0` / `BSD-3-Clause` | `0.12.1` / `v60.0` / `0.15.1` | `hdr-histogram 0.12.1` / 同梱 / `tracy 0.15.1` | **採用**（`Perfetto` は C SDK `perfetto_c.h`） | `Tracy` `on-demand` と GUI 版一致、ETW include 順保護 |
| UI 通信・JSON     | `IXWebSocket` / `glaze` / `cpp-httplib` / `nlohmann-json` | `BSD-3-Clause` / `MIT` | `v13.0.0` / `v9.1.0` / `v0.73.0` / `v3.12.0` | すべて最新一致 | **採用**（vcpkg、`glaze` 既定）        | `IXWebSocket` 100〜250 ms Push 時のメモリ・遅延非干渉確認             |
| 外部ツール（非同梱） | `zenoh-dissector` / `wireshark-xcp-dissector` / `WinDivert` | `GPL-3.0` / `GPL-2.0` / `LGPL-3.0` | `1.10.2` / — / — | 対象外      | **リポジトリ非同梱**（導入手順案内・任意連携）       | Win11 + Npcap 再注入ループ（`WinDivert#364`）回避確認                 |

## 4. 対象プロトコル優先度と段階拡張ロードマップ

| 段階                                              | 対象プロトコル・基盤範囲 | 主な達成ゴール |
| :------------------------------------------------ | :----------------------- | :------------- |
| **Tier 1**<br>(Phase 4: MVP)                      | ① `CAN / CAN FD / CAN XL` 仮想バス<br>② `DoCAN (ISO-TP)` + `UDS` (`iso14229 0.11.0`)<br>③ 自前最小 `DoIP` (`ISO 13400-2:2025`)<br>④ `SOME/IP + SD + TP` (`vsomeip 3.8.0`)<br>⑤ `AVTP / IEEE 1722-2025 ACF` (`Open1722 v0.9.8`)<br>＋ `Transport HAL`・`6 境界プロファイラ`・`Platform Profile` 骨格・TypeScript UI MVP | PC 1 台（Windows）で単体実行・4 種図解＋Lucivo サイドカー・最小 E2E（`CAN FD → ZCU → 1722/SOME/IP` および `DoIP → UDS/DoCAN`）・`.pcapng`/`.pftrace` 出力・リアルタイム分位点可視化が一貫動作する状態 |
| **Tier 2**<br>(Phase 5: 次世代 SOA・診断・適合)   | ⑥ `DDS`（`Fast DDS 3.6.3`、比較用 `Cyclone DDS 11.1.1`）<br>⑦ `Eclipse Zenoh`（`zenoh-c/cpp 1.10.2`）<br>⑧ `ASAM SOVD` + `SOVD2UDS`<br>⑨ `ASAM XCP on Ethernet`（`XCPlite V2.5.0`） | 標準シナリオ `A-1`（SecOC 前段階）、`A-2`（制御＋XCP 競合）、`B-1`（SOME/IP vs DDS vs Zenoh 横並び比較）の完成 |
| **Tier 3**<br>(Phase 6: V2C・PQC・エッジ・全模擬) | ⑩ `SecOC`（+ `CANsec` L2 オーバーヘッド模擬）<br>⑪ `TLS 1.3` + ハイブリッド `PQC`（`X25519MLKEM768` / `ML-DSA-44`）<br>⑫ `HTTP/3 (QUIC)`（`ngtcp2` + `nghttp3`、任意 `msquic`）<br>⑬ `gRPC` + `COVESA VSS` + `MQTT 5.0`（`Paho` + `Mosquitto`）<br>⑭ `uProtocol` 封入層、`LIN` / `10BASE-T1S PLCA` (+ RCP)・`TSN` CBS/論理スロット近似 | `Platform Profile` 全 7 プリセット＆ステージ別 ON/OFF アブレーション UI、標準シナリオ `B-2` / `C-1`（PQC 署名負荷比較） / `C-2` の完成 |
| **Tier 4**<br>(Phase 7: Ubuntu 移植＆実測較正)    | Ubuntu 24.04+ / WSL2 フォーク：`SocketCAN (vcan)`、`can-isotp`、`AF_VSOCK`、`netns + veth + tc netem/taprio/cbs`、`iceoryx2` SHM | 同一評価コアのまま実カーネル機能バックエンドを追加し、KVM + Cuttlefish (`AAOS SDV`) / QEMU (`virtio-net`/`vsock`/`can`) 実測値から `EmpiricalCDF` を閉ループ較正 |
| **新規実装対象外**<br>(縮小・帯域源のみ)          | `FlexRay`、`MOST`、`ADASIS v2`、`ROS 1`、`P802.3dh (POF)`、高速 SerDes 物理波形（OpenGMSL / A-PHY / ASA-ML） | 新規実装は行わず、必要時のみカメラ/センサー等の背景トラフィック（帯域・周期源）パラメータとしてモデル化する |
