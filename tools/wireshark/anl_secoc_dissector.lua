-- automotive-network-lab SecOC 補助 Wireshark Lua ディセクタ（FR-016）
-- クリーンルーム実装（GPL / 外部コード非流用）。
-- 実験プロファイル既定フォーマット:
--   CAN / CAN FD / CAN XL ペイロード末尾に
--   [Truncated Freshness Value (2 bytes, big-endian)] + [Truncated CMAC (3 bytes = 24-bit)]
--   を付加した SecOC Secured I-PDU を分解表示する。

local secoc_proto = Proto("anl_secoc", "ANL SecOC Secured I-PDU (Experimental)")

local f_authentic = ProtoField.bytes("anl_secoc.authentic_payload", "Authentic I-PDU Payload")
local f_fv_trunc = ProtoField.uint16("anl_secoc.fv_truncated", "Truncated Freshness Value (16-bit)", base.HEX)
local f_mac_trunc = ProtoField.bytes("anl_secoc.mac_truncated", "Truncated CMAC Authenticator (24-bit)")
local f_overhead = ProtoField.uint32("anl_secoc.overhead_bytes", "SecOC Overhead (Bytes)", base.DEC)

secoc_proto.fields = { f_authentic, f_fv_trunc, f_mac_trunc, f_overhead }

local FV_LEN = 2
local MAC_LEN = 3
local TRAILER_LEN = FV_LEN + MAC_LEN

function secoc_proto.dissector(buffer, pinfo, tree)
  local length = buffer:len()
  if length <= TRAILER_LEN then
    return
  end

  local payload_len = length - TRAILER_LEN
  local subtree = tree:add(secoc_proto, buffer(), "ANL SecOC Secured I-PDU")
  subtree:add(f_authentic, buffer(0, payload_len))
  local fv_val = buffer(payload_len, FV_LEN):uint()
  subtree:add(f_fv_trunc, buffer(payload_len, FV_LEN))
  subtree:add(f_mac_trunc, buffer(payload_len + FV_LEN, MAC_LEN))
  subtree:add(f_overhead, TRAILER_LEN)

  pinfo.cols.info:append(string.format(" [SecOC FV=0x%04X MAC=%s]", fv_val, tostring(buffer(payload_len + FV_LEN, MAC_LEN):bytes())))
end

-- SocketCAN ペイロードへの post-dissector 登録（全 CAN/FD フレームに非破壊で補助情報付与）
register_postdissector(secoc_proto)
