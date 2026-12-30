# 車載ネットワークプロトコル単体検証・性能計測・E2E実験基盤のC/C++（Windows Clang初版・将来Ubuntu対応）技術調査レポート

Windows PC 1台（ネイティブC/C++、主コンパイラ: Clang、ビルド: CMake + Ninja）で車載ネットワークプロトコル群の単体検証・性能プロファイリング・E2E組み合わせ実験を行い、後続でUbuntu / WSL2へフォーク拡張するための最もトラブルが少なく現実的な構成は、**ツールチェーンに`clang-cl`（MSVC ABI互換）＋Visual Studio Build Tools＋vcpkg（標準`x64-windows`トリプレットによる外部依存ビルド分離）を採用し、OS依存の強い下位通信層（仮想CANバスおよびネットワーク障害注入）を自前の軽量Transport抽象化層（またはVector SIL Kit）で統一するアーキテクチャ**である 。これに対し、MSYS2 `CLANG64`（`libc++` / `x86_64-pc-windows-gnullvm`）は、COVESA `vsomeip`の`CMakeLists.txt`におけるMinGW分岐欠落、`gRPC`のMinGWビルド・実行時不具合、`zenoh-c`公式プリビルドバイナリとのABI不一致といった複数の統合障壁を招くため推奨されない 。

2026年時点の主要車載プロトコル10領域・18種のOSS実装を調査した結果、Windowsネイティブでの動作が公式CI・リリース資産・公式手順で確認されているグループ（Vector `SIL Kit`、COVESA `vsomeip`、Eclipse `Cyclone DDS` v11系、eProsima `Fast DDS`、Eclipse `zenoh-c` / `zenoh-cpp`、Vector `XCPlite`、Eclipse `Paho MQTT`、`gRPC C++`、Microsoft `msquic`、`ngtcp2` + `nghttp3`）と、OS非依存の純C/C++実装のため理論上Windowsでもそのまま動作する未検証グループ（OpenCyphal `libcanard`、UDS/ISO-TPの`iso14229` + `isotp-c`、AVTPのCOVESA `Open1722`、SecOCの`open-secoc-lab`）に大別される 。一方、DoIP（サーバー/クライアント両対応の決定版C/C++ OSSが不在）、ASAM SOVD（本家Eclipse `OpenSOVD`がRustへ完全移行しC++バインディングは停滞、C++17製の`sovd-toolkit`はLinux CIのみ）、Eclipse uProtocol（`up-cpp`がLinux/QNX + Conan 2前提）の3領域は、既存OSSへの全面依存を避け、**標準仕様に基づく薄いフレーミング層・アダプタ層を自前リファレンス実装として補完するハイブリッド構成**が実務上の最適解となる 。

また、Windows 11環境でのマイクロ秒精度プロファイリングでは、`std::chrono::steady_clock`（内部で`QueryPerformanceCounter`を呼び出し、10 MHz Invariant TSC環境で0.1 µs分解能・カーネル遷移なし）による「時刻観測精度」と、OSスケジューラの「待機起床粒度（デフォルト10〜16 ms）」の間に4桁の乖離が存在する 。特にWindows 11ではウィンドウ遮蔽時のタイマースロットリングや`PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION`により`timeBeginPeriod(1)`の要求が無視される仕様変更が入っているため、`SetProcessInformation`によるスロットリング明示解除とヘッドレス計測プロセスの分離、Lock-Freeリングバッファ＋`HdrHistogram_c`＋Perfetto C SDK / Tracyを用いたTypeScript UIへの非干渉テレメトリ配信を最初から設計に組み込む必要がある 。

---

## 1. 各車載プロトコルのC/C++製OSS実装の比較（2026年時点）

対象10領域における候補OSSを精査すると、Windows対応状況は **【Windows動作確認済】**（公式CI、公式Windowsビルド手順、または公式Windowsバイナリ配布により動作が確認されている実装）、**【理論上動作（Windows未検証）】**（OS API非依存の標準C/C++実装または抽象化層を持つが、公式CIやドキュメントでWindowsネイティブ検証が確認できない実装）、**【非対応／制限大】**（POSIX専用設計、または主要実装がRust等の他言語へ移行している実装）の3階層に分類できる。さらに【Windows動作確認済】の中でも、MSVC（`cl.exe`）での動作が確認されていて`clang-cl`からはABI互換リンクまたは`if(MSVC)`分岐経由で利用するケースが多いため、コンパイラ別の適合性を明確に切り分けて評価する必要がある 。

### 1.1 プロトコル別OSS比較一覧表

