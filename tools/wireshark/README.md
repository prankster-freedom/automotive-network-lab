# Wireshark 補助ディセクタ（SecOC 実験プロファイル）

対応要求: `FR-016` / 関連プロトコル: [`protocols/secoc_pqc/README.md`](../../protocols/secoc_pqc/README.md)

## 1. 概要

Wireshark 標準 dissector には AUTOSAR SecOC の実験プロファイル固有レイアウト（Truncated Freshness Value + Truncated CMAC）の自動分解が含まれません。  
本フォルダの [`anl_secoc_dissector.lua`](anl_secoc_dissector.lua) は、`automotive-network-lab` が出力する `.pcapng`（`LINKTYPE_CAN_SOCKETCAN`）上の SecOC Secured I-PDU を分解表示するためのクリーンルーム実装（非 GPL）補助スクリプトです。

| フィールド                   | 長さ    | 説明                                                        |
| :--------------------------- | :------ | :---------------------------------------------------------- |
| Authentic I-PDU Payload      | 可変    | 元の車載信号ペイロード（末尾 5 B を除いた先頭領域）         |
| Truncated Freshness Value    | 2 bytes | リプレイ攻撃防止用フレッシュネス値下位 16 bit（Big-Endian） |
| Truncated CMAC Authenticator | 3 bytes | OpenSSL 3.5 AES-128-CMAC の先頭 24 bit 認証タグ             |

## 2. 導入・確認手順

### 2.1 Wireshark GUI での利用（Windows）

1. `anl_secoc_dissector.lua` を `%APPDATA%\Wireshark\plugins\` へコピーする。
2. Wireshark を起動（または `Ctrl+Shift+L` で Lua プラグインを再読込）し、`work/runs/<run-id>/capture.pcapng` を開く。
3. パケット詳細ペインの `ANL SecOC Secured I-PDU` ノードで `anl_secoc.fv_truncated` / `anl_secoc.mac_truncated` を確認する。

### 2.2 `tshark` でのワンショット検証（インストール不要）

```powershell
tshark -X lua_script:tools/wireshark/anl_secoc_dissector.lua -r work/runs/secoc_run/capture.pcapng -Y "anl_secoc" -V
```

## 3. 外部 GPL / LGPL ツールに関する注意（`NFR-007`）

`zenoh-dissector` や `wireshark-xcp-dissector` などの GPL / LGPL 外部ディセクタはリポジトリへ同梱しません。必要に応じて利用者が公式配布元から個別導入してください。
