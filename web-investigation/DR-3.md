# 車載実行基盤（AAOS・QNX・ハイパーバイザ）の通信性能影響分析と単一PC評価環境への模擬実装設計

車載ネットワーク（CAN / CAN FD、SOME/IP、DDS 等）の実効通信性能は、プロトコル自体のワイヤ効率やシリアライズ処理だけでなく、その上下に介在する**実行基盤（OS・IPC・仮想化層）のスケジューリング特性とメモリコピー構造**によって数マイクロ秒から数百ミリ秒まで数桁のオーダーで変動する 。公開論文・公式仕様・各種ベンチマークを統合すると、リアルタイム優先度下で動作する **QNX Neutrino / QNX OS 8.0** のネイティブ同期 IPC（開発者ベンチマークでの往復 **約 1.5〜11.8 µs**）や `io-sock` 統合型 SOME/IP スタック（16 コア ARM SoC 実測で片道 **55 µs**）が確定的な低遅延・低ジッタを維持するのに対し 、**車載ハイパーバイザ**上の仮想化通信は構成次第で **1.8 µs 未満（SR-IOV パススルー RTT）〜約 120–222 µs（`vhost-vsock` RTT）** のベース遅延と、vCPU スケジューリングに起因する数十 µs〜数 ms のジッタを付加する 。一方、**AAOS（Android Automotive OS）と VHAL** の経路では、単発の Binder IPC 往復自体は **31〜100 µs** 程度であるものの 、複数回のプロセス境界横断、VHAL のサンプリングレート制限（**1〜100 Hz**）、Linux 非リアルタイムスケジューリング下のロック競合（Binder アロケータ競合で **> 8 ms**）、およびマネージドランタイムのガベージコレクション（ART GC の一時停止 **約 1.2〜2.1 ms**、並行マーキング時の CPU 帯域競合によるテール遅延悪化）が重畳し、実アプリの技術検証事例では Warm 状態でコールバック発火まで **約 15 ms**、プロセスの Cold Start 時には画面反映まで **800 ms 超**のテールレイテンシが報告されている 。

実機 SoC や商用ライセンスを持たない単一 PC（初期 Windows、将来 Ubuntu）上の C/C++ 評価環境においてこれらの基盤差を比較可能にするには、**アプローチ C（ハイブリッド方式）**から段階的に構築する戦略が最も合理的である。具体的には、初版（Windows / Ubuntu 共通）ではプロトコル処理層とトランスポート層の間に**状態付き確率・統計プロファイル注入層（アプローチ A）**を組み込み、Windows カーネルのタイマスリープ粒度制約（ミリ秒単位の分解能制限 ）を回避する「仮想タイムスタンプ加算（Simulated Clock）」と「高分解能タイマ＋ビジースピン併用待機」によって µs 単位の再現性と高速な比較評価を実現する。その後、Ubuntu（KVM 対応）環境へ移行した段階で **Cuttlefish（AAOS SDV / Android 16・17）および QEMU/KVM + VirtIO（アプローチ B）**をキャリブレーション用基準環境として稼働させ、`Perfetto`（`ftrace` / `binder`）や Linux `timerlat` で実測した遅延分布（経験 CDF）をアプローチ A のプロファイルパラメータへ逆算反映する構成が推奨される 。

なお、本レポートでは公知の一次情報（公式ドキュメント・査読付き論文・カーネルパッチ計測）から定量値が得られる項目と、開発者コミュニティ／技術ブログの実測値、および商用 NDA や新規仕様ゆえに公開値が存在しない項目を厳密に区別し、一次情報が存在しない項目には「**一次情報なし（一般論・推定レンジ）**」と明記して根拠とともに整理する。

---

## 1. 各プラットフォームが車載通信に与える性能影響の構造と定量目安

車載セントラルコンピュート（HPC）や統合コックピット／ドメインコントローラでは、同一の車載 Ethernet（SOME/IP）や CAN FD フレームであっても、NIC / コントローラ着信後にアプリケーションへ到達するまでに通過する特権境界（EL2 ハイパーバイザ・EL1 カーネル・EL0 ユーザ空間）の回数、メモリコピー方式、およびスレッド起床の優先度制御が実行基盤ごとに根本的に異なる 。まず 3 基盤における通信データパスと主要ボトルネックの構造差を俯瞰し、続いて各基盤の内部メカニズムと定量オーダーを分析する。



### 1.1 AAOS（Android Automotive OS）と VHAL・AAOS SDV

#### 通信経路のアーキテクチャ構造（標準 VHAL 経路と 2026 年 AAOS SDV 経路）
AAOS における車両通信パスは、従来の車両プロパティ抽象化を中心とした**標準 VHAL 経路**と、2026 年（Android 16〜Android 17 / AAOS SDV 26Q4）にかけて整備されたサービス指向の **AAOS SDV（Software-Defined Vehicle）SOME/IP 連携経路**の 2 系統に大別される 。

標準 VHAL 経路では、車載バス（CAN や SOME/IP 等）から受信した信号は独立したネイティブプロセスとして動作する **VHAL（Vehicle HAL）** に入り、Android 13 以降で導入された AIDL インターフェース（`IVehicle.aidl`、Android 16 では VHAL V4）を介して `system_server` 内の **`CarService`** へと **1 回目の Binder IPC**（`oneway onPropertyEvent` や非同期バッチ応答 `onGetValues` / `onSetValues`）で転送される 。`CarService` は権限検査やレート変換を行った後、各 Android アプリケーションプロセスの `CarPropertyManager` コールバックへ **2 回目の Binder IPC** を発行し、アプリ側の Binder スレッドプールから処理スレッドへイベントを引き渡す 。なお、ハイパーバイザ上の仮想化 AAOS リファレンス構成（Cuttlefish ベースの `trout`）では、ゲスト AAOS 側の VHAL クライアントが `virtio-vsock` 上の **`GRPC-vsock`** を用いてホスト側の VHAL サーバーと通信する階層がさらに下位に付加される 。

一方、2026 年に公開された **AAOS SDV アーキテクチャ**では、センターディスプレイ（IVI）以外の車両ドメイン（クラスタ等）へも Android ベースのサービスバンドル（APEX 形式）を拡張するため、**VSIDL（Vehicle Service Interface Definition Language）** と **SDV Gateway（`ISdvGateway`）** が導入された 。この経路では、パートナー独自の SOME/IP スタックまたはオープンソースの **COVESA `vsomeip`** 上に構築されたリファレンス実装を、`hardware/sdv` 配下の **`ISomeIpStack`（Stable AIDL）** を介して統合する 。SOME/IP スタックは VSIDL エージェント（プロバイダ）から `SomeIpType` / `SomeIpStruct` によるペイロードシリアライズ定義や AUTOSAR ARXML / `vsomeip` 互換の `service_id`・`instance_id`・`eventgroup_id` マッピングメタデータを取得し、Pub/Sub イベントおよび RPC メッセージを送受信する 。VHAL を含むネイティブサービスやリファレンス実装の **VHAL Proxy** は、`ISdvGateway` AIDL API を直接利用するか SDK の C API を介して車載ネットワークサブシステムへ接続できるため、従来の Java 層 `CarService` に依存しないネイティブサービス連携も可能となっている 。

#### ボトルネック要因と定量的オーダー
第 1 のボトルネックは **Binder IPC のコンテキストスイッチ・シリアライズ・ロック競合**である。Binder IPC はカーネルドライバ（`/dev/binder`）を介したトランザクション転送を行うため、複数回のタスクスイッチと起床処理を伴う 。100 バイトの小ペイロードにおける 2-way 往復遅延（RTT）は、ストレージロギング論文（IEEE MSST 2016 `xLog`）のマイクロベンチマークで **約 100 µs**（サービス内部のネイティブ処理 20 µs に対して支配的ボトルネック）、近年のハイエンド SoC（Qualcomm SM8850、Linux Plumbers Conference 2026 での `binderThroughputTest`、`drop_caches` 並行負荷下 2 ワーカー計測）で **平均 31〜68 µs、p99 で 88〜148 µs**（ロック分割パッチ適用時は平均 21〜22 µs、p99 で 46〜58 µs）と報告されている 。また、ペイロードが Binder のインラインメモリ制限（AOSP `LargeParcelable` ライブラリ実装では **4 KB**）を超えると、共有メモリファイル記述子（`sharedMemoryFd`）を生成・マップしてシリアライズ済み `Parcel` を受け渡す経路へ切り替わる 。さらにテール遅延の要因として、標準カーネルの Binder バッファアロケータ（`alloc->mutex`）では低優先度タスクがロック保持中にスリープすることで高優先度トランザクションがブロックされ、**8 ms を超える（> 8 ms）** 優先度逆転スパイクが観測されている 。

第 2 のボトルネックは **非リアルタイムスケジューリングとクロスプロセス優先度逆転**である。Android では RT スケジューリングクラス（優先度 0–99）はオーディオ処理や `SurfaceFlinger` 等の限られたパイプラインにのみ付与され、通常のアプリケーションや多くのサービスは非 RT スケジューラ（CFS / EEVDF）および `cgroup` 制限下で動作する 。USENIX OSDI 2026 の `MUSched` 論文が指摘する通り、Linux カーネルのローカル `futex` / `rt_mutex` 向け優先度継承は Binder IPC パスや `cgroup` 境界を跨いでは機能しないため、高優先度スレッドが低優先度サービスタスクの応答を待つ優先度逆転が構造的に発生する 。AOSP 公式のジッタ解析ガイドでも、同一優先度での割り込み／プリエンプション無効化による **20 ms 級**の起床遅延や、メモリマップトファイルのページキャッシュミスに伴う **10 ms 以上**のディスク I/O ブロッキングが主要なジッタ源として挙げられている 。実際の車載ユースケースとして、リバースギア連動カメラ（RVC）のイベント伝播を追跡したエンジニアリング技術記事（ProAndroidDev, 2026）では、CAN バスからの `VehicleProperty::GEAR_SELECTION`（`ON_CHANGE` モード）認識を `T+0 ms` としたとき、プロセス生存時（Warm Start）でもアプリの `CarPropertyManager` コールバック発火までに **`T+15 ms`**（5 つのサービス境界と Binder スレッドプールを横断して初ピクセル描画まで `約 150 ms`）を要している 。さらにメモリ圧迫時に `lmkd`（Low Memory Killer Daemon）がプロセスを終了させていた場合（Cold Start）、Zygote によるプロセス fork だけで **200〜400 ms** が費やされ、初回フレーム合成完了まで **800 ms 超**に達する 。