| プロトコル領域 | OSS名 / 一次情報URL | ライセンス | 2025〜2026活性度 | Windows動作実績・Clang適性（`clang-cl` vs `CLANG64`） | vcpkg / Conan有無 | Ubuntu / WSL2移行性・主な罠 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **CAN / CAN FD**<br>（仮想バス含む） | **Vector SIL Kit**<br>`https://github.com/vectorgrp/sil-kit` | MIT | **高**（Windows/Linux Release CI稼働、Clang静的解析強化） | **【Windows動作確認済】** 公式CI（`windows-release-builds`）稼働 。CMake + Ninja + Clang構成に対応 。`CLANG64`は公式未検証。 | なし（CMakeビルド / 公式バイナリ配布） | **極めて容易**。Linux/WSL2では公式`sil-kit-adapters-vcan`で`SocketCAN`へ直結可能 。 |
| **CAN / CAN FD**<br>（トランスポート） | **OpenCyphal libcanard**<br>`https://github.com/OpenCyphal/libcanard` | MIT | **高**（Cyphal v1.1対応、継続更新） | **【理論上動作（Windows未検証・OS非依存純C）】** OS API非依存の純C実装のため`clang-cl` / `CLANG64`双方でコンパイル可能 。 | なし（ソース直接組込） | **極めて容易**。DBC解析を併用する場合はMITライセンスのC++ライブラリ`xR3b0rn/dbcppp`が有用 。 |
| **SOME/IP**<br>(+ SOME/IP-SD) | **COVESA vsomeip**<br>`https://github.com/COVESA/vsomeip` | MPL-2.0 | **高**（v3.8.1到達、C++20必須化、Boost 1.90対応、`clang-18`修正） | **【Windows動作確認済（MSVC）】** VS2022公式手順あり、v3.7.2でWinテスト修正済 。`clang-cl`は`if(MSVC)`通過で利用圏内（単体未検証）。**`CLANG64`はMinGW分岐欠落で破綻** 。 | **両方なし**（Issue `#604`要望のみ。依存Boostはvcpkg可） | **容易（Linuxが主環境）**。罠: Windows版は`-DBOOST_ASIO_DISABLE_IOCP`が強制付与される 。 |
| **SOME/IP**<br>(+ SOME/IP-SD) | **OpenSOME/IP**<br>`https://github.com/vtz/opensomeip` | Apache-2.0 | **高**（C++17、Boost不要、C API・DDS/D-Bus Gateway開発活発） | **【一部確認／C++単体は未検証】** Python版（`opensomeip-python`）はWindows用wheel配布済 。ただしC++本体の公式PresetはPOSIX/RTOS中心でWin用PALが未文書化 。 | なし（CMake `add_subdirectory` / FetchContent） | **極めて容易**（Linux / macOS / FreeRTOS / ThreadX / Zephyr対応） 。MPL-2.0回避時の有力候補。 |
| **DDS** | **Eclipse Cyclone DDS**<br>`https://github.com/eclipse-cyclonedds/cyclonedds`<br>(`cyclonedds-cxx`) | EPL-2.0（またはEDL-1.0） | **高**（v11.0.1 / v11.1.0へバージョン体系刷新、活発） | **【Windows動作確認済】** ROS 2 Windows CI・Windows PDB対応済 。Clang警告対応も継続され`clang-cl`親和性が高い 。 | **vcpkgあり**（`cyclonedds`, `cyclonedds-cxx`） | **極めて容易**。罠: Windows上ではIceoryx共有メモリ（SHM）が非対応のためUDP/IP通信のみとなる 。 |
| **DDS** | **eProsima Fast DDS**<br>`https://github.com/eProsima/Fast-DDS` | 要リポジトリLICENSE確認 | **高**（Win10 VS2019 / Win11 VS2022およびUbuntu 24.04がTier 1） | **【Windows動作確認済（MSVC Tier 1）】** 公式サポート表にWindows上のClang / MinGW記載なし（未検証） 。vcpkgのMSVCビルド済みを`clang-cl`からリンク推奨。 | **vcpkgあり**（`fastdds`） / **Conanあり**（`fast-dds`） | **極めて容易**。罠: Windows非MSVC環境ではinterprocess atomic等で問題が出やすい 。 |
| **Eclipse Zenoh** | **zenoh-c / zenoh-cpp**<br>`https://github.com/eclipse-zenoh/zenoh-c`<br>(`zenoh-cpp`) | EPL-2.0 OR Apache-2.0 | **極めて高**（2025〜2026年にv1.3〜v1.10系まで継続リリース） | **【Windows動作確認済】** `windows-latest` CI稼働、公式`windows-msvc` / `windows-gnu`ビルド済ZIP配布あり 。Header-onlyの`zenoh-cpp`＋`clang-cl`＋公式MSVCバイナリで直結可 。 | 公式Release ZIPまたはCMake+Cargo（vcpkg未収録） | **極めて容易**。Rust依存を完全排除したい場合は純C製**`zenoh-pico`**もWindows UDP/TCP対応で利用可 。 |
| **Eclipse uProtocol** | **up-cpp** (+ `up-transport-*`)<br>`https://github.com/eclipse-uprotocol/up-cpp` | Apache-2.0 | **中〜高**（v1.0系、QNX 7.1/8.0対応、Conanレシピ更新） | **【理論上動作（Windows未検証）】** GCC 11 / Clang 13 + Conan 2前提。Conanなしの純CMake手順は公式READMEで`TODO`扱い 。 | **専用Conanレシピのみ**（`up-conan-recipes`） | Ubuntu移行後はConan利用可。Windows初版は**`up-spec`のProtobuf定義を用いた最小エンベロープ実装**が堅実 。 |
| **UDS / ISO-TP** | **iso14229** (+ `isotp-c`)<br>`https://github.com/driftregion/iso14229` | MIT | **高**（2025年NLnet支援、v0.10.1+脆弱性修正、Bazel/Clangテスト完備） | **【理論上動作（OS非依存純C）】** `iso14229.c/.h`の2ファイル構成・動的メモリ確保なし・`isotp-c`内蔵のため`clang-cl` / `CLANG64`双方で即コンパイル可 。 | なし（単一C/Hペア直接組込） | **極めて容易**。Ubuntu移行時は内蔵`isotp-c`とLinuxカーネル`isotp`ソケットの切り替え比較が可能 。 |
| **DoIP**<br>(ISO 13400-2) | **diag-client-lib** / **DoIP-Lib** / **OpenBSW**<br>`https://github.com/Iandiehard/diag-client-lib` | MPL-2.0 (`diag-client`) / Apache-2.0 (`openbsw`) | `openbsw`は**高**、`diag-client-lib`は中、`DoIP-Lib`は**3年間更新停止** | **【制限大・決定版不在】** `diag-client-lib`はWin記述があるがTester専用かつデフォルトでDLT依存 。`OpenBSW`はPOSIX/RTOS前提でWinネイティブ非対応 。 | すべてなし | **自前最小DoIPトランスポート層（UDP/TCP 13400）＋`iso14229`**の組み合わせがWin/Ubuntu共通で最適 。 |
| **ASAM SOVD** | **Eclipse OpenSOVD** / **sovd-toolkit**<br>`https://github.com/eclipse-OpenSOVD`<br>`https://github.com/niketdhale/sovd-toolkit` | Apache-2.0 (`OpenSOVD`) / MIT (`sovd-toolkit`) | `OpenSOVD`は**極めて高（Rust製）**、`sovd-toolkit`は2026年活発（C++17） | **【本家はC++非対応／C++版はWin未検証】** 本家の`cpp-bindings`は公式に`stale` 。C++17製`sovd-toolkit`はLinux CIのみだが`cpp-httplib`＋I/O分離設計でWin移植性が高い 。 | なし（`sovd-toolkit`はヘッダ同梱＋FetchContent） | Ubuntuでは本家OpenSOVDコンテナ連携も可能 。C++単一リポジトリ実験には`sovd-toolkit`構成が好適 。 |
| **ASAM XCP** | **Vector XCPlite**<br>`https://github.com/vectorgrp/XCPlite` | MIT | **高**（XCP v1.4 on Ethernet UDP/TCP・SHM対応、継続更新） | **【Windows動作確認済】** Linux / macOS / Windows / QNX公式対応（MSVC CMake対応、Win用ソケット層は約54行） 。`clang-cl`適合（64-bit atomic対応） 。 | なし（CMakeサブモジュール / FetchContent） | **極めて容易**。Windows/Ubuntu間で同一コードのままXCP on Ethernet計測が可能 。 |
| **MQTT** | **Eclipse Paho MQTT C / C++**<br>`https://github.com/eclipse-paho/paho.mqtt.cpp` | 要リポジトリLICENSE確認 | **高**（C++17化、v1.5〜v1.7系で低遅延化・メモリ安全性修正） | **【Windows動作確認済】** Windows公式対応 。`clang-cl`＋vcpkg利用可。罠: Windows共有ライブラリ利用時は`PAHO_MQTTPP_IMPORTS`手動定義が必須（`LNK2001`問題） 。 | **vcpkgあり**（`paho-mqttpp3`） | **極めて容易**（UNIXドメインソケットのみLinux限定） 。受信コールバック内の同期ACK待ちデッドロックに注意 。 |
| **gRPC** | **gRPC C++**<br>`https://github.com/grpc/grpc` | Apache-2.0 | **極めて高**（vcpkgポートもv1.76.0へ更新済） | **【Windows動作確認済（`clang-cl` + vcpkg）】** 。一方、**MinGW / MSYS2はASLR起因Segfault（`#8984`）、固定証明書パス問題（`#6097`）、vcpkg `x64-mingw-static`失敗（`#47383`）が多発** 。 | **vcpkgあり**（`grpc`） | **極めて容易**。Windowsは静的リンク前提でビルドコストが大きいためvcpkgキャッシュ活用を推奨 。 |
| **HTTP/3 (QUIC)** | **Microsoft msquic**<br>`https://github.com/microsoft/msquic` | 要リポジトリLICENSE確認 | **極めて高**（Windows/Linux本番採用、ETW/LTTng標準対応） | **【Windows動作確認済（MSVC）】** 公式`build.ps1`はWindows上のClangを拒否しCMakeの`/analyze`問題（`#3581`）もあるため、MSVCビルド済みCライブラリを`clang-cl`からリンクすること 。 | 公式バイナリ配布あり | **容易**。罠: **QUIC層のみでHTTP/3層は非内蔵**。WinクライアントでSChannel非対応環境はOpenSSL指定（`-Tls openssl`）が必要 。 |
| **HTTP/3 (QUIC)** | **ngtcp2 + nghttp3**<br>`https://github.com/ngtcp2/ngtcp2`<br>(`nghttp3`) | 要リポジトリLICENSE確認 | **極めて高**（`ngtcp2` 1.27+ / `nghttp3` 1.20+、Linux Clang 21 CI稼働） | **【Windows動作確認済（MSVC + vcpkg CI / MSYS2）】** 。`clang-cl`直接ビルドは公式CI外だが外部依存ゼロのC11実装のため適合性が高い 。 | **vcpkgあり** / **Conanあり** / **MSYS2あり** | **極めて容易**。QUICからHTTP/3フレーミングまで単一Cスタックで一貫計測できる利点がある 。 |
| **AVTP / TSN**<br>(IEEE 1722-2025) | **COVESA Open1722**<br>`https://github.com/COVESA/Open1722` | BSD-3-Clause | **高**（旧`Avnu/libavtp`フォーク、IEEE 1722-2025対応・CMake化） | **【理論上動作（Windows未検証）】** コア（`src/`, `include/`）はOS固有ヘッダ非依存のC11・`memcpy`アライメント安全設計だが公式テストはLinuxのみ 。 | なし（CMakeサブモジュール統合） | **容易**。ACF-CAN / CAN-XL / LIN / VSSおよび**IEEE 1722 over UDP (`Avtp_Udp_t`)**に対応しWinでも生L2ソケット不要で実験可 。 |
| **SecOC**<br>(AUTOSAR) | **open-secoc-lab**<br>`https://github.com/MohamedHamed19m/open-secoc-lab` | MIT | **中〜高**（SecOC Profile 1 AES-128 CMAC + Freshness ValueのSIL実験実装） | **【理論上動作（Windows未検証）】** CMake C/C++＋Python UDPブリッジ構成で専用HW不要 。※別候補の`autoas/as`は商用利用不可ライセンスのため注意 。 | なし（またはOpenSSL CMACによる自前フィルタ実装） | **極めて容易**。OpenSSLを用いた薄いSecOC認証フィルタ層として設計すればCAN FDとSOME/IPの双方へ横断適用できる。 |

