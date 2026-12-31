#include "adapters/someip_avtp/avtp_acf_codec.hpp"

#include <cstring>

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4200)
#endif
extern "C" {
#include <avtp/CommonHeader.h>
#include <avtp/Defines.h>
#include <avtp/Udp.h>
#include <avtp/acf/AcfCommon.h>
#include <avtp/acf/Can.h>
#include <avtp/acf/CanXl.h>
#include <avtp/acf/Ntscf.h>
#include <avtp/acf/Tscf.h>
}
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace anl::adapters::someip_avtp {

namespace {

inline std::size_t AlignTo4(std::size_t n) noexcept { return (n + 3U) & ~std::size_t{3U}; }

inline std::size_t EncodeOneCanAcf(const anl::transport::CanFrame& frame,
                                   std::span<std::byte> out) noexcept {
  if (frame.format == anl::transport::CanFormat::kXl) {
    const std::size_t padded_payload = AlignTo4(frame.length);
    const std::size_t total = AVTP_CANXL_HEADER_LEN + padded_payload;
    if (out.size() < total) {
      return 0;
    }
    std::memset(out.data(), 0, total);
    auto* pdu = reinterpret_cast<Avtp_CanXl_t*>(out.data());
    Avtp_CanXl_Init(pdu);
    Avtp_CanXl_SetPriorityId(pdu, static_cast<uint16_t>(frame.can_id & 0x7FFU));
    Avtp_CanXl_SetVcid(pdu, frame.vcid);
    Avtp_CanXl_SetSdt(pdu, frame.sdt);
    Avtp_CanXl_SetSec(pdu, frame.sec);
    Avtp_CanXl_SetAcceptanceField(pdu, frame.acceptance_field);
    Avtp_CanXl_SetMtv(pdu, true);
    Avtp_CanXl_SetMessageTimestamp(pdu, frame.timestamps.t0_proto_tx_ns);
    if (frame.length > 0) {
      Avtp_CanXl_SetPayload(
          pdu, reinterpret_cast<uint8_t*>(const_cast<std::byte*>(frame.data.data())), frame.length);
    } else {
      Avtp_CanXl_SetPayloadLength(pdu, 0);
    }
    const auto pad = static_cast<uint8_t>(padded_payload - frame.length);
    Avtp_CanXl_SetPad(pdu, pad);
    Avtp_AcfCommon_SetAcfMsgLength(reinterpret_cast<Avtp_AcfCommon_t*>(pdu),
                                   static_cast<uint16_t>(total / AVTP_QUADLET_SIZE));
    return total;
  }

  const std::size_t padded_payload = AlignTo4(frame.length);
  const std::size_t total = AVTP_CAN_HEADER_LEN + padded_payload;
  if (out.size() < total) {
    return 0;
  }
  std::memset(out.data(), 0, total);
  auto* pdu = reinterpret_cast<Avtp_Can_t*>(out.data());
  Avtp_Can_Init(pdu);
  Avtp_Can_SetCanIdentifier(pdu, frame.can_id);
  Avtp_Can_SetEff(pdu, frame.is_extended_id);
  Avtp_Can_SetRtr(pdu, frame.is_remote_request);
  Avtp_Can_SetFdf(pdu, frame.format == anl::transport::CanFormat::kFd);
  Avtp_Can_SetBrs(pdu, frame.brs);
  Avtp_Can_SetEsi(pdu, frame.esi);
  Avtp_Can_SetMtv(pdu, true);
  Avtp_Can_SetMessageTimestamp(pdu, frame.timestamps.t0_proto_tx_ns);
  if (frame.length > 0) {
    Avtp_Can_SetPayload(pdu, reinterpret_cast<uint8_t*>(const_cast<std::byte*>(frame.data.data())),
                        frame.length);
  } else {
    Avtp_Can_SetPayloadLength(pdu, 0);
  }
  const auto pad = static_cast<uint8_t>(padded_payload - frame.length);
  Avtp_Can_SetPad(pdu, pad);
  Avtp_AcfCommon_SetAcfMsgLength(reinterpret_cast<Avtp_AcfCommon_t*>(pdu),
                                 static_cast<uint16_t>(total / AVTP_QUADLET_SIZE));
  return total;
}

inline AvtpDecodeStatus DecodeOneCanAcf(std::span<const std::byte> acf, std::size_t& consumed,
                                        anl::transport::CanFrame& out_frame) noexcept {
  if (acf.size() < AVTP_ACF_COMMON_HEADER_LEN) {
    return AvtpDecodeStatus::kTruncated;
  }
  const auto* common = reinterpret_cast<const Avtp_AcfCommon_t*>(acf.data());
  const uint8_t msg_type = Avtp_AcfCommon_GetAcfMsgType(common);
  const std::size_t msg_bytes = Avtp_AcfCommon_GetAcfMsgLengthInBytes(common);
  if (msg_bytes == 0 || msg_bytes > acf.size() || (msg_bytes % AVTP_QUADLET_SIZE) != 0) {
    return AvtpDecodeStatus::kInvalidLength;
  }

  out_frame = {};
  if (msg_type == AVTP_ACF_TYPE_CAN) {
    if (msg_bytes < AVTP_CAN_HEADER_LEN) {
      return AvtpDecodeStatus::kInvalidLength;
    }
    const auto* pdu = reinterpret_cast<const Avtp_Can_t*>(acf.data());
    const uint8_t pad = Avtp_Can_GetPad(pdu);
    const std::size_t raw_payload = msg_bytes - AVTP_CAN_HEADER_LEN;
    if (pad > raw_payload || (raw_payload - pad) > anl::transport::kCanFdMaxPayload) {
      return AvtpDecodeStatus::kInvalidLength;
    }
    const std::size_t payload_len = raw_payload - pad;
    out_frame.format =
        Avtp_Can_IsFdf(pdu) ? anl::transport::CanFormat::kFd : anl::transport::CanFormat::kClassic;
    out_frame.can_id = Avtp_Can_GetCanIdentifier(pdu);
    out_frame.is_extended_id = Avtp_Can_IsEff(pdu);
    out_frame.is_remote_request = Avtp_Can_IsRtr(pdu);
    out_frame.brs = Avtp_Can_IsBrs(pdu);
    out_frame.esi = Avtp_Can_IsEsi(pdu);
    out_frame.length = static_cast<uint16_t>(payload_len);
    out_frame.timestamps.t0_proto_tx_ns = Avtp_Can_GetMessageTimestamp(pdu);
    if (payload_len > 0) {
      std::memcpy(out_frame.data.data(), Avtp_Can_GetPayload(pdu), payload_len);
    }
    consumed = msg_bytes;
    return AvtpDecodeStatus::kOk;
  }

  if (msg_type == AVTP_ACF_TYPE_CAN_XL) {
    if (msg_bytes < AVTP_CANXL_HEADER_LEN) {
      return AvtpDecodeStatus::kInvalidLength;
    }
    const auto* pdu = reinterpret_cast<const Avtp_CanXl_t*>(acf.data());
    const uint8_t pad = Avtp_CanXl_GetPad(pdu);
    const std::size_t raw_payload = msg_bytes - AVTP_CANXL_HEADER_LEN;
    if (pad > raw_payload || (raw_payload - pad) > anl::transport::kCanXlMaxPayload) {
      return AvtpDecodeStatus::kInvalidLength;
    }
    const std::size_t payload_len = raw_payload - pad;
    out_frame.format = anl::transport::CanFormat::kXl;
    out_frame.can_id = Avtp_CanXl_GetPriorityId(pdu);
    out_frame.vcid = Avtp_CanXl_GetVcid(pdu);
    out_frame.sdt = Avtp_CanXl_GetSdt(pdu);
    out_frame.sec = Avtp_CanXl_IsSec(pdu);
    out_frame.acceptance_field = Avtp_CanXl_GetAcceptanceField(pdu);
    out_frame.length = static_cast<uint16_t>(payload_len);
    out_frame.timestamps.t0_proto_tx_ns = Avtp_CanXl_GetMessageTimestamp(pdu);
    if (payload_len > 0) {
      std::memcpy(out_frame.data.data(), Avtp_CanXl_GetPayload(pdu), payload_len);
    }
    consumed = msg_bytes;
    return AvtpDecodeStatus::kOk;
  }

  return AvtpDecodeStatus::kUnsupportedAcfType;
}

}  // namespace

std::size_t EncodeAvtpUdpAcfPacket(const AvtpUdpEnvelope& env,
                                   std::span<std::byte> out_buf) noexcept {
  const std::size_t cf_hdr_len =
      (env.mode == AvtpStreamMode::kNtscf) ? AVTP_NTSCF_HEADER_LEN_V0 : AVTP_TSCF_HEADER_LEN_V0;
  if (out_buf.size() < AVTP_UDP_HEADER_LEN + cf_hdr_len) {
    return 0;
  }

  std::size_t offset = AVTP_UDP_HEADER_LEN + cf_hdr_len;
  for (const auto& frame : env.can_frames) {
    const std::size_t written = EncodeOneCanAcf(frame, out_buf.subspan(offset));
    if (written == 0) {
      return 0;
    }
    offset += written;
  }

  const std::size_t payload_len = offset - (AVTP_UDP_HEADER_LEN + cf_hdr_len);
  if (payload_len > 0xFFFFU) {
    return 0;
  }

  auto* udp = reinterpret_cast<Avtp_Udp_t*>(out_buf.data());
  Avtp_Udp_Init(udp);
  Avtp_Udp_SetEncapsulationSeqNo(udp, env.encapsulation_seq_no);

  std::byte* cf_ptr = out_buf.data() + AVTP_UDP_HEADER_LEN;
  if (env.mode == AvtpStreamMode::kNtscf) {
    auto* ntscf = reinterpret_cast<Avtp_NtscfV0_t*>(cf_ptr);
    Avtp_Ntscf_InitV0(ntscf);
    Avtp_Ntscf_SetSv_V0(ntscf, true);
    Avtp_Ntscf_SetSequenceNum_V0(ntscf, env.avtp_sequence_num);
    Avtp_Ntscf_SetStreamId_V0(ntscf, env.stream_id);
    Avtp_Ntscf_SetNtscfDataLength_V0(ntscf, static_cast<uint16_t>(payload_len));
  } else {
    auto* tscf = reinterpret_cast<Avtp_TscfV0_t*>(cf_ptr);
    Avtp_Tscf_InitV0(tscf);
    Avtp_Tscf_SetSv_V0(tscf, true);
    Avtp_Tscf_SetTv_V0(tscf, true);
    Avtp_Tscf_SetSequenceNum_V0(tscf, env.avtp_sequence_num);
    Avtp_Tscf_SetStreamId_V0(tscf, env.stream_id);
    Avtp_Tscf_SetAvtpTimestamp_V0(tscf, env.avtp_timestamp_ns & 0xFFFFFFFFULL);
    Avtp_Tscf_SetStreamDataLength_V0(tscf, static_cast<uint16_t>(payload_len));
  }

  return offset;
}

AvtpDecodeStatus DecodeAvtpUdpAcfPacket(std::span<const std::byte> in_buf,
                                        AvtpUdpEnvelope& out_env) {
  if (in_buf.size() < AVTP_UDP_HEADER_LEN + AVTPDU_COMMON_LEN) {
    return AvtpDecodeStatus::kTruncated;
  }

  out_env = {};
  const auto* udp = reinterpret_cast<const Avtp_Udp_t*>(in_buf.data());
  out_env.encapsulation_seq_no = Avtp_Udp_GetEncapsulationSeqNo(udp);

  const std::span<const std::byte> avtp_buf = in_buf.subspan(AVTP_UDP_HEADER_LEN);
  const auto* common = reinterpret_cast<const Avtp_CommonHeader_t*>(avtp_buf.data());
  const uint8_t subtype = Avtp_CommonHeader_GetSubtype(common);

  std::size_t cf_hdr_len = 0;
  std::size_t data_len = 0;
  if (subtype == AVTP_SUBTYPE_NTSCF) {
    if (avtp_buf.size() < AVTP_NTSCF_HEADER_LEN_V0) {
      return AvtpDecodeStatus::kTruncated;
    }
    const auto* ntscf = reinterpret_cast<const Avtp_NtscfV0_t*>(avtp_buf.data());
    out_env.mode = AvtpStreamMode::kNtscf;
    out_env.avtp_sequence_num = Avtp_Ntscf_GetSequenceNumLsb_V0(ntscf);
    out_env.stream_id = Avtp_Ntscf_GetStreamId_V0(ntscf);
    cf_hdr_len = AVTP_NTSCF_HEADER_LEN_V0;
    data_len = Avtp_Ntscf_GetNtscfDataLength_V0(ntscf);
  } else if (subtype == AVTP_SUBTYPE_TSCF) {
    if (avtp_buf.size() < AVTP_TSCF_HEADER_LEN_V0) {
      return AvtpDecodeStatus::kTruncated;
    }
    const auto* tscf = reinterpret_cast<const Avtp_TscfV0_t*>(avtp_buf.data());
    out_env.mode = AvtpStreamMode::kTscf;
    out_env.avtp_sequence_num = Avtp_Tscf_GetSequenceNumLsb_V0(tscf);
    out_env.stream_id = Avtp_Tscf_GetStreamId_V0(tscf);
    out_env.avtp_timestamp_ns = Avtp_Tscf_GetAvtpTimestamp_V0(tscf);
    cf_hdr_len = AVTP_TSCF_HEADER_LEN_V0;
    data_len = Avtp_Tscf_GetStreamDataLength_V0(tscf);
  } else {
    return AvtpDecodeStatus::kInvalidSubtype;
  }

  if (avtp_buf.size() < cf_hdr_len + data_len) {
    return AvtpDecodeStatus::kTruncated;
  }

  std::span<const std::byte> rem = avtp_buf.subspan(cf_hdr_len, data_len);
  while (!rem.empty()) {
    std::size_t consumed = 0;
    anl::transport::CanFrame frame;
    const AvtpDecodeStatus st = DecodeOneCanAcf(rem, consumed, frame);
    if (st != AvtpDecodeStatus::kOk) {
      return st;
    }
    out_env.can_frames.push_back(frame);
    rem = rem.subspan(consumed);
  }

  return AvtpDecodeStatus::kOk;
}

}  // namespace anl::adapters::someip_avtp
