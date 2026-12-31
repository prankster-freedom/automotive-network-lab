#include "adapters/can_uds_doip/doip_codec.hpp"

#include <cstring>

namespace anl::adapters::can_uds_doip {

namespace {

inline void WriteBe16(std::byte* p, uint16_t v) noexcept {
  p[0] = static_cast<std::byte>((v >> 8) & 0xFFU);
  p[1] = static_cast<std::byte>(v & 0xFFU);
}

inline void WriteBe32(std::byte* p, uint32_t v) noexcept {
  p[0] = static_cast<std::byte>((v >> 24) & 0xFFU);
  p[1] = static_cast<std::byte>((v >> 16) & 0xFFU);
  p[2] = static_cast<std::byte>((v >> 8) & 0xFFU);
  p[3] = static_cast<std::byte>(v & 0xFFU);
}

inline uint16_t ReadBe16(const std::byte* p) noexcept {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]));
}

inline uint32_t ReadBe32(const std::byte* p) noexcept {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

inline bool IsKnownPayloadType(uint16_t type) noexcept {
  switch (static_cast<DoipPayloadType>(type)) {
    case DoipPayloadType::kGenericHeaderNack:
    case DoipPayloadType::kVehicleIdRequest:
    case DoipPayloadType::kVehicleAnnouncement:
    case DoipPayloadType::kRoutingActivationRequest:
    case DoipPayloadType::kRoutingActivationResponse:
    case DoipPayloadType::kDiagnosticMessage:
    case DoipPayloadType::kDiagnosticMessagePosAck:
    case DoipPayloadType::kDiagnosticMessageNegAck:
      return true;
  }
  return false;
}

}  // namespace

std::size_t EncodeDoipHeader(uint8_t version, DoipPayloadType type, uint32_t payload_length,
                             std::span<std::byte> out_buf) noexcept {
  if (out_buf.size() < kDoipHeaderSize) {
    return 0;
  }
  out_buf[0] = static_cast<std::byte>(version);
  out_buf[1] = static_cast<std::byte>(static_cast<uint8_t>(~version));
  WriteBe16(out_buf.data() + 2, static_cast<uint16_t>(type));
  WriteBe32(out_buf.data() + 4, payload_length);
  return kDoipHeaderSize;
}

DoipDecodeStatus DecodeDoipHeader(std::span<const std::byte> buf, DoipHeader& out_hdr) noexcept {
  if (buf.size() < kDoipHeaderSize) {
    return DoipDecodeStatus::kIncomplete;
  }
  const uint8_t ver = static_cast<uint8_t>(buf[0]);
  const uint8_t inv = static_cast<uint8_t>(buf[1]);
  if (static_cast<uint8_t>(ver ^ inv) != 0xFFU ||
      (ver != kDoipVersion2019 && ver != kDoipVersion2025 && ver != kDoipVersionDefaultRequest)) {
    return DoipDecodeStatus::kInvalidHeaderPattern;
  }
  const uint16_t type = ReadBe16(buf.data() + 2);
  const uint32_t len = ReadBe32(buf.data() + 4);
  if (!IsKnownPayloadType(type)) {
    return DoipDecodeStatus::kUnknownPayloadType;
  }
  if (len > kDoipMaxDiagnosticPayload) {
    return DoipDecodeStatus::kMessageTooLarge;
  }
  out_hdr.protocol_version = ver;
  out_hdr.inverse_version = inv;
  out_hdr.payload_type = type;
  out_hdr.payload_length = len;
  return DoipDecodeStatus::kOk;
}

std::size_t EncodeHeaderNack(DoipHeaderNackCode code, std::span<std::byte> out_buf) noexcept {
  if (out_buf.size() < kDoipHeaderSize + 1) {
    return 0;
  }
  (void)EncodeDoipHeader(kDoipVersion2025, DoipPayloadType::kGenericHeaderNack, 1, out_buf);
  out_buf[kDoipHeaderSize] = static_cast<std::byte>(code);
  return kDoipHeaderSize + 1;
}