### 1.2 主要プロトコルのビルド上の罠と「自前最小リファレンス実装」の採否判断

Windowsネイティブ初版においてビルド破綻や計測値の誤解釈を避けるため、特に注意を要する5領域の技術的詳細と代替設計を整理する。

**SOME/IP（`COVESA/vsomeip` vs `vtz/opensomeip`）**: `vsomeip`の`CMakeLists.txt`（`https://github.com/COVESA/vsomeip/blob/master/CMakeLists.txt`）を確認すると、`if (MSVC)`ブロック内で`-DBOOST_ASIO_DISABLE_IOCP`が強制的に`CMAKE_CXX_FLAGS`へ追加されている 。これによりWindows上のBoost.AsioはI/O Completion Ports（IOCP）を使用せず`select`ベースのリアクタ動作となるため、Linux（`epoll`＋UNIXドメインソケット）環境と比較してI/Oスケーラビリティや高負荷時のテールレイテンシ特性が変化する点に留意しなければならない。また、デフォルトの設定読込先が`/etc/vsomeip.json`となっているため、Windows実行時は環境変数またはCMake変数`-DDEFAULT_CONFIGURATION_FOLDER`によるパス指定が必須となる 。MPL-2.0ライセンスやBoost依存（v1.75以上、`filesystem`必須）を避けたい場合、Apache-2.0でC++17標準ライブラリのみに依存しゼロコピー輸送やオブジェクトプールを備えた`vtz/opensomeip`が有力な比較対象となるが、`CMakeLists.txt`上でWindowsがPOSIX PALから除外されている一方、公式ガイド（`docs/INTEGRATION_GUIDE.md`および`docs/cross-compilation.md`）にはWinsock PALの詳細が記載されていないため、Windows C++単体利用時はソケットアダプタ（`IUdpSocketAdapter` / `ITcpSocketAdapter`）へのWinsock実装接続を確認する必要がある 。

**UDS / ISO-TP / DoIP**: UDSおよびISO-TPに関しては、`driftregion/iso14229`（`https://github.com/driftregion/iso14229`）が`iso14229.c`と`iso14229.h`の2ファイルに凝縮され、動的メモリアロケーション（`malloc`）を一切使わず`isotp-c`相当のISO-TPトランスポート層を内蔵しているため、Windows `clang-cl`環境でもそのまま動作する理想的な構成である 。ただしセキュリティアドバイザリ（`GHSA-36r7-c6f4-gj9g`および`GHSA-w2jf-rrfp-47w9`）で報告されたv0.9.0以前の`Handle_0x27_SecurityAccess`整数アンダーフローおよびv0.10.1未満の`Handle_0x38_RequestFileTransfer`整数ラップアラウンドを回避するため、必ずv0.10.1以降を採用すること 。一方、**DoIP（ISO 13400-2）にはWindows/Linux両対応でECU（Server）とTester（Client）の双方を満たす決定版C++ OSSが存在しない**。`langroodi/DoIP-Lib`はペイロードのシリアライズ層のみで3年間更新が止まっており 、`Iandiehard/diag-client-lib`はTester専用かつデフォルトでDLTロギング（`BUILD_WITH_DLT=ON`）を有効化しており 、`eclipse-openbsw/openbsw`は高品質なDoIPサーバーを含むもののPOSIX / FreeRTOS / ThreadX向け（Dockerビルド前提）である 。ISO 13400-2のプロトコル仕様自体はUDP 13400番による車両識別探索とTCP 13400番によるルーティング有効化・アライブチェック・UDS診断メッセージ中継という明快なフレーミング構造であるため 、**DoIPトランスポート層は自前の軽量ソケット抽象層上に最小リファレンス実装として構築し、UDSペイロード処理を`driftregion/iso14229`へ直結する設計**が外部依存の少なさとWireshark標準Dissector互換性の両面で最も優れている 。

**ASAM SOVD および Eclipse uProtocol**: 本家`eclipse-OpenSOVD`（`opensovd-core`および`classic-diagnostic-adapter`）はRust 1.88.0以降＋Bazel/Cargoで活発に開発されており、組織内のC++向け`cpp-bindings`リポジトリは公式に`stale`（停滞）ステータスとなっている 。C++リポジトリ内でSOVD ⇄ DoIP/UDS変換を実験する場合は、C++17・MITライセンスの`niketdhale/sovd-toolkit`（`https://github.com/niketdhale/sovd-toolkit`）のアーキテクチャを参照・移植するのが現実的である 。同ツールキットはCI対象こそLinuxだが、HTTP層にシングルヘッダの`cpp-httplib`、JSON層に`nlohmann/json`を同梱し、コア層（`core/include/sovd/adapter.h`）からI/Oを完全分離したC-ABI vtable設計を採っているため、オプションの`avahi-client`依存を外せばWindows `clang-cl`へ容易に統合できる 。同様に`eclipse-uprotocol/up-cpp`は専用Conan 2レシピ（`up-conan-recipes`）への依存が強くWindowsビルドが未整備であるため、Windows初版では`eclipse-uprotocol/up-spec`のProtobufスキーマをvcpkgの`protobuf`でC++コード生成し、`zenoh-cpp`や`vsomeip`上に薄いuProtocolメッセージ封入層を載せるアプローチを推奨する 。

