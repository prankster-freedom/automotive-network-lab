# テスト仕様書一覧

`automotive-network-lab` の L0〜L4 テスト仕様書目次（方針は [`doc/ADS.md`](../ADS.md) 6 章・7 章を参照）。

## feature 略号一覧

| 略号     | 対象領域                                                | 仕様書                                       |
| :------- | :------------------------------------------------------ | :------------------------------------------- |
| `CORE`   | コア基盤（時計・エンベロープ・アリーナ）                | [`core-foundation.md`](core-foundation.md)   |
| `HAL`    | 仮想トランスポート・障害注入・`.pcapng`                 | [`core-foundation.md`](core-foundation.md)   |
| `PLAT`   | Platform Profile 4 段フック・7 プリセット               | [`core-foundation.md`](core-foundation.md)   |
| `PROF`   | Ring Buffer・`HdrHistogram_c`・JSON/CSV/Perfetto        | [`core-foundation.md`](core-foundation.md)   |
| `GW`     | プロトコルレジストリ・設定解析・ルーター                | [`tier1-protocols.md`](tier1-protocols.md)   |
| `PROTO1` | Tier 1 プロトコル（CAN/UDS/DoIP・SOME/IP・Open1722）    | [`tier1-protocols.md`](tier1-protocols.md)   |
| `CTRL`   | E2E シナリオ・REST/WS 制御サーバー・差分比較・CLI       | [`e2e-workbench-ui.md`](e2e-workbench-ui.md) |
| `UI`     | TypeScript 制御・可視化 UI・Playwright L3               | [`e2e-workbench-ui.md`](e2e-workbench-ui.md) |
| `PROTO2` | Tier 2 プロトコル（Fast DDS・Zenoh・SOVD2UDS・XCPlite） | [`tier2-soa-diag-xcp.md`](tier2-soa-diag-xcp.md) |
| `PROTO3` | Tier 3 プロトコル（SecOC/PQC・HTTP/3 QUIC・VSS/uProtocol/MQTT5・gRPC/vHAL・バスモデル） | [`tier3-sec-v2c.md`](tier3-sec-v2c.md) |
