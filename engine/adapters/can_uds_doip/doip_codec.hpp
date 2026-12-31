#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace anl::adapters::can_uds_doip {

constexpr uint8_t kDoipVersion2019 = 0x02;
constexpr uint8_t kDoipVersion2025 = 0x03;
constexpr uint8_t kDoipVersionDefaultRequest = 0xFF;
constexpr std::size_t kDoipHeaderSize = 8;
constexpr uint32_t kDoipMaxDiagnosticPayload = 4096 + 4;  // SA(2)+TA(2)+UDS(最大4096)

enum class DoipPayloadType : uint16_t {
  kGenericHeaderNack = 0x0000,
  kVehicleIdRequest = 0x0001,
  kVehicleAnnouncement = 0x0004,
  kRoutingActivationRequest = 0x0005,
  kRoutingActivationResponse = 0x0006,
  kDiagnosticMessage = 0x8001,
  kDiagnosticMessagePosAck = 0x8002,
  kDiagnosticMessageNegAck = 0x8003,
};

enum class DoipHeaderNackCode : uint8_t {
  kIncorrectPatternFormat = 0x00,
  kUnknownPayloadType = 0x01,
  kMessageTooLarge = 0x02,
  kOutOfMemory = 0x03,
  kInvalidPayloadLength = 0x04,
};

enum class DoipRoutingResponseCode : uint8_t {
  kUnknownSourceAddress = 0x00,
  kNoAvailableSockets = 0x01,
  kSaMismatch = 0x02,
  kSaAlreadyRegistered = 0x03,
  kMissingAuth = 0x04,
  kRejectedConfirmation = 0x05,
  kUnsupportedActivationType = 0x06,
  kSuccessfullyActivated = 0x10,
};

enum class DoipDiagNackCode : uint8_t {
  kInvalidSourceAddress = 0x02,
  kUnknownTargetAddress = 0x03,
  kDiagnosticMessageTooLarge = 0x04,
  kOutOfMemory = 0x05,
  kTargetUnreachable = 0x06,
  kUnknownNetwork = 0x07,
  kTransportProtocolError = 0x08,
};

struct DoipHeader {
  uint8_t protocol_version = kDoipVersion2025;
  uint8_t inverse_version = static_cast<uint8_t>(~kDoipVersion2025);
  uint16_t payload_type = 0;
  uint32_t payload_length = 0;
};

struct VehicleAnnouncement {
  std::array<char, 17> vin{};
  uint16_t logical_address = 0x0E80;
  std::array<uint8_t, 6> eid{};
  std::array<uint8_t, 6> gid{};
  uint8_t further_action = 0x00;
};

struct RoutingActivationRequest {
  uint16_t source_address = 0x0E80;
  uint8_t activation_type = 0x00;
  uint32_t reserved = 0;
};

struct RoutingActivationResponse {
  uint16_t tester_logical_address = 0x0E80;
  uint16_t entity_logical_address = 0x0100;
  uint8_t response_code = static_cast<uint8_t>(DoipRoutingResponseCode::kSuccessfullyActivated);
  uint32_t reserved = 0;
};

struct DiagnosticMessageView {
  uint16_t source_address = 0;
  uint16_t target_address = 0;
  std::span<const std::byte> uds_payload;
};

struct DiagnosticAck {
  uint16_t source_address = 0;
  uint16_t target_address = 0;
  uint8_t ack_code = 0x00;
};

enum class DoipDecodeStatus : uint8_t {
  kOk = 0,
  kIncomplete = 1,
  kInvalidHeaderPattern = 2,
  kUnknownPayloadType = 3,
  kMessageTooLarge = 4,
  kInvalidPayloadLength = 5,
};

// ゼロアロケーションの DoIP ヘッダ／メッセージ エンコード・デコード純粋関数群（ISO 13400-2:2025）。
[[nodiscard]] std::size_t EncodeDoipHeader(uint8_t version, DoipPayloadType type,
                                           uint32_t payload_length,
                                           std::span<std::byte> out_buf) noexcept;

[[nodiscard]] DoipDecodeStatus DecodeDoipHeader(std::span<const std::byte> buf,
                                                DoipHeader& out_hdr) noexcept;

[[nodiscard]] std::size_t EncodeHeaderNack(DoipHeaderNackCode code,
                                           std::span<std::byte> out_buf) noexcept;

[[nodiscard]] std::size_t EncodeVehicleIdRequest(std::span<std::byte> out_buf) noexcept;

[[nodiscard]] std::size_t EncodeVehicleAnnouncement(const VehicleAnnouncement& msg,
                                                    std::span<std::byte> out_buf) noexcept;
[[nodiscard]] DoipDecodeStatus DecodeVehicleAnnouncement(std::span<const std::byte> payload,
                                                         VehicleAnnouncement& out_msg) noexcept;

[[nodiscard]] std::size_t EncodeRoutingActivationRequest(const RoutingActivationRequest& req,
                                                         std::span<std::byte> out_buf) noexcept;
[[nodiscard]] DoipDecodeStatus DecodeRoutingActivationRequest(
    std::span<const std::byte> payload, RoutingActivationRequest& out_req) noexcept;

[[nodiscard]] std::size_t EncodeRoutingActivationResponse(const RoutingActivationResponse& resp,
                                                          std::span<std::byte> out_buf) noexcept;
[[nodiscard]] DoipDecodeStatus DecodeRoutingActivationResponse(
    std::span<const std::byte> payload, RoutingActivationResponse& out_resp) noexcept;

[[nodiscard]] std::size_t EncodeDiagnosticMessage(uint16_t source_addr, uint16_t target_addr,
                                                  std::span<const std::byte> uds_payload,
                                                  std::span<std::byte> out_buf) noexcept;
[[nodiscard]] DoipDecodeStatus DecodeDiagnosticMessage(std::span<const std::byte> payload,
                                                       DiagnosticMessageView& out_msg) noexcept;

[[nodiscard]] std::size_t EncodeDiagnosticAck(bool positive, const DiagnosticAck& ack,
                                              std::span<std::byte> out_buf) noexcept;
[[nodiscard]] DoipDecodeStatus DecodeDiagnosticAck(std::span<const std::byte> payload,
                                                   DiagnosticAck& out_ack) noexcept;

}  // namespace anl::adapters::can_uds_doip