**HTTP/3 (QUIC) および SecOC**: `microsoft/msquic`はQUICトランスポート層のみの実装でありHTTP/3層を含まない上、Windowsで既定の`schannel` TLSプロバイダをビルド・テストするにはWindows Server 2022またはInsider Preview環境が必要となる（通常のWindows 11クライアント環境では`-Tls openssl`によるOpenSSLサブモジュールまたはOpenSSL 3.5.0以上の外部指定が必要） 。HTTP/3リクエスト/レスポンスまで含めた性能プロファイリングには、外部依存ゼロのC11で実装されvcpkgのWindowsネイティブCIでも検証されている`ngtcp2` + `nghttp3`の方が扱いやすい 。またAUTOSAR SecOCについては、`autoas/as`が評価・学習目的に限定され商用利用に別ライセンスを要求するのに対し 、`MohamedHamed19m/open-secoc-lab`はMITライセンスでSecOC Profile 1（AES-128 CMAC + Freshness Value）を実装しているため参照価値が高く、あるいはvcpkgのOpenSSLを用いて自前Transport層に薄いCMAC署名・検証フィルタを組み込む形でも容易に再現できる 。

---

## 2. WindowsにおけるClangツールチェーン選定：clang-clとMSYS2 CLANG64の比較

Windows上でClang、CMake、Ninjaを用いて車載C/C++ OSS群をビルドする場合、**`clang-cl`（Visual Studio Build Tools + vcpkg標準`x64-windows`トリプレット）が最もトラブルが少なく現実的な推奨構成**である。両者の差は単なるコマンドラインオプションの違いではなく、バイナリABI・C++標準ライブラリ・CMakeプラットフォーム判定の根本的な非互換性に起因する 。

### 2.1 ツールチェーン別の技術制約と比較

| 比較項目 | `clang-cl` + VS Build Tools + vcpkg (`x64-windows`) 【推奨】 | MSYS2 `CLANG64` (`x86_64-pc-windows-gnullvm`) 【非推奨】 |
| :--- | :--- | :--- |
| **C++ ABI / 標準ライブラリ / CRT** | **Microsoft C++ ABI + MSVC STL + UCRT**（`cl.exe`のドロップイン代替としてABI・引数が互換） | **Itanium系ABI + LLVM `libc++` + UCRT**（MSVC STLともMinGW `libstdc++`ともC++ ABI非互換） |
| **リンカ / アーカイバ** | `lld-link.exe` / `link.exe`、`llvm-lib.exe` / `lib.exe` | `ld.lld.exe`（GNU ld互換ドライバ）、`llvm-ar` |
| **CMakeでの変数評価** | `WIN32=TRUE`、**`MSVC=TRUE`**、`CMAKE_CXX_COMPILER_ID="Clang"` | `WIN32=TRUE`、**`MSVC=FALSE`**、`MINGW=TRUE`、`CMAKE_CXX_COMPILER_ID="Clang"` |
| **`COVESA/vsomeip` ビルド** | `CMakeLists.txt`の`if (MSVC)`ブロックに入り、`_WIN32_WINNT`・`USE_RT=""`等のWindows設定が自動適用される 。 | `CMakeLists.txt`にMinGW分岐が存在せず`if (MSVC)`にも入らないため、非Windowsフォールバックの`USE_RT="rt"`（`-lrt`）等が適用され破綻する 。 |
| **`eclipse-zenoh/zenoh-c` 連携** | 公式配布の`x86_64-pc-windows-msvc-standalone.zip`（`zenohc.dll` / `zenohc.dll.lib` / `zenohc.lib`）を`if(MSVC)`分岐のまま無改造リンク可能 。 | 公式配布の`windows-gnu`はMinGW GCC向けであり`windows-gnullvm`ターゲットではない。ソースビルドにはMSYS2専用`mingw-w64-clang-x86_64-rust`の導入が別途必要 。 |
| **`gRPC C++` / `Fast DDS`** | vcpkgの標準`x64-windows`バイナリをそのままリンクして安定稼働 。 | MinGW版gRPCはASLR起因の起動時Segfault回避フラグ問題（`MINGW-packages#8984`）、`/usr/share/grpc/roots.pem`ハードコード失敗（`#6097`）、Abseil内のMSVC `__try/__except`構文エラー（`#7327`）、vcpkg `x64-mingw-static`ビルド失敗（`vcpkg#47383`）が頻発 。 |
| **Windows SDK / ベンダDLL** | Windows SDK（ETW `TraceLoggingProvider.h`等）およびVector `vxlapi64.dll`等の商用C/C++ SDKと高い親和性を持つ 。 | GNU風ツールチェイン非対応のWindows固有プラグマやSEH構文に対して個別パッチが必要になるケースがある 。 |

### 2.2 clang-cl + CMake + Ninja + vcpkgにおける推奨構成と3つの実装ルール

`clang-cl`環境をクリーンに運用するためには、vcpkgおよびCMakeの既知の挙動を踏まえた以下3点の構成ルールを徹底することが重要である。

1. **vcpkgパッケージは標準`x64-windows`（MSVCビルド）のまま利用し、自前リポジトリのみ`clang-cl`でコンパイルする**: vcpkgは標準状態で外側プロジェクトのコンパイラ設定から独立して`cl.exe`でポートをビルドする 。ここでカスタムトリプレット（`VCPKG_CHAINLOAD_TOOLCHAIN_FILE`）を作成してvcpkg内のサードパーティライブラリまで`clang-cl` + `llvm-lib.exe`で強制ビルドさせようとすると、Automakeの`ar-lib`ラッパーが渡す`-EXTRACT:`引数をVisual Studio同梱LLVMの`llvm-lib.exe`が解釈できず静的アーカイブ結合に失敗する不具合（`microsoft/vcpkg#52911`）や、GNビルド系ポートの失敗（`#25011`）、`msquic`のCMakeがMSVC互換コンパイラすべてに`/analyze`フラグを仮定して失敗する問題（`microsoft/msquic#3581`）を踏むことになる 。`clang-cl`は`cl.exe`とABI互換であるため、Boost、Cyclone DDS、Fast DDS、gRPC、Protobuf、Paho MQTT、OpenSSL、IXWebSocket等の外部依存は標準`x64-windows`トリプレット（およびバイナリキャッシュ）に任せ、自前コードおよび軽量サブモジュール群のみを`clang-cl`でビルドするのが最も安定する 。
2. **NinjaジェネレータにはVS開発者環境変数をロードした上で`clang-cl`と`/EHsc`を明示する**: NinjaジェネレータはVisual Studioジェネレータ専用の`-T ClangCL`ツールセット指定を解釈できない（`microsoft/vcpkg#4567`, `#12292`） 。`vcvars64.bat`（またはVS Code CMake Toolsのキット設定）でWindows SDKとMSVC STLのパスを通した上で、`CMakePresets.json`に`"CMAKE_C_COMPILER": "clang-cl"`および`"CMAKE_CXX_COMPILER": "clang-cl"`を明記する 。また`clang-cl`直接指定時にC++例外機構がデフォルト無効となって`cannot use 'throw' with exceptions disabled`エラーが発生する事象（`#12292`）を防ぐため、ルート`CMakeLists.txt`の`if (MSVC)`ブロックで`/EHsc`および`/utf-8`を明示指定する 。さらにPaho MQTT C++の共有ライブラリをvcpkg経由でリンクする際は、`mqtt::message::EMPTY_STR`の未解決シンボル（`LNK2001`）を回避するため`target_compile_definitions(... PRIVATE PAHO_MQTTPP_IMPORTS)`を付与する（`microsoft/vcpkg#52261`） 。
3. **将来のUbuntuフォークを見据えてCMakeのOS判定とコンパイラ引数判定を分離する**: `clang-cl`使用時は`WIN32`、`MSVC`、`CMAKE_CXX_COMPILER_ID STREQUAL "Clang"`がすべて同時に真となる 。将来のUbuntu（`clang++`、`WIN32=FALSE`、`MSVC=FALSE`）へのフォーク時にCMakeを書き直さずに済むよう、OS API（Winsock2 vs POSIX socket）の切り替えには`if (WIN32)`を、コンパイラフラグ形式（`/W4` vs `-Wall -Wextra`）の切り替えには`if (MSVC)`を使用し、`Open1722`のように`__attribute__((packed))`を使用する箇所はClangのGNU属性サポートまたはパック用マクロで統一管理する 。