第 3 のボトルネックは **Java / ART ガベージコレクション（STW 一時停止と並行マーキングの CPU 競合）**である。Android 8 以降の Concurrent Copying（CC）や Android 14 以降の **Concurrent Mark-Compact（CMC）**、さらに Android 17 で CMC 上に導入された**世代別（Generational）GC**（Google Play システムアップデート経由で Android 12 以降へも展開）により、ヒープサイズに比例しない短い一時停止が実現されている 。それでも STW（Stop-The-World）ポーズはゼロではなく、AOSP 公式ドキュメントの累積 GC ログ例では世代別並行コピーのポーズ時間が **平均 1.830 ms（99% 信頼区間 1.464〜2.133 ms、最大 2.133 ms）**、明示的 CMS ログ例でも **1.195 ms**（GC 総所要時間 87.219 ms）と記録されている 。加えて、通信テールレイテンシに大きく影響するのが**並行マーキング中の CPU 帯域奪取**である。JVM の並行 GC（Shenandoah / ZGC 等、`SPECjbb2015`）を評価した USENIX OSDI 2026 の研究では、STW ポーズ平均自体が `1.91 ms` や `0.04 ms` と極めて短くても、並行マーキングスレッド（4〜8 スレッド）稼働中は GC が **46.2%〜55.4% の CPU オーバーヘッド**を消費して総 CPU 使用率が **98.2%** に達し、アプリケーション応答遅延は **p50 の 4.0〜4.8 ms から、p90 で 19.3〜26.6 ms、p99 では 76.7〜88.8 ms** へと 1 桁以上悪化することが示されている 。オブジェクト生成頻度（Object Churn）が高い車載 Java/Kotlin サービスやアプリ層でも、これと同様の並行 GC 起因のスケジューリング遅延が生じる 。

第 4 のボトルネックは **VHAL のサンプリングレート制限・バッチング・VUR、および SDV `vsomeip` のプロトコル処理コスト**である。連続値（`CONTINUOUS`）プロパティは `minSampleRate` / `maxSampleRate`（Hz）の範囲内で購読レートが制御され 、アプリ側の `CarPropertyManager` 定数は **`SENSOR_RATE_NORMAL` = 1 Hz（周期 1,000 ms）**、**`SENSOR_RATE_UI` = 5 Hz（200 ms）**、**`SENSOR_RATE_FAST` = 10 Hz（100 ms）**、**`SENSOR_RATE_FASTEST` = 100 Hz（10 ms）** に規定されている 。また、`getValues` / `setValues` や `onPropertyEvent(VehiclePropValues)` は複数要求・複数イベントのバッチ転送を行う設計であり 、購読者全員が **Variable Update Rate（VUR）** を有効化した場合は値の変化しない連続イベントが VHAL で抑制される 。
なお、2026 年公開の AAOS SDV `ISdvGateway` / `ISomeIpStack` 変換層単体の定量オーバーヘッドについては **一次情報なし（一般論・推定レンジ：AIDL 1〜2 ホップ＋VSIDL シリアライズ相当として数百 µs〜数 ms オーダーと推定）** である。ただし、そのリファレンス実装の基盤である **COVESA `vsomeip`** 単体を Linux 上で評価した学術論文（IEEE 2025 / arXiv:2505.02734）では、小メッセージ（1 KB、200 Hz IMU）の最大通信遅延が **7.817 ms**（Zenoh の約 2 倍）、TCP（Reliable）モード時のカーネル呼び出し遅延が **最大 5.10 ms** に達し、さらに `vsomeip` が SOME/IP-TP（UDP フレーム分割）を未実装であるために大容量データ（4,000 KB カメラ画像）では TCP 転送が強制され、Ethernet 経由で中央値 **56.225 ms**（同一ノード IPC でも **22.979 ms**、別トポロジ構成では **123.425 ms**）を要することが報告されている 。また、通信開始時の SOME/IP-SD（Service Discovery）には初期ランダム待機（10〜100 ms）に伴う **13〜103 ms** のセッション確立遅延が発生する 。

---

### 1.2 QNX Neutrino RTOS（QNX SDP 7.1 / QNX OS 8.0）

#### 通信経路のアーキテクチャ構造（`io-sock`・マイクロカーネル IPC・リソースマネージャ）
QNX Neutrino（QNX SDP 7.1 および次世代の QNX SDP 8.0 / QNX OS 8.0）は、スレッドスケジューリング・同期メッセージパッシング・割り込みリダイレクト等の最小機能のみをマイクロカーネル（`procnto`）に実装し、ネットワークスタックやドライバをメモリ保護されたユーザ空間プロセス（リソースマネージャ）として分離実行する 。

ネットワークスタックについては、従来の **`io-pkt`**（`devnp-*` ドライバ、デフォルトで CPU コアあたり 1 スレッド生成、L2 マルチスレッド構成）の置き換えとして、QNX SDP 7.1 で **FreeBSD カーネルのネットワークスタックを移植した高性能スタック `io-sock`**（`devs-*` ドライバ、SDP 7.1 文書では FreeBSD 13.5 系、SDP 8.0 文書では FreeBSD 14.4 系に準拠）が導入され、QNX SDP 8.0 で標準更新された 。`io-sock` はマルチストリームかつ大メッセージ・大バッファのユースケース向けに設計されている 。ユーザ空間アプリは共有ライブラリ `libsocket.so`（`io-sock` では静的ライブラリ `libsocket.a` は廃止）をリンクし、アプリが呼び出す BSD ソケット API や POSIX ファイル記述子操作（`open()` / `read()` / `write()` / `ioctl()`）は、`libsocket.so` によって QNX ネイティブのメッセージパッシング（`MsgSend` / `MsgReceive` / `MsgReply`）へ変換され、`io-sock` 上部の**リソースマネージャ層**と通信する 。

さらに 2026 年 2 月に公開された QNX と Vector の共同研究論文（"Alloy Kore" / QNX 8.0.3、16 コア ARM SoC 2.0 GHz）では、従来の独立プロセス型 SOME/IP デーモンを廃し、**SOME/IP ミドルウェア機能を `io-sock` ネットワークスタック内部へ直接統合**したうえで、事前確保共有メモリ（SHM）と通知プリミティブでアプリと直結するアーキテクチャが提示されており、デーモン↔ネットワークスタック間の IPC とコンテキストスイッチを排除している 。

#### ボトルネック要因と定量的オーダー
第 1 の特性は **優先度ベース・プリエンプティブスケジューリングと割り込み処理（ISR / IST）の確定性**である。QNX 公式製品仕様によれば、割り込みレイテンシはカーネル空間で ISR を実行する **QNX SDP 7.1 で `< 50 µs`**、セキュアな割り込みサービススレッド（IST: Interrupt Service Threads）モデルを採用した **QNX SDP 8.0 では `約 10〜20 µs`** と公表されている 。QNX Everywhere（QNX 8.0）を用いた開発者コミュニティの検証事例でも、動的メモリ確保とブロッキング I/O を排除した 50 Hz リアルタイム安全監視ループ（`AegisRT`、7,591 ティック）において、IPC 判定レイテンシは **平均 10.3 µs、p95 で 17.6 µs、最大 411.1 µs** とサブミリ秒境界内に収まっている 。

第 2 の要因は **マイクロカーネル同期 IPC（`MsgSend`）の直接コピー特性と優先度設定の影響**である。QNX の `MsgSend()` は同期型であり、カーネル内にデータキューイングを持たない 。サーバー側が既に `MsgReceive()` で待機（`RECEIVE-blocked`）している状態でクライアントが `MsgSend()` を呼ぶと、クライアントは即座に `REPLY-blocked` へ遷移すると同時に、カーネルの余分な次スレッド探索なしで実行コンテキストがサーバーへ直結され、**MMU のページテーブル操作を伴わずに送信側アドレス空間から受信側アドレス空間へデータが直接コピー**される（短メッセージには中間バッファ最適化が自動適用され、また最大 524,288 パートの **Multipart IOV** により不連続なヘッダとリングバッファ領域を事前結合コピーなしで単一転送できる）。さらに、メッセージ駆動の優先度継承（Priority Inheritance）により優先度逆転が防止される 。
定量目安として、QNX Everywhere（QNX SDP 8.0 x86_64、VM / QEMU 環境）を用いた開発者コミュニティの公開マイクロベンチマークでは、`MsgSend` / `MsgReceive` / `MsgReply` の往復遅延は軽負荷時（`starpulse-qnx` / `rt_path_bench`、2,000〜10,000 サンプル）で **p50 = 1.49〜1.81 µs、p95 = 3.56 µs、p99 = 31.88〜118.77 µs**（非ブロッキング Pulse 通知 `MsgSendPulse` は **約 4〜24.5 µs**）、リソースマネージャ（`/dev/safety_gate`）を介した C99 ルール判定の Warm パスで **54〜86 µs**（初回ページフォルトや再起動直後の Cold パスでは **2.8〜3.16 ms**）が観測されている 。特に重要なのが優先度設定の影響であり、16 個の CPU ビジースレッドで飽和負荷をかけた実験（`qnx-latency-lab`、20,000 サンプル）では、リアルタイム優先度（`SCHED_FIFO 60`）設定時の `MsgSend` 往復が **p50 = 11.8 µs、p99 = 30.7 µs** を維持したのに対し、**デフォルト優先度（非 RT）では CPU 負荷スレッドの後ろに待たされることで p50 = 4,989 µs（約 5.0 ms）、p99 = 9,057 µs（約 9.1 ms）へと 400 倍以上悪化**している 。また、大容量ペイロードではコピー帯域が制約となるため、最高帯域を持つ共有メモリ（SHM）と Pulse 通知を組み合わせる設計が採られる 。

