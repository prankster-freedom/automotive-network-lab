# テスト仕様書一覧

`automotive-network-lab` の L0〜L4 テスト仕様書目次（方針は [`doc/ADS.md`](../ADS.md) 6 章・7 章を参照）。

## feature 略号一覧

| 略号   | 対象領域                                         | 仕様書                                     |
| :----- | :----------------------------------------------- | :----------------------------------------- |
| `CORE` | コア基盤（時計・エンベロープ・アリーナ）         | [`core-foundation.md`](core-foundation.md) |
| `HAL`  | 仮想トランスポート・障害注入・`.pcapng`          | [`core-foundation.md`](core-foundation.md) |
| `PLAT` | Platform Profile 4 段フック・7 プリセット        | [`core-foundation.md`](core-foundation.md) |
| `PROF` | Ring Buffer・`HdrHistogram_c`・JSON/CSV/Perfetto | [`core-foundation.md`](core-foundation.md) |