---

## 3. PC 1台（Windows初版と将来Ubuntu）での仮想ネットワーク再現手段と限界

単一Windows PC上でCAN FDから車載Ethernet（SOME/IP、DDS、Zenoh、DoIP/SOVD、AVTP、XCP）までの複合実験を完結させ、かつ後続のUbuntu / WSL2フォーク時にアプリケーションコードを一切変更せずにLinuxカーネル標準機能（`SocketCAN vcan`、`netns + veth`、`tc netem / cbs`）へ移行するためには、プロトコルスタックの直下に**統一Transport抽象化層（およびソフトウェア障害注入パイプライン）**を設け、同時にPC単体では再現不可能な物理ハードウェア境界を明確に切り分ける設計が不可欠である。



### 3.1 Linux仮想ネットワーク機能とWindows 1台での対応手段マッピング

| Linuxでの標準機構 | Windows 1台での再現手段 | 再現範囲と利点 | 主な制約・Ubuntu / WSL2移行時の注意点 |
| :--- | :--- | :--- | :--- |
| **`SocketCAN` (`vcan0`)** | **① 自前仮想CANブローカー / Vector `SIL Kit` / OpenSOVD `cand-relay`** <br>**② Vector Virtual CAN (`XL Driver Library`) / Kvaser Virtual CAN Driver** | **論理CAN / CAN FDフレーム通信を完全再現**。①はカーネルドライバ不要でCI自動テストが可能 。②は無償ドライバで商用解析ツール（CanKing等）と接続可能 。 | **罠1**: **PEAK `PCAN-Basic`は仮想ドライバ非対応（実機ハードウェア必須）** 。<br>**罠2**: WSL2標準カーネルは`vcan`無効のためカスタムカーネル再構築が必要 。 |
| **`can-isotp` カーネルソケット** | **ユーザー空間C実装 `isotp-c`（`iso14229`内蔵）** | セグメント分割・再構成・FlowControl制御をOS非依存で再現可能 。 | Windows標準タイマー粒度（10〜16 ms）では短い`STmin`送信間隔が遅延するため高分解能タイマーが必須 。 |
| **`netns` + `veth` / Bridge** | **マルチループバックアドレス（`127.0.0.10`, `127.0.0.20`等）＋ポート分離** | VMを起動せず単一Windows上で複数仮想ECUのユニキャストIP（DoIPや`vsomeip`設定）を分離可能 。 | 独立したルーティングテーブルやL2 ARP分離は不可。完全なネットワーク名前空間分離が必要な実験はUbuntu版で行う。 |
| **`tc netem`**（遅延・ジッタ・ロス） | **① OS層: `WinDivert` (`WinDivert64.sys`) / `Clumsy`** <br>**② アプリ層: Transport抽象層の障害注入キュー** | ①は`vsomeip`やDDS・gRPC等のソケット隠蔽OSSに対しても無改変でlocalhost通信へ遅延・ロスを注入可能 。②は非特権かつ乱数シード固定の決定論的再現が可能。 | WinDivert / Clumsyは**管理者権限必須**。またlocalhost通信は`outbound and loopback`フィルタ指定が必須であり、再注入ループ問題（`WinDivert#364`）への対処が必要 。 |
| **`tc taprio` / `tc cbs`**（TSN制御） | **Transport抽象層内の優先度別トークンバケット（CBS論理モデル）＋周期送信スロット** | 高負荷時の優先トラフィック帯域保護やキューイング遅延差の論理検証が可能。 | Winsockカーネル投入後のスケジューリングジッタは制御不可（物理NICハードウェア限界）。 |
| **`tcpdump` / `candump`記録** | **① IP系: Npcap (`\Device\NPF_Loopback`) + Wireshark / `tshark`** <br>**② CAN系: 仮想バスから`LINKTYPE_CAN_SOCKETCAN`形式で`.pcapng`出力** | localhost上の全車載IPプロトコルと仮想CAN/CAN FDフレームをWireshark上で統合解析可能 。 | ZenohとXCPは外部プラグイン追加が必要。SecOCは汎用標準Dissector不在 。 |

### 3.2 仮想CANバス・ネットワーク障害注入・Wireshark解析の実務設計

仮想CAN / CAN FDバスについては、リポジトリの標準バックエンドとして**ドライバ不要のソフトウェア仮想CANブローカー（共有メモリまたはローカルUDP/TCP中継による`ICanTransport`抽象クラス、またはMITライセンスの`vectorgrp/sil-kit`、あるいは`socketcand`互換TCPリレーである`eclipse-opensovd/cand-relay`）**を採用するのが最も移植性に優れる 。これによりGitHub ActionsのWindowsランナー上でも管理者権限なしでCAN FD E2Eテストを実行でき、将来のUbuntu移行時は`ICanTransport`のLinux `SocketCAN`実装を追加する（SIL Kitの場合は公式`sil-kit-adapters-vcan`を接続する）だけで移行が完了する 。外部のWindows用CANモニタツールと連携させたい場合のオプションとしては、Vector社が無償配布している**`XL Driver Library` + `Vector Driver Setup`に含まれる「Virtual CAN Bus」**（物理アダプタ未接続でもコントロールパネルのVector Hardware Config上で仮想チャネルが有効化され、64-bit C API `vxlapi64.dll` / `vxlapi.h`からCAN / CAN FDを送受信可能） 、またはKvaser社の無償**`Kvaser Drivers for Windows` + `CANlib SDK`に含まれる「Kvaser Virtual CAN Driver」**（最大2仮想チャネル、無償のKvaser CanKing 7でCAN FD監視やDBCデコードが可能）が利用できる 。ここで特に注意すべき罠として、**PEAK-Systemの無償API `PCAN-Basic`はPCAN Virtualドライバをサポートしておらず、実機PCANハードウェアなしでは動作しない**ことが公式フォーラムで明言されている 。また、将来WSL2上でUbuntu対応を検証する際、標準のWSL2カーネルにはSocketCANが含まれていないため、`microsoft/WSL2-Linux-Kernel`から`CONFIG_CAN`、`CONFIG_CAN_RAW`、`CONFIG_CAN_VCAN`、`CONFIG_CAN_ISOTP`を有効化したカスタムカーネルをビルドして`.wslconfig`で指定する必要がある（ネイティブUbuntu環境では標準カーネルモジュール`modprobe vcan`のみで動作する） 。