第 3 の要因は **`io-sock` におけるスレッドプール上限・優先度不一致・バッチ処理（`iflib`）のトレードオフ**である。`io-sock` と旧 `io-pkt` を同一ハードウェア上で直接比較したマイクロ秒単位のレイテンシ数値は **一次情報なし（一般論・推定レンジ：公式資料では `io-sock` が大バッファ・マルチストリーム時のスループットおよび OS 全体のスループットを向上させると位置づけられており、単発小パケット遅延は共に数十 µs オーダーと推定）** である 。一方で QNX 公式ドキュメントには、`io-sock` の通信性能を左右する具体的な内部制約が明記されている。まず `io-sock` はリソースマネージャスレッド上限 **700**・総スレッド上限 **1,000**（`qnx.pool.max` 等で調整）を持ち、スレッド枯渇時には新規要求が完全にブロックする 。次に、リソースマネージャスレッドは要求元クライアントの優先度を継承するものの、**パケット受信等を処理する `io-sock` サービススレッド（デフォルト優先度 21）はアプリ優先度を継承しない**ため、アプリの優先度が 21 と異なると相互プリエンプションが発生し、CPU 使用率増加とスループット低下を招く 。また、PCI ドライバフレームワーク `iflib` の受信バッチ上限 `rx_budget`（デフォルト **16 パケット**）を増やすと高負荷スループットは向上するが、他フローのスタック内待ち時間（レイテンシ）が増大するトレードオフが存在する 。
なお、前述の 16 コア ARM SoC（QNX 8.0.3、10GbE）における **`io-sock` 統合型 SOME/IP 論文**では、Ethernet ドライバ受信からアプリ受信までの 1,024 バイトイベント到達遅延として **ベストケース 55 µs** が実測されており、従来の独立デーモン構成（MICROSAR Adaptive `r11.25.36` ＋ 標準 QNX 8 ネットワークスタック）に対して **1:1 通信で 33% の遅延削減**（逆算すると従来の独立デーモン＋IPC 構成は **約 82 µs** 相当）、**1:5 配信で平均 22% の遅延削減**および **44%〜50.2% の総 CPU コア負荷削減**を達成している 。

---

### 1.3 車載ハイパーバイザ（Type-1: QNX Hypervisor, INTEGRITY Multivisor, Xen, Jailhouse, Bao, ACRN, KVM）

#### 通信経路のアーキテクチャ構造（VirtIO・共有メモリ IPC・パススルー）
単一 SoC 上に安全系 OS（QNX / RTOS）と情報系 OS（AAOS / Linux）を混載するミックスド・クリティカリティ構成では、Type-1 ハイパーバイザ上の通信パスは以下の 4 形態に整理される 。

第 1 は **準仮想化ネットワーク（`virtio-net`）** であり、ゲスト側 Frontend ドライバとホストドメイン／特権 VM（QNX Hypervisor の `qvm` ホストドメイン、Xen の Dom0、ACRN の Service VM、KVM の `vhost-net` / QEMU / `crosvm`）側の Backend ドライバが、ゲスト物理メモリ上の共有リングバッファ（**`virtqueue`**）と通知（Available / Used buffer notifications）を用いてフレームを交換する 。第 2 は車載バス向けの **準仮想化 CAN（`virtio-can`）** であり、OASIS VirtIO v1.4 仕様（`device-types/can`）および Linux ドライバ（`CONFIG_CAN_VIRTIO_CAN`）として定義されている 。`virtio-can` は送信用 `can-tx`（Queue 0、最大 128 in-flight メッセージ、NAPI ポーリング＋割り込み）、受信用 `can-rx`（Queue 1、128 受信バッファ、NAPI 処理）、制御用 `can-state-ctrl`（Queue 2、Mutex と completion による同期 Start/Stop 制御）の **3 本の virtqueue** で Classic CAN / CAN FD フレームを扱い、QEMU（10.2 以降）では汎用 `vhost-user` デバイス経由で外部バックエンドを接続する 。第 3 はゲスト・ホスト間の TCP/IP スタックやブリッジを介さずに POSIX ソケット API（`AF_VSOCK`）を提供する **`virtio-vsock`（`vhost-vsock`）** であり、AAOS 仮想化リファレンス `trout` の VHAL 通信（`GRPC-vsock`）に採用されている 。第 4 は **共有メモリ直接 IPC（`ivshmem` / Xen 共有メモリリング / `OpenAMP` `RPMsg`）およびハードウェアパススルー（SR-IOV）** である。Jailhouse や QEMU は PCI デバイスとして共有物理ページとドアベル割り込みを露出する `ivshmem`（`ivshmem-v2` / `ivshmem-plain`）を提供し 、非対称マルチプロセッシング（AMP）標準の **OpenAMP / RPMsg** は共有メモリ上の単一ライタ・単一リーダ `vring` と **16 バイト固定ヘッダ**（送信元 4B、宛先 4B、16B アライン用予約 4B、ペイロード長 2B、フラグ 2B）を用いてロックフリー通信を行う 。

#### ボトルネック要因と定量的オーダー
ハイパーバイザ層における第 1 のオーバーヘッドは **VM Exit / VM Entry・MMIO トラップ・仮想割り込みコントローラ（vGIC）の処理時間**である。車載リファレンス SoC である **Renesas R-Car H3** 上で軽量 2 階層ハイパーバイザ `GearV` と `KVM` を比較した学術論文（arXiv:2106.04514）および静的パーティショニング型ハイパーバイザ（**Jailhouse** on Nvidia Jetson TK1、**Bao** on ARMv8）の一次計測値を以下の表にまとめる 。

| 計測項目・プラットフォーム | 軽量 / 静的分割型ハイパーバイザ実測値 | KVM（スプリットモード）実測値 | 備考・メカニズム |
| :--- | :--- | :--- | :--- |
| **Hypercall (HVC 遷移)** (R-Car H3) | **441 ns** (`0.44 µs`, GearV) | **3,458 ns** (`3.46 µs`) | KVM はホスト VM へのフルコンテキスト遷移を伴う |
| **VM Trap (MMIO エミュレーション)** (R-Car H3) | **732 ns** (`0.73 µs`, GearV) | **4,366 ns** (`4.37 µs`) | VirtIO MMIO レジスタ書込み等で発生 |
| **World Switch (vCPU 切替)** (R-Car H3) | **1,485 ns** (`1.49 µs`, GearV) | **1,729 ns** (`1.73 µs`, 推計値) | VM 間の完全なレジスタ退避・復元コスト |
| **Virtual IPI / I/O Out 往復** (R-Car H3) | IPI: **9.93 µs** / I/O Out: **8.77 µs** (GearV) | IPI: **9.04 µs** / I/O Out: **7.81 µs** | 仮想デバイス VM への通知〜応答完了 |
| **割り込み遅延オーバーヘッド** (Jetson TK1 / ARMv8) | **+810 ns** 平均 (Jailhouse, バス負荷時最大 **5.56 µs**)<br>**+430 ns** 平均 (Bao vGIC) | — | ベアメタル平均 `0.45 µs` に対し Jailhouse 有効時 `1.25–1.26 µs` |

なお、商用車載ハイパーバイザのうち **Green Hills INTEGRITY Multivisor** については、64 ビット車載 SoC 向けの VirtIO ベースデバイス共有および共有メモリ通信の採用は確認できるものの 、VM Exit や IPC レイテンシの公開ベンチマーク数値は **一次情報なし（一般論・推定レンジ：RTOS マイクロカーネル型仮想化基盤として上記サブ µs〜数 µs オーダーのトラップ領域と推定）** である。

第 2 の支配的要因は **vCPU スケジューリング遅延と時間隔離（コアピンニング）の有無**である。単発の VM Exit が数 µs 以下であっても、送受信タスクを担う vCPU が物理コアからプリエンプトされると遅延は一気に数百 µs〜数 ms へ拡大する 。R-Car H3 上の 1 時間 `cyclictest`（`PREEMPT_RT` Linux ゲスト）では、ベアメタルの最大遅延 **40 µs（平均 6 µs）** に対し、RT ハイパーバイザ（GearV）＋パススルー vGIC で **最大 45 µs（平均 6 µs）**、エミュレート vGIC で **最大 75 µs（平均 13 µs）** に抑えられた一方、汎用 **KVM 上の RT VM では最大 4,337 µs（4.34 ms、平均 51 µs）**、非 RT VM では **最大 28,120 µs（28.12 ms）** まで悪化した 。また、Intel Atom E3950 上の ACRN ハイパーバイザ計測（RTNS 2025 / arXiv:2610.17899）では vCPU コンテキストスイッチ最大オーバーヘッドが **165 µs**（タスク切替最大 **115 µs**）、Bao 上のリアルタイム VirtIO 共有機構 **BiRtIO**（MQPRIO + CBS シェーパ併用）での平均レイテンシジッタが **243.96 µs** と報告されている 。これに対し、**QNX Hypervisor 8.0**（ISO 26262 ASIL D 認証取得済み）の公式ベンチマーク白書では、デフォルトのラウンドロビン・タイムスライスは **4 ms** ながら高優先度 vCPU による即時プリエンプションと優先度継承を備え、4 つの vCPU を物理コアへ 1 対 1 ピンニングした負荷試験では 3 秒間のトレース中 **2.998 秒間**連続稼働する高い時間隔離性が示されている （別の車載仮想化調査論文でもピーク負荷時の重要 QNX プロセス遅延を **100 µs 未満**に保つ設計が報告されている ）。