std::size_t EncodeVehicleIdRequest(std::span<std::byte> out_buf) noexcept {
  return EncodeDoipHeader(kDoipVersionDefaultRequest, DoipPayloadType::kVehicleIdRequest, 0,
                          out_buf);
}

std::size_t EncodeVehicleAnnouncement(const VehicleAnnouncement& msg,
                                      std::span<std::byte> out_buf) noexcept {
  constexpr uint32_t kPayloadLen = 32;  // VIN(17) + LA(2) + EID(6) + GID(6) + Action(1)
  if (out_buf.size() < kDoipHeaderSize + kPayloadLen) {
    return 0;
  }
  (void)EncodeDoipHeader(kDoipVersion2025, DoipPayloadType::kVehicleAnnouncement, kPayloadLen,
                         out_buf);
  std::byte* p = out_buf.data() + kDoipHeaderSize;
  std::memcpy(p, msg.vin.data(), msg.vin.size());
  WriteBe16(p + 17, msg.logical_address);
  std::memcpy(p + 19, msg.eid.data(), msg.eid.size());
  std::memcpy(p + 25, msg.gid.data(), msg.gid.size());
  p[31] = static_cast<std::byte>(msg.further_action);
  return kDoipHeaderSize + kPayloadLen;
}

DoipDecodeStatus DecodeVehicleAnnouncement(std::span<const std::byte> payload,
                                           VehicleAnnouncement& out_msg) noexcept {
  if (payload.size() != 32 && payload.size() != 33) {
    return DoipDecodeStatus::kInvalidPayloadLength;
  }
  std::memcpy(out_msg.vin.data(), payload.data(), 17);
  out_msg.logical_address = ReadBe16(payload.data() + 17);
  std::memcpy(out_msg.eid.data(), payload.data() + 19, 6);
  std::memcpy(out_msg.gid.data(), payload.data() + 25, 6);
  out_msg.further_action = static_cast<uint8_t>(payload[31]);
  return DoipDecodeStatus::kOk;
}

std::size_t EncodeRoutingActivationRequest(const RoutingActivationRequest& req,
                                           std::span<std::byte> out_buf) noexcept {
  constexpr uint32_t kPayloadLen = 7;  // SA(2) + ActivationType(1) + Reserved(4)
  if (out_buf.size() < kDoipHeaderSize + kPayloadLen) {
    return 0;
  }
  (void)EncodeDoipHeader(kDoipVersion2025, DoipPayloadType::kRoutingActivationRequest, kPayloadLen,
                         out_buf);
  std::byte* p = out_buf.data() + kDoipHeaderSize;
  WriteBe16(p, req.source_address);
  p[2] = static_cast<std::byte>(req.activation_type);
  WriteBe32(p + 3, req.reserved);
  return kDoipHeaderSize + kPayloadLen;
}

DoipDecodeStatus DecodeRoutingActivationRequest(std::span<const std::byte> payload,
                                                RoutingActivationRequest& out_req) noexcept {
  if (payload.size() != 7 && payload.size() != 11) {
    return DoipDecodeStatus::kInvalidPayloadLength;
  }
  out_req.source_address = ReadBe16(payload.data());
  out_req.activation_type = static_cast<uint8_t>(payload[2]);
  out_req.reserved = ReadBe32(payload.data() + 3);
  return DoipDecodeStatus::kOk;
}

std::size_t EncodeRoutingActivationResponse(const RoutingActivationResponse& resp,
                                            std::span<std::byte> out_buf) noexcept {
  constexpr uint32_t kPayloadLen = 9;  // TesterSA(2)+EntityLA(2)+Code(1)+Reserved(4)
  if (out_buf.size() < kDoipHeaderSize + kPayloadLen) {
    return 0;
  }
  (void)EncodeDoipHeader(kDoipVersion2025, DoipPayloadType::kRoutingActivationResponse, kPayloadLen,
                         out_buf);
  std::byte* p = out_buf.data() + kDoipHeaderSize;
  WriteBe16(p, resp.tester_logical_address);
  WriteBe16(p + 2, resp.entity_logical_address);
  p[4] = static_cast<std::byte>(resp.response_code);
  WriteBe32(p + 5, resp.reserved);
  return kDoipHeaderSize + kPayloadLen;
}