ネットワーク遅延・ジッタ・パケットロス注入については、**二段構えの使い分け**が有効である。自前でソケット層を握っているプロトコル（仮想CAN、DoIP、Open1722 AVTP over UDP、XCPlite等）には、Transport抽象層内で高精度タイマーとシード固定乱数を用いたソフトウェア障害注入キューを挟むことで、管理者権限不要かつマイクロ秒単位で再現性のあるベンチマークが取れる。一方、`vsomeip`、Cyclone DDS、Fast DDS、Zenoh、gRPCのように内部で直接OSソケットを生成するミドルウェアに対しては、Windows Filtering Platform（WFP）カーネルドライバを用いる**`WinDivert`（`https://github.com/basil00/WinDivert`, LGPL-3.0）**またはそのGUI/CLIフロントエンドである**`Clumsy`（`https://github.com/jagt/clumsy`）**を使用する 。WinDivertはlocalhost通信（`loopback`）の傍受・遅延・ドロップに完全対応しているが、Clumsyのフィルタ定義にある通り**ループバックパケットは送信側（`outbound and loopback`）でのみフィルタリング可能**であり、またWindows 11 + Npcap環境で`addr->Loopback`フラグの扱いを誤るとパケット再注入時に問題が生じるケース（`basil00/WinDivert#364`）があるため、既存実装であるClumsyのプロセス指定機能（対象実行ファイル名での絞り込み）を活用するか、`addr.Loopback`判定を適切に実装する必要がある 。

パケットキャプチャに関しては、Wireshark同梱の**Npcap**が提供するループバック用アダプタ`\Device\NPF_Loopback`（"Adapter for loopback traffic capture"）を選択することで、Windows 1台内のlocalhost IPトラフィックをWireshark GUIや`tshark.exe -i \Device\NPF_Loopback`でそのまま記録できる 。加えて、自前の仮想CANブローカーから`LINKTYPE_CAN_SOCKETCAN`形式の`.pcapng`ファイルを直接書き出す機能を設ければ、物理CANアダプタがなくてもWiresharkのSocketCANデコーダチェーン（CAN FD → ISO-TP → UDS等）をフル活用できる 。各プロトコルのWireshark Dissector対応状況は以下の通りである。

| プロトコル | Wireshark Dissector対応状況 | 一次情報ソース / Windowsでの導入・利用上の注意点 |
| :--- | :--- | :--- |
| **SOME/IP (+ SOME/IP-SD)** | **標準内蔵** | Wireshark本体`epan/dissectors/packet-someip.c`に統合済 。これに伴い`vsomeip` v3.8.1では旧外部Wiresharkプラグインが廃止された 。 |
| **DoIP / UDS / ISO-TP** | **標準内蔵** | `packet-doip.c`（TCP/UDP 13400）、`packet-uds.c`、`packet-iso15765.c`が本体内蔵済 。DoIP上およびSocketCAN上のUDS診断通信を自動連鎖デコード可能。 |
| **CAN / CAN FD / CAN XL** | **標準内蔵** | `packet-socketcan.c`が本体内蔵済（CAN FDおよびCAN XLまで拡張済） 。仮想バスからSocketCAN形式フレームを`.pcapng`出力することでそのまま解析可能。 |
| **DDS (RTPS)** | **標準内蔵** | `packet-rtps.c`が本体内蔵済 。Cyclone DDSおよびFast DDSのディスカバリ・データ通信を追加設定なしで解析可能。 |
| **IEEE 1722 (AVTP)** | **標準内蔵** | `packet-ieee1722.c`が本体内蔵済 。`Open1722`によるAVTPフレーム解析に対応。 |
| **SOVD / MQTT / gRPC / HTTP/3** | **標準内蔵** | HTTP/JSON、MQTT、HTTP/2 + Protobuf、QUIC Dissectorで標準解析可能。TLS/QUIC通信の復号にはTLS鍵ログ出力オプションを利用する 。 |
| **Eclipse Zenoh** | **公式外部プラグインあり** | `https://github.com/eclipse-zenoh/zenoh-dissector` にてWindows向けビルド済みZIP（Wireshark 4.6系対応等）を配布。プラグインフォルダへ展開して利用 。 |
| **ASAM XCP** | **外部OSSプラグインあり** | `https://github.com/tracetronic/wireshark-xcp-dissector`（GPL-2.0、Lua製）を`%AppData%\Wireshark\plugins`へ配置 。XCP on Ethernet（ポート5555、他ポートはDecode As `XCP_ETH`）およびXCP on CANに対応（マルチキャストコマンド等の制限あり） 。 |
| **AUTOSAR SecOC** | **標準Dissector不在** | PDU内のFreshness ValueやMAC切り詰め長がシステム固有定義に依存するためWireshark標準Dissectorは存在しない 。実験用ペイロード仕様に合わせた簡易Luaポストディセクタまたは検証スクリプトをリポジトリに同梱する 。 |

### 3.3 ハードウェア依存によりPC 1台では再現不可能な限界とソフトウェア模擬の境界線

単一PC上でのベンチマークにおいて「OSスケジューラの揺らぎ」と「プロトコル固有の特性」を混同しないよう、ハードウェアなしでは原理的に再現できない領域とソフトウェア模擬の現実的な境界線を以下に定義する。

| 技術領域 | PC 1台（汎用OS・NIC）では再現不可能なハードウェア領域 | リポジトリで実装・評価すべきソフトウェア模擬の現実的境界線 |
| :--- | :--- | :--- |
| **TSN**<br>(802.1AS / 802.1Qbv / 802.1Qbu / 802.1Qav) | NIC MAC/PHYによるPTPハードウェアタイムスタンプ、802.1Qbv（TAS）のサブマイクロ秒精度ハードウェア時間ゲート開閉、802.1Qbuの送信中L2フレーム割り込み分割（Preemption）。汎用Winsockを通過した時点でOSカーネルジッタが混入する。 | 物理ジッタ保証の検証はスコープ外とし、**① `COVESA/Open1722`によるAVTP（TSCF/NTSCF、ACF-CAN、VSS）パケット化・アライメント処理のCPU所要時間計測** 、および **② Transport抽象層での優先度別トークンバケット（CBS相当）と論理タイムスロットによる高負荷時の優先ストリーム保護ロジック検証** に集中する。 |
| **10BASE-T1S**<br>(IEEE 802.3cg PLCA) | マルチドロップ物理バス上でのPHYコーディネータによる`BEACON`送出とTransmit Opportunity（TO）ビットクロック制御による物理衝突回避。ソケット層からは完全に不可視。 | 電気的波形・ビット同期模擬は行わず、必要時のみ仮想トランスポート層で「共有帯域10 Mbps上限＋ノードID順ラウンドロビン送信スロット割当」の数理モデルとして遅延を近似する。 |
| **CAN / CAN FD物理層** | 複数ノード同時送信時のワイヤードANDによる1ビット単位の非破壊アービトレーション、データ値に依存するスタッフビット挿入、BRS（Bit Rate Switch）の物理ボーレート切替、エラーフレームとBus-Off遷移。 | 仮想CANブローカー内に **① 同一送信ウィンドウ内でCAN IDが小さいフレームを優先配信する論理アービトレーションキュー** と、**② 設定ボーレート（例: 調停500 kbps / FDデータ2〜5 Mbps）とペイロード長から算出した理論バス占有時間ぶん次フレーム配信を遅らせるシリアライザ** を実装し、診断大データ転送（ISO-TP）と高優先制御フレームの競合遅延を論理検証する。 |