第 3 の要因は **仮想 NIC（`virtio-net` / `vsock`）のコピー・ブリッジコストと共有メモリ／パススルー（SR-IOV）の性能差**である。KVM 上のネットワークトポロジを比較した技術ブログのベンチマーク整理では、`Linux Bridge + VirtIO` の 64 バイトパケット平均 RTT が **28〜45 µs**（1.2〜2.5 Mpps、25GbE でホスト 4〜8 コア消費。また Firecracker microVM 公式仕様での `virtio-net` 平均付加遅延は **60 µs / 0.06 ms** 、KIT の Xen 論文における Linux ゲスト間 UDP RTT は **110 µs 以上** ）であるのに対し、ハードウェア DMA を直接ゲストへ割り当てる **`SR-IOV + VFIO-PCI` では平均 RTT `< 1.8 µs`**（35+ Mpps、ホスト CPU コア消費 0）へと 1 桁以上短縮される 。R-Car H3 の仮想 GPU 評価でも、`virtio-net` を VM 間通信（IVC）に使うとデータコピー負荷によりベアメタル比 **約 80%** の性能にとどまるが、共有メモリ型 IVC へ変更すると **約 90%** まで改善する 。また、**QNX Hypervisor 8.0**（Intel Raptor Lake 32 コア、QNX SDP 8.0.1 `io-sock` ゲスト間 Iperf2 計測）では、ホストブリッジ経由のゲスト間 **TCP スループットが 2,400 Mbps**（ゲスト↔ホスト直接は **2,900 Mbps**、外部 1GbE 経由は **940 Mbps**）であるのに対し、VirtIO TSO（`0x7fc3`）を有効化した**ゲスト間直接 VirtIO リンクでは 18,900 Mbps（18.9 Gbps）** と約 7.9 倍の TCP スループットを達成している（なお 1G ターゲットの UDP スループットはいずれのゲスト経路も **703〜708 Mbps**）。

一方、ソケット型の **`vhost-vsock`（`AF_VSOCK`）** は、Linux カーネルパッチシリーズの 10,000 回 Ping-Pong ベンチマーク（LWN, 2026 年 10 月）において、平均 RTT が **64B で 119.7〜222.0 µs、256B で 120.6〜127.0 µs、4KB で 121.9〜130.4 µs**、エンドツーエンド受信スループットが 64B の **0.11〜0.25 Gbps** から 4KB〜16KB で **3.83〜8.25 Gbps** と計測されている（なおユーザ空間 VMM 実装の vsock マルチプレクサ経由で HTTP 単発要求を送った開発者報告では約 2 ms を要した例もある）。ゼロコピー共有メモリでは、前述の KIT による **Xen ゲスト間共有メモリリングバッファ IDC（512B）が往復約 48 µs**（ペイロード増大時もほぼ一定）を達成している 。これに対し **OpenAMP / RPMsg** を Linux ユーザ空間から標準ドライバで利用する場合、TI AM62x 公式技術資料によれば DDR 共有メモリ上の **固定 512B パケット制限（16B ヘッダ＋496B データ、64 KB 転送には 133 分割と 133 回の割り込みが必要）** と複数回のメモリコピーにより、平均レイテンシは **約 100 µs オーダー**（さらに低クロックな STM32MP1 Cortex-A7↔M4 上で Netlink / TTY コピーを重ねた開発者ブログ実測では 512B で **11.97〜21.38 ms**）となる 。なお、**`virtio-can` 単体**および **`ivshmem` 単体**（初期 100 MB マップ時間は KVM で `5.4〜5.5 ms` ）の車載マイクロ秒通信ベンチマークについては **一次情報なし（一般論・推定レンジ：`virtio-can` は `virtqueue`＋`vhost-user` 通知構造から片道 +15〜80 µs 程度＋ホスト vCPU ジッタ、`ivshmem` は共有メモリ＋ドアベル構成として Xen SHM IDC の往復約 48 µs と同オーダーと推定）** である 。

---

### 1.4 3基盤の定量指標横断サマリ

以上の調査結果から、各実行基盤における代表的な通信経路のレイテンシ・ジッタ・スループット目安と一次情報の有無を以下の横断比較表および 3 段複合チャートに集約する。

| 実行基盤・通信経路 | ベース／中央値遅延 (p50 / Mean) | テール遅延・ジッタ (p99 / Max) | スループット・帯域特性 | 支配的ボトルネックと情報源の性質 |
| :--- | :--- | :--- | :--- | :--- |
| **AAOS: 単発 Binder IPC** (`AIDL` ネイティブ層) | **31–100 µs** (RTT, 小ペイロード) | **88–148 µs** (通常 p99)<br>**> 8,000 µs (> 8 ms)** (ロック競合時) | 27k–89k iter/s (2 workers)<br>**4 KB** 超で共有メモリ FD 切替 | `/dev/binder` `ioctl`・切替、`alloc->mutex` 優先度逆転（学術論文・LPC 2026 一次計測） |
| **AAOS: VHAL → CarService → App** (`CarPropertyManager`) | **約 15 ms** (Warm コールバック発火 `T+15 ms`) | **76.7–88.8 ms** (並行 GC p99 参考値)<br>**800 ms+** (`lmkd` Cold Start 描画) | 連続値は **1 / 5 / 10 / 100 Hz** 制限＋バッチ配信・VUR 抑制 | 2 ホップ Binder、CFS `cgroup` 優先度逆転、ART GC STW (**1.2–2.1 ms**)＋CPU 競合（AOSP 公式＋技術記事・OSDI JVM 論文） |
| **AAOS SDV (2026): SOME/IP** (`ISdvGateway` / `vsomeip`) | `ISdvGateway`: **一次情報なし**<br>`vsomeip` 1KB: 数 ms 級 | `vsomeip` 1KB Max: **7.82 ms** (TCP カーネル遅延 **5.10 ms**)<br>SD 探索: **13–103 ms** | SOME/IP-TP 未実装により大データは TCP 強制 (4MB: **23–123 ms**) | **一次情報なし（`ISdvGateway` 単体）**；`vsomeip` 数値は Linux 上の IEEE 査読論文 |
| **QNX SDP 7.1 / 8.0: 割り込み & `MsgSend` IPC** | 割り込み: **10–20 µs** (8.0 IST) / **< 50 µs** (7.1)<br>IPC RTT: **1.5–11.8 µs** (RT FIFO) | RT FIFO 飽和負荷 p99: **30.7 µs**<br>非 RT 飽和負荷 p50/p99: **5.0 / 9.1 ms** | 直接アドレス空間コピー (IOV 52 万要素対応)；大容量は SHM＋**4 µs** Pulse | 割り込み値は QNX 公式仕様；IPC 値は QNX Everywhere (VM/QEMU) 開発者実測 |
| **QNX OS 8.0: `io-sock` & OS 統合型 SOME/IP** | 統合 SOME/IP (1KB 片道): **55 µs**<br>独立デーモン型逆算: **約 82 µs** | RT 監視ループ Max: **411 µs**<br>(`io-sock` vs `io-pkt` 直接比較は **一次情報なし**) | 10GbE〜18.9Gbps (VirtIO TSO)；`rx_budget` (既定 16) で遅延とトレードオフ | 優先度 **21** 不一致時のプリエンプション、スレッド上限 (700/1000) 枯渇（QNX 公式＋QNX/Vector 論文） |
| **Hypervisor: `virtio-net` / `virtio-can` / `vsock`** | `virtio-net` RTT: **28–60 µs**<br>`vhost-vsock` RTT: **120–222 µs** | BiRtIO 平均ジッタ: **244 µs**<br>汎用 KVM RT VM Max: **4.34 ms** | QNX HV 8.0 TCP: Bridge **2.4 Gbps** vs 直接 VirtIO (TSO) **18.9 Gbps** | vCPU 切替 (**最大 165 µs**〜4ms スライス) とコピー (~20% 劣化)；`virtio-can` 単体遅延は **一次情報なし (推定 +15–80 µs)** |
| **Hypervisor: 共有メモリ & SR-IOV パススルー** | **SR-IOV RTT: < 1.8 µs**<br>Xen SHM IDC RTT: **48 µs**<br>Linux RPMsg: **約 100 µs** | Jailhouse バス負荷時 Max: **5.56 µs** (+0.81 µs 平均)<br>R-Car H3 RT HV Max: **45–75 µs** | SR-IOV: **35+ Mpps** (ホスト CPU 0)<br>Linux RPMsg は **496B/パケット** 分割制約 | INTEGRITY Multivisor 及び `ivshmem` 単体通信値は **一次情報なし**；SR-IOV 比較は技術ブログ整理 |



これらのデータが示す重要な構造的特徴は、**基盤間の性能差が単なる平均遅延の定数オフセットではなく、確率分布の裾の重さ（ロングテール）とストリーム変換則（レート間引き・パケット分割・バッチ化）に現れる**点にある。リアルタイム優先度下の QNX では CPU 飽和負荷時でも p50（`11.8 µs`）と p99（`30.7 µs`）の乖離が約 2.6 倍に収まるのに対し 、AAOS や非 RT 仮想化環境ではロック競合、並行 GC による CPU 帯域圧迫、vCPU プリエンプションによって p50 と p99〜Max の間に数十倍〜数百倍のスパイクが発生する 。したがって単一 PC 評価環境では、固定値の `sleep()` を挿入するだけでは不十分であり、バッチ・間引き・バースト遅延状態を分離して扱う設計が求められる。

---

## 2. PC 1台（Windows / 将来Ubuntu）での模擬アプローチ比較

実機 SoC や商用ライセンス（商用 QNX SDP / QNX Hypervisor / INTEGRITY Multivisor）を持たない PC 1 台の環境において、上記 3 基盤の性能影響を模擬・比較するためのアプローチ A・B・C を技術的制約と運用性の観点から比較する。

### 2.1 各模擬アプローチのメカニズムとホストOS上の制約