DoipDecodeStatus DecodeRoutingActivationResponse(std::span<const std::byte> payload,
                                                 RoutingActivationResponse& out_resp) noexcept {
  if (payload.size() != 9 && payload.size() != 13) {
    return DoipDecodeStatus::kInvalidPayloadLength;
  }
  out_resp.tester_logical_address = ReadBe16(payload.data());
  out_resp.entity_logical_address = ReadBe16(payload.data() + 2);
  out_resp.response_code = static_cast<uint8_t>(payload[4]);
  out_resp.reserved = ReadBe32(payload.data() + 5);
  return DoipDecodeStatus::kOk;
}

std::size_t EncodeDiagnosticMessage(uint16_t source_addr, uint16_t target_addr,
                                    std::span<const std::byte> uds_payload,
                                    std::span<std::byte> out_buf) noexcept {
  const std::size_t payload_len = 4 + uds_payload.size();
  if (uds_payload.empty() || payload_len > kDoipMaxDiagnosticPayload ||
      out_buf.size() < kDoipHeaderSize + payload_len) {
    return 0;
  }
  (void)EncodeDoipHeader(kDoipVersion2025, DoipPayloadType::kDiagnosticMessage,
                         static_cast<uint32_t>(payload_len), out_buf);
  std::byte* p = out_buf.data() + kDoipHeaderSize;
  WriteBe16(p, source_addr);
  WriteBe16(p + 2, target_addr);
  std::memcpy(p + 4, uds_payload.data(), uds_payload.size());
  return kDoipHeaderSize + payload_len;
}

DoipDecodeStatus DecodeDiagnosticMessage(std::span<const std::byte> payload,
                                         DiagnosticMessageView& out_msg) noexcept {
  if (payload.size() < 5) {
    return DoipDecodeStatus::kInvalidPayloadLength;
  }
  if (payload.size() > kDoipMaxDiagnosticPayload) {
    return DoipDecodeStatus::kMessageTooLarge;
  }
  out_msg.source_address = ReadBe16(payload.data());
  out_msg.target_address = ReadBe16(payload.data() + 2);
  out_msg.uds_payload = payload.subspan(4);
  return DoipDecodeStatus::kOk;
}

std::size_t EncodeDiagnosticAck(bool positive, const DiagnosticAck& ack,
                                std::span<std::byte> out_buf) noexcept {
  constexpr uint32_t kPayloadLen = 5;  // SA(2)+TA(2)+Code(1)
  if (out_buf.size() < kDoipHeaderSize + kPayloadLen) {
    return 0;
  }
  const auto type = positive ? DoipPayloadType::kDiagnosticMessagePosAck
                             : DoipPayloadType::kDiagnosticMessageNegAck;
  (void)EncodeDoipHeader(kDoipVersion2025, type, kPayloadLen, out_buf);
  std::byte* p = out_buf.data() + kDoipHeaderSize;
  WriteBe16(p, ack.source_address);
  WriteBe16(p + 2, ack.target_address);
  p[4] = static_cast<std::byte>(ack.ack_code);
  return kDoipHeaderSize + kPayloadLen;
}

DoipDecodeStatus DecodeDiagnosticAck(std::span<const std::byte> payload,
                                     DiagnosticAck& out_ack) noexcept {
  if (payload.size() < 5) {
    return DoipDecodeStatus::kInvalidPayloadLength;
  }
  out_ack.source_address = ReadBe16(payload.data());
  out_ack.target_address = ReadBe16(payload.data() + 2);
  out_ack.ack_code = static_cast<uint8_t>(payload[4]);
  return DoipDecodeStatus::kOk;
}

}  // namespace anl::adapters::can_uds_doip