---

## 4. C/C++ × Windowsでの性能プロファイリングとTypeScript UI連携

### 4.1 マイクロ秒精度計測の実装要件とWindows 10/11スケジューラの罠

Windowsネイティブ環境でマイクロ秒（µs）単位のレイテンシ・ジッタを計測する際、最大の技術的注意点は**「時刻を観測するハードウェアカウンタの分解能（0.04〜0.1 µs）」と「スレッドを待機・起床させるOSタイマーの分解能（デフォルト10,000〜16,000 µs）」が約4桁乖離していること**、そしてWindows 10（version 2004以降）およびWindows 11でタイマー分解能の適用ルールが大きく変更されたことにある 。



時刻取得に関しては、`clang-cl`が利用するMSVC STL（`https://github.com/microsoft/STL/blob/main/stl/inc/__msvc_chrono.hpp`）において、`std::chrono::steady_clock::now()`（および`high_resolution_clock`）は内部で直接Win32の`QueryPerformanceCounter`（QPC）をラップしている 。さらにMSVC STLの実装には、現代のx86/x64 Windows PCで一般的なQPC周波数である`10 MHz`（`10,000,000 Hz`、1 tick = 100 ns = 0.1 µs）およびARM64で一般的な`24 MHz`（`24,000,000 Hz`、1 tick ≈ 41.7 ns）に対して、除算命令を回避し定数乗算のみでナノ秒へ変換する高速パスが組み込まれている 。Microsoft公式のWin32ドキュメント（`acquiring-high-resolution-time-stamps`）によれば、Invariant TSCを備えたプロセッサ上でのQPCは動的CPU周波数変動やTurbo Boostの影響を受けず、カーネル遷移（システムコール）を伴わないユーザーモードの`RDTSC`命令（1回あたり10〜数百CPUサイクル）で完結する 。したがって、将来のUbuntu移植性（`CLOCK_MONOTONIC`）を維持しつつマイクロ秒精度を得るには、`std::chrono::steady_clock::now()`を標準の計測クロックとして採用するのが最善である。

ただし、QPC / `steady_clock`の運用と周期送信スケジューリングにおいては、以下の4つの対策を必ずランタイム初期化処理に実装する必要がある。

1. **QPCハードウェアバックエンドの起動時検証と`±1 tick`不確かさの考慮**: 仮想環境の設定不備等でTSCが使えずプラットフォームタイマー（HPETやACPI PMタイマー）へフォールバックした場合、QPCはカーネル遷移を伴うようになり呼び出し1回あたり**0.8〜1.0 µs**のオーバーヘッドが発生する 。ベンチマーク起動時に`QueryPerformanceFrequency`と連続呼び出し所要時間を記録してTSC動作を確認するとともに、**異なるスレッドやプロセス間で取得したQPCタイムスタンプの比較には公式仕様上`±1 tick`（10 MHz環境で±0.1 µs）の順序不確かさが伴う**ことを前提に統計評価を行う 。またWiresharkのUTC時刻と突合するログには、内部でQPC精度とUTC同期を結合した`GetSystemTimePreciseAsFileTime`を併用する 。
2. **全計測対象プロセスでの個別`timeBeginPeriod(1)`呼び出し**: Windows 10 version 2004より前は`timeBeginPeriod`がOS全体のグローバル設定を変更していたが、**Windows 10 version 2004以降はプロセス単位の適用へ仕様変更された** 。E2E実験で送信・中継・受信を別プロセスとして起動する場合、すべてのプロセスが個別に`timeBeginPeriod(1)`（終了時に同一引数の`timeEndPeriod(1)`）を呼び出さなければ待機関数のタイムアウト精度はデフォルト（10〜16 ms）のままとなる（なお、`timeBeginPeriod`は待機精度を改善するものでありQPC自体のカウンタ精度を変えるものではない） 。
3. **Windows 11のウィンドウ遮蔽スロットリング回避と`SetProcessInformation`設定**: **Windows 11以降では、ウィンドウを所有するプロセスが最小化されるか他ウィンドウの背面に完全遮蔽（occluded）されると、`timeBeginPeriod`を呼び出していても高いタイマー分解能が保証されなくなる** 。TypeScript製ブラウザUIを前面に表示した瞬間に背面の計測プロセスが15.6 ms粒度へ退行する事故を防ぐため、C/C++計測エンジンは必ずウィンドウを持たないヘッドレスプロセスとして分離する。あわせてWindows SDK `10.0.22000.0`以降で提供される`SetProcessInformation`（`PROCESS_POWER_THROTTLING_STATE`）を起動時に呼び出し、`ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION`かつ`StateMask = 0`を指定して、電源スロットリングによるタイマー分解能要求の無視を明示的に無効化する 。
4. **高分解能Waitable TimerとQPCスピン待機のハイブリッド化**: 1 ms以下の送信間隔（ISO-TPのサブミリ秒`STmin`や高頻度DDS/XCP配信）を模擬する場合は、Windows 10 version 1803以降でサポートされた`CreateWaitableTimerExW`の`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`（`0x00000002`）フラグを用いて短周期待機を行い、さらに厳密なマイクロ秒周期が必要な区間のみ起床直後にQPCポーリングで端数時間を調整する方式を採る 。

### 4.2 C/C++側の軽量プロファイリング・トレース手段の比較と選定

常時稼働させる低負荷メトリクス集計と、遅延スパイク発生時の原因特定用トレーサは以下の組み合わせが最も実践的である。