**アプローチ A（ソフトウェア統計・確率モデル注入）**は、C/C++ の通信パイプライン上に「Platform Profile（固定オーバーヘッド＋ペイロード比例コピー遅延＋確率分布ジッタ＋GC／プリエンプションを模擬するバースト遅延＋VHAL サンプリング／バッチング／キュー制約）」をソフトウェア層として注入する方式である。この方式を初期ターゲットである **Windows PC** 上で実装する際、最大の技術的課題となるのが **Windows カーネルのスレッドタイマ分解能**である。Microsoft 公式ドキュメントが示す通り、`timeBeginPeriod(uPeriod)` で要求できる定期タイマの最小分解能パラメータはミリ秒単位（最小 `1 ms`）であり、既定のシステム解像度では数ミリ秒オーダーの期限遅延が発生するうえ、Windows 10（2004 以降）ではプロセス単位の適用となり、Windows 11 以降ではウィンドウが最小化・非表示になると高解像度保証が解除される 。また Windows 10（1803 以降）の `CreateWaitableTimerExW`（`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`）を用いても、OS のスレッド待機だけで QNX（`10〜55 µs`）やハイパーバイザ（`1.8〜60 µs`）のマイクロ秒遅延を正確に再現することは難しい 。したがってアプローチ A では、OS のスリープを呼ばずにパケットの論理時刻を進める**仮想クロック加算モード（Simulated Clock）**と、実時間タイムアウト検証時のみ高分解能タイマと `QueryPerformanceCounter`（Linux では `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)` ）のビジースピンを組み合わせる**ハイブリッド実時間待機モード**を併用することで、Windows と Ubuntu の双方で µs 単位の再現性を確保できる。

**アプローチ B（軽量エミュレーション・仮想化）**は、Cuttlefish や QEMU / KVM 等を用いて実ソフトウェアスタックを PC 上で稼働させる半実機模擬方式である。AAOS については、AOSP 公式の仮想リファレンスデバイスである **Cuttlefish（`cvd create` / SDV 向け `sdv-cf`）** が Android 15 の VHAL gRPC、Android 16 の SOME/IP 接続、および Android 17 ベースの **AAOS SDV Core / IVI（`aosp_cf_x86_64_sdv_core`）** をサポートしており、`crosvm` 上で本物の Binder IPC・`CarService`・ART GC・`virtio-net`・`virtio-vsock` を実行できる 。また QNX についても、商用製品開発を除く学習・研究・非商用プロトタイピング目的に限れば、無償の **QNX Everywhere** ライセンスを通じて QNX SDP 8.0 および QNX Hypervisor（QEMU x86_64 イメージ等）を利用する道が開かれており 、オープンソースの QEMU 10.2 以降＋KVM でも `virtio-net`、`vhost-vsock`、`ivshmem-plain`、および汎用 `vhost-user` 経由の `virtio-can` を構成できる 。
しかしアプローチ B には、**Windows ホスト上での多重仮想化ジッタ**という重大な限界がある。Cuttlefish（`crosvm`）は Linux の KVM（`/dev/kvm`）を必須とするため Windows ネイティブでは動作せず 、Windows 11 上で WSL2 と QEMU を重ねて QNX 8.0 を実行した開発者ベンチマーク（`qnx-latency-lab` および `twdemo`）では、**「Windows 11・WSL2・QEMU の 3 層のスケジューラが重なることで、1 ms 周期のリアルタイム起床に 1〜3.6 ms のホスト由来テールジッタが混入する」**ことが実測報告されている 。そのためアプローチ B が性能評価環境として本来の精度を発揮するのは、将来の **ネイティブ Ubuntu（KVM 有効、望ましくは最大遅延を 10〜58 µs 以下に抑えられる `PREEMPT_RT` カーネル適用環境 ）** に移行した後となる。

**アプローチ C（ハイブリッド方式）**は、初版をアプローチ A で設計して Windows 上から即座にプロトコル比較と要因分離（アブレーション評価）を開始し、後続のネイティブ Ubuntu 環境でアプローチ B（Cuttlefish AAOS SDV ＋ QEMU/KVM VirtIO）を動かして `Perfetto`（`linux.ftrace`、`android.binder` ）や Linux `timerlat`（カーネル 5.17 以降標準統合 ）で実測トレースを採取し、アプローチ A のプロファイルパラメータを実測較正（キャリブレーション）する方式である。

---

### 2.2 模擬アプローチ4軸比較表

再現精度、構築コスト、Windows / Ubuntu 対応可否、およびプロファイリング比較のしやすさの 4 軸による比較を以下に示す。

| 評価軸 | アプローチ A：ソフトウェア統計・確率モデル注入 | アプローチ B：軽量エミュレーション・仮想化 (Cuttlefish / QEMU / KVM) | アプローチ C：ハイブリッド（初版 A ＋ 後続 Ubuntu 上の B で実測較正） |
| :--- | :--- | :--- | :--- |
| **再現精度** | **中〜高（モデル設計とパラメータ次第）**<br>乱数シード固定により同一条件での決定論的再現が可能で、仮想クロックにより µs 精度を扱える。ただし未モデル化のカーネルロック競合やキャッシュ干渉などの創発的挙動は単独では検出できない。 | **低〜中（Windows WSL2） / 高（Ubuntu KVM）**<br>AAOS の実 Binder・ART GC・`vsomeip` や Linux `vhost-vsock` の実コードパスを実行可能 。ただし **Windows (WSL2+QEMU) では 1–3.6 ms のホスト重畳ジッタが混入**し RT 領域の精度が崩れる 。x86 PC と実機車載 ARM SoC のバス競合差も残る。 | **高（実測根拠と決定論的再現性を両立）**<br>ネイティブ Ubuntu KVM 上の Cuttlefish / VirtIO 実測トレースから Binder・GC・VirtIO の経験分布（CDF）を抽出してモデルへ反映するため、実スタック由来の妥当性とノイズのない比較再現性を両立できる。 |
| **構築コスト** | **低（数日〜1 週間程度）**<br>標準 C++20 のみで完結し、巨大なゲスト OS イメージやハイパーバイザ設定が不要。JSON/YAML 設定の追加のみで新規基盤プロファイルを定義可能。 | **高（数週間〜1 ヶ月以上）**<br>AAOS SDV / Cuttlefish のビルドまたは CI アーティファクト導入、QEMU 10.2+ と `vhost-user` CAN 連携、ホストコア隔離や `PREEMPT_RT` 導入などの環境構築負荷が高い 。商用利用時は QNX ライセンス制約もある 。 | **段階的（初期：低 → 後期：中）**<br>初版はアプローチ A と同等の低コストで早期にプロトコル評価を立ち上げ、Ubuntu 移行後に優先度の高い構成（例：Cuttlefish AAOS と KVM `virtio-net`/`vsock`）から順次キャリブレーション環境を追加できる。 |
| **Windows / Ubuntu 対応可否** | **Windows：◎ / Ubuntu：◎**<br>単一の C/C++ コードベースで完全クロスプラットフォーム動作。Windows のタイマ分解能制約も仮想クロック方式で回避可能 。 | **Windows：△〜× / Ubuntu：◎**<br>Cuttlefish（`crosvm`）は Linux KVM 前提のため Ubuntu ネイティブが必須 。Windows 上では機能結合テスト向きであり、マイクロ秒〜数ミリ秒の精密遅延評価には不向き 。 | **Windows：◎（評価実行） / Ubuntu：◎（評価＋実測較正）**<br>日常の開発・プロトコル比較・CI 回帰テストは Windows / Ubuntu 双方で軽量実行し、VM を伴う実測キャリブレーションのみを Ubuntu ネイティブ機で実行する分担が可能。 |
| **プロファイリング比較のしやすさ** | **非常に高い（◎）**<br>同一トラフィック・同一シードのまま「プロトコル単体」「QNX 相当」「Hypervisor + AAOS 相当」を短時間で一括スイープ比較でき、「GC スパイクのみ無効化」等の要因分離が容易。 | **難〜中（△）**<br>ゲスト OS・VMM・ホストカーネルを跨ぐ TSC 時刻同期と分散トレース（`Perfetto` + ホスト `ftrace`）の突合が必要 。バックグラウンド処理による実行ごとのばらつきが大きく、微小なプロトコル差の検出に多数回試行を要する。 | **非常に高い（◎）**<br>アプローチ A による高速・厳密な要因分離スイープと、アプローチ B による「プロファイルパラメータの実測裏付け」が補完し合い、設計判断の信頼性を高められる。 |

以上の比較から、初期環境が Windows であり将来 Ubuntu へ展開する前提においては、**アプローチ C の第 1 段階（アプローチ A ベース）から着手する構成が最もリスクが低い**。その際、将来 Ubuntu 上で Cuttlefish や QEMU ゲストに対して実際にパケットを送受信するベンチマークハーネス（アプローチ B）としても同じ C/C++ 評価コアを再利用できるよう、次章の抽象化インターフェースを初版から組み込んでおくことが重要となる。

---

## 3. アーキテクチャ設計への示唆（C/C++ 初版に組み込むべき拡張ポイント）

初版の C/C++ プロトコル評価環境を設計する際、プロトコル処理層（SOME/IP や CAN FD 等のフレーミング・シリアライズ・RPC ステートマシン）とソケット送受信層を直接結合してしまうと、後から VHAL のサンプリング間引きやハイパーバイザの vCPU タイムスライス停滞を模擬しようとした際にパイプライン全体の書き直しが発生する。これを防ぎ、アプローチ A からアプローチ C へ滑らかに拡張するための設計要諦は、以下のエンドツーエンド構造を初版から分離しておくことにある。

具体的には、通信データパスを「**送信側プロトコルエンジン** → `[T0]` → **抽象トランスポート層（`ITransportEndpoint`）** → `[T1]` → **フック1：ドライバ・IST・VirtIO 通知層** → `[T2]` → **フック2：HAL レート制限・VUR フィルタ・バッチ集約層** → `[T3]` → **フック3：IPC シリアライズ・分割・メモリコピー層** → `[T4]` → **フック4：OS スケジューラ起床・ロック競合・GC スパイク層** → `[T5]` → **受信アプリコールバック**」という直列パイプラインとして構成する。そしてこのパイプラインに対し、外部から**クロック戦略（`IClockStrategy`）**と **`Platform Profile` 設定（JSON / YAML）**を依存性注入（DI）し、将来の Ubuntu キャリブレーション環境（Cuttlefish / QEMU-KVM ＋ `Perfetto` / `timerlat`）で採取した実測分布データを `Platform Profile` 設定へフィードバックしてパラメータを較正する閉ループ構造を採る 。

