# リリースノート

## 0.2.0（2027-01-01）

- feat: COVESA VSS（Kuksa.val v2 互換）gRPC Databroker および Virtualized AAOS Vehicle HAL（Remote gRPC / IN-PROC AIDL 模擬）の単体リファレンス実装、4 種図解リファレンス、および E2E 比較シナリオ 2 種を追加しました
- feat: ヘッドレス計測エンジンおよび単体プロトコル実行 CLI にバージョン表示オプション（`--version` / `-V`）を追加しました
- fix: Web ワークベンチ UI において、リアルタイム計測中の操作状態（フォーカス・スライダ操作・系列表示切替）の維持、実行中の開始条件ロック、単一サンプル受信時のグラフ描画、大遅延時の表示単位（`µs` / `ms`）自動統一、ジッタ注入・副統計表示・過去ラン成果物の参照とパスコピー・再接続導線、およびタブレット・モバイル幅でのレスポンシブ表示を改善しました

## 0.1.0（2027-01-01）

- feat: CAN/FD/XL・UDS/DoCAN・DoIP・SOME/IP・IEEE 1722 ACF・Fast DDS・Zenoh・ASAM SOVD/SOVD2UDS・XCP・SecOC/PQC・HTTP/3 (QUIC)・VSS/uProtocol/MQTT 5.0 の単体リファレンス実装および 4 種図解リファレンスを追加しました
- feat: 6 境界遅延計測・Platform Profile 模擬・動的障害注入・構成差し替え差分比較・全 6 種の標準ベンチマークシナリオに対応したヘッドレス E2E 計測エンジンおよび Web ワークベンチ UI を追加しました
- feat: Wireshark（`.pcapng`）・Perfetto UI（`.pftrace`）・JSON/CSV 向けの計測アーティファクト出力機能を追加しました