| ツール / 一次情報URL | 主な用途・ライセンス | Windows × `clang-cl` での実装ポイントと注意点 |
| :--- | :--- | :--- |
| **HdrHistogram_c**<br>`https://github.com/HdrHistogram/HdrHistogram_c` | **常時レイテンシ分位点集計（必須）**<br>（CMake対応、v0.12.1活発） | 事前確保した固定メモリ上でナノ秒単位の計測値をO(1)記録し、正確な**p50 / p95 / p99 / p99.9 / max**を算出可能。TypeScript UIへのリアルタイム統計配信の中核として使用する。 |
| **Perfetto C SDK**<br>`https://github.com/google/perfetto`<br>`https://perfetto.dev/docs/instrumentation/choosing-an-sdk` | **マルチホップE2Eタイムライン＆SQL解析**<br>（`perfetto_c.h` / `perfetto_c.cc`） | **【重要動向】** 従来のC++ SDK（`perfetto.h`/`.cc`）はメンテナンスモード（新機能予定なし）へ移行し、2026年時点ではC ABIベースの**C SDK（`libperfetto_c` / `PERFETTO_TE` / `PERFETTO_TE_SCOPED`）**が新規C/C++開発の公式推奨となっている 。Windows上でもC++17としてClangで問題なくコンパイルでき（Perfetto開発陣自身のWindowsビルドもClangを使用）、`correlation_id`やnamed-scope flowsでプロトコル変換ホップ間の遅延を跨いで可視化・PerfettoSQL集計できる 。 |
| **Tracy Profiler**<br>`https://github.com/wolfpld/tracy` | **関数/ロック/メモリ割当の深掘り**<br>BSD-3-Clause | CMakeで`Tracy::TracyClient`をリンクし、定常ベンチマークへの干渉を避けるため接続時のみ記録を開始する**`-DTRACY_ON_DEMAND`**を有効化する 。Windows GUI（`Tracy.exe`）のほかCLIの`tracy-capture`と`tracy-csvexport`による自動CSV抽出が可能（クライアントとツールのバージョン完全一致が必須） 。 |
| **Windows ETW**<br>(`<TraceLoggingProvider.h>`) | **OSカーネル割込・`msquic`相関解析**<br>Windows SDK標準 | 外部依存なしでOSスケジューラや`msquic`標準のETWログと同一時間軸で解析可能 。**`clang-cl`での罠**: `<TraceLoggingProvider.h>`は必ず`<Windows.h>`の後にインクルードする必要があり、`clang-format`の自動ソートで順序が逆転するとビルドが壊れるためフォーマット保護コメントを入れること 。 |

### 4.3 計測結果をTypeScript製UIへ非干渉で渡す実践的連携アーキテクチャ

C/C++計測エンジンからTypeScript製UI（Vite + React/Vue等のブラウザアプリ、またはTauri/Electron）へ計測値を渡す際、**プロトコル送受信を行うクリティカルパス（Hot Path）上でJSONシリアライズやWebSocket送信を行ってはならない**。UI配信用のメモリアロケーションやソケットI/O自体がテールレイテンシ（p99）を悪化させるため、C++プロセス内部を以下の3ステージに分離する構成を推奨する。

第1ステージ（Hot Path送受信スレッド）では、各ホップ（例: `CAN受信` → `ISO-TP再構成` → `DoIP中継` → `SOVD応答`）の通過時に`steady_clock::now()`のタイムスタンプと相関IDを固定長の**Lock-Freeリングバッファ**へ書き込むだけで即座に通信処理へ復帰する。第2ステージ（低優先度のAggregatorスレッド、100〜250 ms周期）では、リングバッファからイベントをバッチ回収して全体およびホップ別の`HdrHistogram_c`を更新し、同時にOS標準APIから自プロセスのCPU使用率と物理メモリ使用量（Working Set / RSS）を取得して定期メトリクス構造体を生成する 。

第3ステージ（TypeScript UI通信・成果物出力層）では、Windows/Linux両対応・vcpkg収録済みでCMake統合やWindows DLL/MinGW修正も継続されている軽量WebSocket/HTTPライブラリ**`IXWebSocket`（`https://github.com/machinezone/IXWebSocket`, v13.0.0）** （または`sovd-toolkit`と同様にREST + Server-Sent Events構成を採るならシングルヘッダの`cpp-httplib` ）と、高速C++ JSONライブラリ**`glaze`（`https://github.com/stephenberry/glaze`）**または`nlohmann/json`を使用する 。Aggregatorスレッドから100〜250 ms間隔で、スループット、全体およびホップ別レイテンシ（p50 / p95 / p99 / p99.9 / max）、ジッタ指標、CPU・メモリ推移を含むJSONスナップショットをWebSocketでTypeScript UIへPush配信し、逆方向のWebSocketメッセージ（またはREST API）で実験シナリオの開始・停止や擬似遅延・パケットロス率の動的変更を受け付ける 。さらに各実験ランの終了時に、集計サマリJSONとあわせてPerfettoトレースファイル（`.pftrace`）およびWiresharkキャプチャファイル（`.pcapng`）を出力ディレクトリへ保存し、TypeScript UI上の異常スパイク箇所から該当ランのトレースファイルを直接開ける導線を用意することで、定量ベンチマーク比較と原因深掘りを単一ワークフローに統合できる 。

---

## 5. 初版リポジトリ構築と将来Ubuntu拡張に向けた実装ステップ

1. **ツールチェーンとvcpkg分離ビルドの構築**: Visual Studio 2022 Build Tools（MSVC + Clangコンポーネント）、CMake 3.22以上、Ninja、vcpkgマニフェストモード（`vcpkg.json`）をセットアップする。vcpkgの外部パッケージは標準の`x64-windows`トリプレットでビルド・キャッシュさせ、`CMakePresets.json`により自前ターゲットのみ`clang-cl`（`/EHsc /utf-8 /W4`）でコンパイルする構成を固める 。
2. **計測ランタイム・UI連携・仮想バス抽象層の先行実装**: プロトコル統合に入る前に、`SetProcessInformation`（`PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION`解除）＋`timeBeginPeriod(1)`＋QPC診断を備えたヘッドレス計測ランタイム、Lock-Freeキュー＋`HdrHistogram_c`＋Perfetto C SDK（`perfetto_c.h`/`.cc`）＋`IXWebSocket`によるTypeScript UIテレメトリ配信基盤、および`LINKTYPE_CAN_SOCKETCAN`形式の`.pcapng`出力と論理アービトレーション・障害注入機能を備えた仮想CAN FDブローカー（`ICanTransport`）を実装する 。
3. **依存の軽いC/C++プロトコルから重量級ミドルウェアへの段階的統合**: 最初に外部依存のない`driftregion/iso14229`（v0.10.1以降、内蔵`isotp-c`）＋自前最小DoIPトランスポート層、`vectorgrp/XCPlite`、`COVESA/Open1722`（AVTP over UDP / ACF-CAN）＋SecOC CMACフィルタ、`OpenCyphal/libcanard`を組み込んで単体動作とWiresharkデコードを確立する 。続いてvcpkg経由で`Cyclone DDS`、`Paho MQTT C++`（`PAHO_MQTTPP_IMPORTS`付与）、`ngtcp2` + `nghttp3`、`gRPC C++`を、公式`windows-msvc`プリビルド経由で`zenoh-c` + `zenoh-cpp`を、サブモジュール経由で`COVESA/vsomeip`および`sovd-toolkit`ベースのSOVDアダプタを統合し、マルチプロトコルE2Eシナリオを完成させる 。
4. **Ubuntu / WSL2フォーク時のバックエンド差し替えとOS間比較実験**: フォーク後は上位のシナリオ・計測・UI連携コードを無変更のまま維持し、`ICanTransport`にLinux `SocketCAN (vcan0)`バックエンド（WSL2の場合はCAN有効化カスタムカーネル適用）を、ネットワーク障害注入に`tc netem`制御を追加する 。これにより、Windows版`vsomeip`（`BOOST_ASIO_DISABLE_IOCP`制限下）とLinux版`vsomeip`（`epoll`＋UNIXドメインソケット）、あるいはWindows上のDDS（UDPのみ）とLinux上のDDS（Iceoryx共有メモリ有効時）のOSアーキテクチャ間レイテンシ差そのものを定量比較する高度な実験基盤として発展させることができる 。