### 3.1 4段階パイプラインフックと抽象化インターフェース設計

車載プラットフォームの性能影響は単なる「1 パケットごとの遅延加算」にとどまらない。VHAL の `SENSOR_RATE` スロットリング（1〜100 Hz）や VUR（値不変時の通知抑制）は**「1 パケット入力 → 0 パケット出力（間引き破棄）」**の変換であり 、VHAL の `onPropertyEvent(VehiclePropValues)` バッチ配信や QNX `io-sock` の `iflib` `rx_budget`（既定 16 パケット）は**「N パケット入力 → 1 バッチ一括放出」**の変換であり 、Linux `RPMsg` の 496 バイト制限は**「1 メッセージ → M チャンク分割＋M 回割り込み」**の変換である 。そのため、模擬フックの抽象インターフェースは単一スカラー値を返す関数ではなく、入出力パケット数を増減・保留できる**ストリーム変換ステージ（`IPlatformImpairmentStage`）**として定義する必要がある。

また、トランスポート層（`ITransportEndpoint`）には QNX `MsgSendv` や VirtIO `virtqueue` と親和性の高い Scatter-Gather IOV（`std::span` の配列）インターフェースを採用しておくことで、初版のインメモリ評価や UDP/TCP 通信だけでなく、将来 Ubuntu 上での Linux `SocketCAN`（`virtio-can` 対応）や `AF_VSOCK`（`virtio-vsock` 対応）バックエンドへ評価器自体の余分なメモリコピーなしに差し替えることができる 。初版に用意すべき C++20 抽象ヘッダ構成の骨格を以下に示す。

```cpp
#pragma once
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace ivn_eval {

// 6境界タイムスタンプとメッセージ属性を保持する軽量トレース構造体（動的メモリ確保なし）
struct TraceTimestamps {
    uint64_t msg_seq_id{0};
    uint32_t property_or_service_id{0};
    uint32_t payload_bytes{0};
    bool     is_value_changed{true}; // VHAL Variable Update Rate (VUR) フィルタ判定用

    // 実時間 (Wall-clock monotonic ns) または仮想進行時刻を記録する6境界
    uint64_t t0_proto_tx_ns{0};      // 送信側プロトコル層でのフレーム生成完了
    uint64_t t1_bus_rx_ns{0};        // NIC / CAN / 仮想トランスポート着信
    uint64_t t2_hal_ingress_ns{0};   // VirtIO Exit / IST / io-sock ドライバ処理完了
    uint64_t t3_ipc_ready_ns{0};     // VHAL レート制限通過・バッチ集約解除（IPC送信直前）
    uint64_t t4_ipc_delivered_ns{0}; // Binder / MsgSend / RPMsg / vsock コピー完了
    uint64_t t5_app_callback_ns{0};  // スケジューラ起床・ART GC停止通過後のアプリ到達

    uint64_t sim_accumulated_delay_ns{0}; // ホストOSタイマ誤差を受けない純粋模擬遅延累積値
};

struct EnvelopePacket {
    TraceTimestamps          trace;
    std::span<const uint8_t> payload; // 事前確保Arenaバッファ参照により評価器のコピーを排除
};

enum class ClockMode {
    kVirtualAttributionOnly, // スレッド停止せず論理時刻のみ進行（Windows高速比較・µs精度用）
    kRealTimeHybridSpin      // 高分解能タイマ + QPC/TSCスピン待機で実時間遅延（RPCタイムアウト検証用）
};

// クロック・待機戦略インターフェース（Windows QPC+WaitableTimer / Linux clock_nanosleep 切替）
class IClockStrategy {
public:
    virtual ~IClockStrategy() = default;
    virtual uint64_t NowMonotonicNs() const noexcept = 0;
    virtual void AdvanceOrWaitNs(uint64_t delay_ns, TraceTimestamps& trace) = 0;
};

// プラットフォーム性能影響ステージ（Passthrough / AAOS / QNX / Hypervisor を直列合成可能）
class IPlatformImpairmentStage {
public:
    virtual ~IPlatformImpairmentStage() = default;
    virtual std::string_view Name() const noexcept = 0;

    // 1パケット入力に対し、0個（間引き/保留）、1個、またはN個（バッチ放出）をout_readyへ追加
    virtual void ProcessIngress(EnvelopePacket&& pkt,
                                uint64_t now_ns,
                                std::vector<EnvelopePacket>& out_ready) = 0;

    // 周期ティック駆動で保留中のバッチキューを放出するフック
    virtual void FlushDueBatches(uint64_t now_ns,
                                 std::vector<EnvelopePacket>& out_ready) = 0;
};

// トランスポート抽象化（InMemoryRing / UdpTcp / LinuxSocketCan / AfVsock 差し替え用）
class ITransportEndpoint {
public:
    virtual ~ITransportEndpoint() = default;
    virtual bool SendIoVec(std::span<const std::span<const uint8_t>> iov,
                           TraceTimestamps& trace) = 0;
};

} // namespace ivn_eval
```

このステージ抽象化により、「Type-1 ハイパーバイザ上のゲスト AAOS が `virtio-vsock` 経由でホスト QNX 側のゲートウェイから信号を受け取る」といった複合アーキテクチャであっても、`HypervisorVirtioStage` の後段に `AaosVhalCarServiceStage` をパイプライン連結するだけでコード改修なしに模擬・比較できるようになる 。

---

### 3.2 6境界タイムスタンプ計測と「仮想時間・実時間」デュアルクロック設計

将来の Ubuntu キャリブレーション環境において `Perfetto`（`ftrace` / `binder`）や QNX `tracelogger` の実測スライスと評価環境の計測値を直接対応付けるため、前掲の `T0`〜`T5` の **6 つのタイムスタンプ境界（5 区間）**を初版のログフォーマットとして固定しておくことが有効である 。各区間と実機トレースイベントの対応関係を以下の表に整理する。

| 計測区間 | 区間の意味 | AAOS / SDV 実測時の対応トレース点 | QNX / Hypervisor 実測時の対応トレース点 |
| :--- | :--- | :--- | :--- |
| **`T1 - T0`** | バス転送・プロトコル処理遅延 | SocketCAN / Ethernet ドライバ受信完了 | 物理 NIC / CAN 割り込み発生 |
| **`T2 - T1`** | 仮想化トラップ・割り込み・下部スタック遅延 | `virtio-net` / `virtio-vsock` 通知〜VHAL / `ISomeIpStack` 着信 | ハイパーバイザ Guest Exit〜Entry (`tracelogger`) / QNX IST 起床〜`io-sock` `iflib` 処理 |
| **`T3 - T2`** | HAL レート制御・バッチ滞留時間 | VHAL `SENSOR_RATE` (1–100 Hz) 周期待ち・VUR 抑制 | `io-sock` バッチ待機 / リソースマネージャスレッドプール空き待ち |
| **`T4 - T3`** | IPC シリアライズ・メモリコピー遅延 | AIDL `Parcel` 化＋Binder トランザクション（または `> 4 KB` `sharedMemoryFd` マップ）× ホップ数 | `MsgSend` アドレス空間直接コピー / Linux `RPMsg` `496B` 分割コピー / `ivshmem` 通知 |
| **`T5 - T4`** | スケジューラ起床待ち・GC・Cold Start 遅延 | `sched_wakeup`→`sched_switch` 間の `runnable` 時間＋Binder ロック競合＋ART GC STW / 並行 GC 競合 | QNX 優先度プリエンプション待ち / ハイパーバイザ vCPU スケジューリング待ち（4 ms スライス等） |

また `IClockStrategy` の実装では、Windows でのマイクロ秒精度確保と実時間プロトコル動作検証を両立するため、2 つのクロックモードを切り替える設計とする。デフォルトの比較評価用である **`kVirtualAttributionOnly` モード**では、スレッドを一切スリープさせず、算出した各ステージ遅延 `Δt` を論理時刻に加算するとともに、単一ワーカー／スレッドキューでの先行パケット完了時刻 `T_prev_done` を考慮した待ち行列更新（`T_out = max(T_arrival + Δt, T_prev_done + Δt_service)`）を行う。これにより、200 Hz〜1 kHz の高頻度送信中に 2 ms の GC 一時停止や 4 ms の vCPU プリエンプションが発生した際、後続パケットがキュー内で玉突き滞留（Head-of-Line ブロッキング）を起こして遅延が連鎖増幅する挙動まで、Windows 上で高速かつ正確に算出できる。一方、SOME/IP RPC のタイムアウト再送やハートビート監視（`SafeStop` 等 ）のような実時間閉ループ挙動を検証する **`kRealTimeHybridSpin` モード**では、数ミリ秒以上の粗い待機のみ OS の高分解能タイマ（Windows: `CreateWaitableTimerExW` の `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` 、Linux: `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)` ）に委ね、残余の端数マイクロ秒をモノトニックカウンタ（Windows QPC / Linux `CLOCK_MONOTONIC_RAW`）のポーリング（`_mm_pause()` 併用）で消化する。

---

### 3.3 状態を持つ統計モデルと Platform Profile パラメータ定義

各パケットに対して毎回独立同分布（i.i.d.）のガウス乱数を加えるだけのモデルでは、車載実行基盤の実態と乖離する。第 1 章の根拠データが示す通り、実システムの遅延分布は非負で右裾の長い非対称分布であるうえ、**並行 GC のマーキングフェーズ（数十 ms にわたり CPU 競合が持続して遅延が数倍〜10 倍に膨らむ状態 ）やハイパーバイザの vCPU タイムスライス奪取（最大数百 µs〜4 ms の停止窓 ）は時間軸上の自己相関（バースト状態）を持つ**ためである。

したがって、初版の `PlatformProfile` 設定スキーマ（JSON / YAML）には、ペイロード長 `B`（バイト）と IPC ホップ数 `H` に依存する決定論的コスト項に加え、**2 状態マルコフ遷移（通常状態 Normal ↔ 競合悪化状態 Contended）**および**周期的／確率的ブロッキング窓（STW Pause / vCPU Preemption Window）**を組み込んでおくことが推奨される。1 メッセージあたりの遅延合成構造は以下の式で定式化できる。

$$\Delta T(t, B) = \Delta T_{\text{rate\_batch}}(t) + H \cdot \left( c_{\text{ipc\_base}} + \left\lceil \frac{B}{B_{\text{chunk}}} \right\rceil c_{\text{chunk}} + \frac{B}{\text{BW}_{\text{copy}}(B)} \right) + J_{\text{sched}}(S_t) + I_{\text{pause}}(t)$$

ここで `B_chunk` は Linux `RPMsg` の 496 B ペイロード分割単位 、`BW_copy(B)` は AAOS Binder の 4 KB 共有メモリ切替閾値（`LargeParcelable` ）を含むコピー帯域関数、`S_t` は時刻 `t` におけるランタイム競合状態（Normal または Contended）、`I_pause(t)` は現在進行中の STW GC ポーズや vCPU プリエンプション窓の残余停止時間である。このモデルに対応するプロファイル定義パラメータと、第 1 章の公開データに基づく初期設定目安を以下にまとめる。

| パラメータ分類 | プロファイル定義キー名 | 役割・模擬対象メカニズム | 初期プリセット目安（公開データに基づく設定例） |
| :--- | :--- | :--- | :--- |
| **1. ドライバ・仮想化入力 (`T1→T2`)** | `ingress_base_us`<br>`rx_batch_budget_pkts`<br>`rx_batch_timeout_us` | 割り込み (IST) / VM Exit / VirtIO 通知のベース遅延と NAPI / `iflib` 受信バッチ上限 | **QNX 8.0**: `10–20 µs`, batch `16` (`iflib` 既定) <br>**HV VirtIO-net**: `15–30 µs` (片道相当) <br>**HV SR-IOV**: `0.9 µs` (片道相当, RTT `< 1.8 µs`) |
| **2. HAL レート制御・集約 (`T2→T3`)** | `min_interval_us`<br>`enable_vur_filter`<br>`event_batch_window_us` | VHAL `SENSOR_RATE` による連続信号の間引き周期、値不変時の破棄（VUR）、バッチ配信窓 | **AAOS VHAL**: `10,000 µs` (`FASTEST` 100 Hz)〜`1,000,000 µs` (`NORMAL` 1 Hz), `vur: true/false` <br>**QNX / Raw SOME/IP**: `0 µs`（間引きなし） |
| **3. IPC 分割・コピー (`T3→T4`)** | `ipc_hops`<br>`ipc_base_per_hop_us`<br>`copy_gbps`<br>`shm_threshold_bytes`<br>`shm_setup_overhead_us`<br>`max_chunk_payload_bytes` | プロセス／VM 横断回数、1 ホップ固定遅延、コピー帯域、共有メモリ FD 切替閾値、固定長パケット分割サイズ | **AAOS VHAL→App**: `hops: 2`, `base: 25–50 µs`, `shm_threshold: 4096` (`LargeParcelable`) <br>**QNX `MsgSend` (RT)**: `hops: 1`, `base: 1.5–6 µs` (片道相当) <br>**QNX `io-sock` 統合 SOME/IP**: `T1→T5` 合計 `55 µs` <br>**Linux RPMsg**: `base: 50 µs`, `max_chunk: 496` |
| **4. 定常スケジューラゆらぎ (`T4→T5`)** | `jitter_dist_type`<br>`jitter_median_us`<br>`jitter_sigma`<br>`empirical_cdf_points` | 定常起床ゆらぎ（シフト付き対数正規分布 `ShiftedLogNormal` または実測分位点配列 `EmpiricalCDF`） | **QNX (RT FIFO)**: median `2–4 µs`（飽和負荷 p99 `~31 µs`）<br>**HV VirtIO**: median `10–25 µs`（BiRtIO 平均ジッタ `244 µs`）<br>**AAOS (非 RT)**: 数百 µs〜数 ms（Warm 到達 `~15 ms`） |
| **5. バースト競合・停止スパイク (`T4→T5`)** | `stw_pause_interval_ms`<br>`stw_pause_duration_ms`<br>`contended_window_prob`<br>`contended_window_dur_ms`<br>`contended_latency_mult`<br>`cold_start_penalty_ms` | ART GC の STW 一時停止窓、並行 GC マーキングや Binder ロック競合・vCPU プリエンプションの持続窓、`lmkd` Cold Start 遅延 | **AAOS**: ART STW `1.2–2.1 ms` 、並行 GC 競合窓（約 `50–87 ms`）中の遅延倍率上昇 、Binder ロック競合 `> 8 ms` 、Cold Start `200–800 ms` <br>**HV vCPU Preempt**: 非ピンニング時 `0.165–4.0 ms` 停止窓 <br>**QNX (RT FIFO)**: スパイク無効（非 RT 設定検証時のみ `5–9 ms` 滞留注入 ） |

とりわけ実用上の効果が高い拡張ポイントは、`jitter_dist_type` として解析的な確率分布だけでなく **`EmpiricalCDF`（パーセンタイル分位点配列：`[p0, p10, ..., p95, p99, p99.9, p100]` の線形補間サンプリング）** を初版から実装しておくことである。これにより、将来 Ubuntu 環境で Cuttlefish（AAOS SDV）の `Perfetto` 標準ライブラリ（`android.binder` モジュール ）や Linux `timerlat` から実測パーセンタイル値を出力した際、数式モデルの再設計を伴わずに JSON 設定ファイルを差し替えるだけでアプローチ C の実測キャリブレーションが完結する。

---

## 4. 公開ベンチマーク・学術論文・公式ドキュメント出典一覧

本レポートの分析および定量目安の根拠とした公式ドキュメント、標準仕様書、査読付き学術論文、カーネルパッチ計測、および技術検証記事の出典 URL を領域別に明記する。

| 領域・種別 | 資料・論文タイトルおよび参照内容 | 出典 URL |
| :--- | :--- | :--- |
| **AAOS / VHAL / SDV 公式 (AOSP)** | AAOS SDV SOME/IP Integration (`VSIDL`, `ISomeIpStack`, COVESA `vsomeip` 統合) | `https://source.android.com/docs/automotive/sdv/some-ip-integration` |
| **AAOS / VHAL / SDV 公式 (AOSP)** | AAOS SDV Gateway on IVI (`ISdvGateway` AIDL / C SDK, VHAL Proxy, VSIDL マッピング) | `https://source.android.com/docs/automotive/sdv/sdv-gateway-on-ivi` |
| **AAOS / VHAL / SDV 公式 (AOSP)** | AAOS SDV SOME/IP Stack / Type Definition / Mapping (`ISomeIpStack.aidl`, `SomeIpStruct`) | `https://source.android.com/docs/automotive/sdv/some-ip-integration/some-ip-stack?hl=ja` <br>`https://source.android.com/docs/automotive/sdv/some-ip-integration/someip-type-definition?hl=ja` <br>`https://source.android.com/docs/automotive/sdv/some-ip-integration/some-ip-mapping?hl=ja` |
| **AAOS / VHAL / SDV 公式 (AOSP)** | Build AAOS SDV & Test Using Cuttlefish (`cvd create`, `sdv-cf`, Android 17 / `crosvm` KVM 要件) | `https://source.android.com/docs/automotive/sdv/getting-started/build` <br>`https://source.android.com/docs/devices/cuttlefish/get-started` |
| **AAOS / VHAL / SDV 公式 (AOSP)** | AIDL VHAL Interface (`IVehicle`, バッチ送受信, `LargeParcelable` 4 KB 共有メモリ閾値) | `https://source.android.com/docs/automotive/vhal/vhal-interface` |
| **AAOS / VHAL / SDV 公式 (AOSP)** | VHAL Property Configuration (`minSampleRate`, `maxSampleRate`, Variable Update Rate) | `https://source.android.com/docs/automotive/vhal/property-configuration` |
| **AAOS / VHAL / SDV 公式 (AOSP)** | AAOS Virtualization Architecture & `trout` Reference Platform (`GRPC-vsock`, VirtIO) | `https://source.android.com/docs/automotive/virtualization/architecture?hl=ja` <br>`https://source.android.com/docs/automotive/virtualization/reference_platform` |
| **AAOS / VHAL / SDV 公式 (AOSP)** | `CarPropertyManager` / `Subscription` API (`SENSOR_RATE_*` 1 / 5 / 10 / 100 Hz 定義) | `https://android.googlesource.com/platform/packages/services/Car/+/master/car-lib/src/android/car/hardware/property/CarPropertyManager.java` <br>`https://developer.android.com/reference/android/car/hardware/property/Subscription` |
| **Android 性能・GC 公式 (AOSP)** | Debugging ART Garbage Collection (`1.830 ms` STW ポーズ計測例・CC / CMS 動作) | `https://source.android.com/docs/core/runtime/gc-debug` |
| **Android 性能・GC 公式 (AOSP)** | System Memory Budgets (ART CMC GC) / Jank & Jitter (`500 µs` RT runnable, `10+ ms` I/O) / `binderThroughputTest` | `https://source.android.com/docs/core/perf/system-memory-budgets` <br>`https://source.android.com/docs/core/tests/debug/jank_jitter` <br>`https://android.googlesource.com/platform/frameworks/native/+/master/libs/binder/tests/binderThroughputTest.cpp` |
| **Android / AAOS 学術論文・検証** | Linux Plumbers Conference 2026: Kernel Lock Contention (`binderThroughputTest` SM8850 & `> 8 ms` Binder ロック競合) | `https://lpc.events/event/20/contributions/2565/attachments/1990/4576/LPC2026_Kernel_Lock_Contention.pdf` |
| **Android / AAOS 学術論文・検証** | USENIX OSDI 2026: `MUSched` (Binder IPC / `cgroup` 境界での優先度継承欠如と優先度逆転) | `https://www.liborui.cn/publication/35-osdi26-musched/35-OSDI26-MUSched.pdf` |
| **Android / AAOS 学術論文・検証** | USENIX OSDI 2026: 並行 GC マーキング時の CPU 帯域競合と p99 テールレイテンシ (`SPECjbb2015`) | `https://ipads.sjtu.edu.cn/zh/publications/osdi26-lyu.pdf` |
| **Android / AAOS 学術論文・検証** | USENIX Security 2025: `Harness` (AAOS VHAL〜Binder〜CarService 車両制御パス解析) | `https://www.usenix.org/system/files/usenixsecurity25-gong-haochen.pdf` |
| **Android / AAOS 学術論文・検証** | IEEE MSST 2016: `xLog` (Android Binder IPC 100B 往復 `約 100 µs` マイクロベンチマーク) | `https://msstconference.org/MSST-history/2016/Papers/FastTransactionLogging.pdf` |
| **Android / AAOS 技術検証記事** | AAOS RVC 実行タイムライン解析 (`T+15 ms` コールバック、Warm `150 ms` / Cold `800+ ms`)、Android 17 世代別 CMC、Siemens AAOS SDV 仮想検証 | `https://proandroiddev.com/the-camera-that-launched-too-late-51717ac85c0d` <br>`https://medium.com/@santimattius/android-17-art-and-generational-gc-whats-changing-and-how-to-measure-the-impact-on-your-app-a99c4b37dd4a` <br>`https://blog.gceasy.io/understanding-android-gc-logs/` <br>`https://blogs.sw.siemens.com/hardware-assisted-verification/2026/12/18/develop-ahead-integrate-earlier-running-googles-aaos-sdv-on-innexis-ana/` <br>`https://www.remotivelabs.com/applications/android-automotive` |
| **AUTOSAR / SOME/IP 仕様・論文** | AUTOSAR SOME/IP Protocol Specification (R24-11) & SOME/IP Transport Protocol (R26-11) | `https://www.autosar.org/fileadmin/standards/R24-11/FO/AUTOSAR_FO_PRS_SOMEIPProtocol.pdf` <br>`https://www.autosar.org/fileadmin/standards/R26-11/CP/AUTOSAR_CP_SWS_SOMEIPTransportProtocol.pdf` |
| **AUTOSAR / SOME/IP 仕様・論文** | IEEE 2025 (`arXiv:2505.02734`): `FastDDS`, `Zenoh`, `vsomeip` 通信・カーネル遅延比較 & IEEE VNC 2023 (`arXiv:2303.15128`): SOME/IP-SD 探索遅延 | `https://arxiv.org/pdf/2505.02734` <br>`https://arxiv.org/pdf/2303.15128` |
| **QNX 公式ドキュメント・白書** | QNX SDP 7.1 / 8.0 製品仕様 (`< 50 µs` ISR vs `10–20 µs` IST) & QNX Everywhere 非商用プログラム | `https://qnx.software/en/software/products-and-solutions/qnx-software-development-platform` <br>`https://qnx.software/en/developers/get-started/qnx-everywhere` |
| **QNX 公式ドキュメント・白書** | QNX OS 8.0 System Architecture: Synchronous Messaging (`MsgSend` / 優先度継承) & Message Copying / Multipart IOV | `https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.sys_arch/topic/ipc_Sync_messaging.html` <br>`https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.sys_arch/topic/ipc_Message_copying.html` |
| **QNX 公式ドキュメント・白書** | QNX `io-sock` Architecture (FreeBSD ベース), Threading (優先度 21 / 上限 700・1000), Throughput Tuning (`iflib` `rx_budget`), `io-pkt` 移行ガイド | `https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.io_sock/topic/overview_Architecture_iosock.html` <br>`https://www.qnx.com/developers/docs/7.1/com.qnx.doc.neutrino.io_sock/topic/overview_Threading.html` <br>`https://qnx.com/developers/docs/7.1/com.qnx.doc.neutrino.io_sock/topic/networking_thread_pools.html` <br>`https://qnx.com/developers/docs/7.1/com.qnx.doc.neutrino.io_sock/topic/nw_improve_throughput.html` <br>`https://www.qnx.com/developers/docs/8.0/com.qnx.doc.qnxsdp.migration/topic/migrate_app.html` <br>`https://www.qnx.com/developers/docs/7.1/com.qnx.doc.core_networking/topic/overview_Architecture.html` |
| **QNX 学術論文・開発者実測** | QNX & Vector 論文 (2026): QNX 8.0.3 `io-sock` 統合型 SOME/IP ミドルウェア性能 (**55 µs** 到達遅延) | `https://hal.science/hal-05513964/document` |
| **QNX 学術論文・開発者実測** | QNX 8.0 開発者マイクロベンチマーク (`AegisRT`, `qnx-latency-lab` 飽和負荷 `11.8 µs` vs `4,989 µs`, `starpulse-qnx` `1.81 µs`, `qnx-safetygate`, `twdemo` WSL2 ジッタ) | `https://devpost.com/software/aegisrt-real-time-ai-safety-supervisor-on-qnx-8-0` <br>`https://devpost.com/software/qnx-latency-lab` <br>`https://github.com/whatsgooglyKP/starpulse-qnx` <br>`https://devpost.com/software/qnx-safetygate-o4vbfk` <br>`https://dev.to/quietstacklab/qnx-80-codelab-building-a-deterministic-deadline-watchdog-jitter-observatory-with-native-lfp` <br>`https://forums.openqnx.com/t/topic/38332` |
| **ハイパーバイザ・VirtIO・OpenAMP** | QNX Hypervisor 8.0 Benchmarking Whitepaper (`4 ms` スライス、コアピンニング、直接 VirtIO TCP **18.9 Gbps**) | `https://qnx.software/content/dam/qnx-xwalk/pdf/white-papers/hypervisor/qnx-hypervisor-benchmarking-whitepaper.pdf` |
| **ハイパーバイザ・VirtIO・OpenAMP** | OASIS VirtIO v1.4 Specification (`virtqueue` & `virtio-can`)、Linux `virtio-can` ドライバ (LWN)、QEMU `vhost-user` CAN 構成 | `https://docs.oasis-open.org/virtio/virtio/v1.4/cs01/virtio-v1.4-cs01.html` <br>`https://docs.oasis-open.org/virtio/virtio/v1.4/cs01/tex/device-types/can/` <br>`https://lwn.net/Articles/934187/` <br>`https://www.techveda.live/2026/11/18/virtio-can-linux-guest/` |
| **ハイパーバイザ・VirtIO・OpenAMP** | Renesas R-Car H3 Hypervisor Benchmark (`GearV` vs `KVM` Hypercall / MMIO Trap / vGIC `cyclictest` / GPU IVC) | `https://arxiv.org/pdf/2106.04514` |
| **ハイパーバイザ・VirtIO・OpenAMP** | Jailhouse 割り込み遅延論文 (`+810 ns` 平均)、Bao Hypervisor (`+430 ns` vGIC)、RTNS 2025 ACRN Time-Triggered `VirtIO-net` (`165 µs` vCPU 切替) & `BiRtIO` (`243.96 µs` ジッタ) | `https://www.researchgate.net/publication/317040563_Look_Mum_no_VM_Exits_Almost` <br>`https://www.researchgate.net/publication/399894014_Implementation_and_Evaluation_of_MemGuard_in_the_Bao_Hypervisor` <br>`https://arxiv.org/pdf/2610.17899` <br>`https://www.researchgate.net/publication/386600221_BiRtIO_VirtIO_for_Real-Time_Network_Interface_Sharing_on_the_Bao_Hypervisor` |
| **ハイパーバイザ・VirtIO・OpenAMP** | Xen 共有メモリリング IDC 論文 (**48 µs** RTT)、Linux `vhost-vsock` パッチベンチマーク (LWN 2026)、`ivshmem` マップ計測、KVM VirtIO vs SR-IOV 比較記事 | `https://publikationen.bibliothek.kit.edu/1000167934/189666871` <br>`https://lwn.net/Articles/1099769/` <br>`https://www.computer.org/csdl/journal/td/2013/07/ttd2013071267/13rRUyuNsFc` <br>`https://cpanelfree.com/blog/linux-sr-iov-virtual-function-networking-configuration-on-kvm-hypervisors/` <br>`https://blaxel.ai/blog/gvisor-vs-firecracker-agent-sandboxing` |
| **ハイパーバイザ・VirtIO・OpenAMP** | OpenAMP `RPMsg` プロトコル公式仕様 (16B ヘッダ + `vring`)、TI AM62x Linux `RPMsg` 技術解説 (`~100 µs`, 496B 分割)、STM32MP1 IPC 計測ブログ | `https://openamp.readthedocs.io/en/latest/protocol_details/rpmsg_protocol.html` <br>`https://dev.ti.com/tirex/explore/node?node=A__AJdRUfDgDw8icFPtX3x7ZA__AM62-ACADEMY__uiYMDcq__LATEST` <br>`https://www.stupid-projects.com/posts/benchmarking-the-stm32mp1-ipc-between-the-mcu-and-cpu-part-2/` |
| **ホスト OS タイマ・トレース基盤** | Windows タイマ API 公式 (`CreateWaitableTimerExW`, `timeBeginPeriod`)、Real-Time Linux `clock_nanosleep` & `timerlat` (IEEE TC 2025)、`Perfetto` トレース | `https://learn.microsoft.com/ja-jp/windows/win32/api/synchapi/nf-synchapi-createwaitabletimerexw` <br>`https://learn.microsoft.com/ja-jp/windows/win32/api/timeapi/nf-timeapi-timebeginperiod` <br>`https://realtime-linux.org/a-checklist-for-real-time-applications-in-linux/` <br>`https://www.computer.org/csdl/journal/tc/2025/08/10985804/26trjUs1VFS` <br>`https://perfetto.dev/docs/getting-started/android-trace-analysis` |
