#pragma once

#include <cstdint>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include "transport/can_transport.hpp"

namespace anl::transport {

constexpr uint16_t kLinkTypeCanSocketCan = 227;

struct PcapngCanRecord {
  uint64_t timestamp_ns = 0;
  uint32_t interface_id = 0;
  CanFrame frame;
  std::string comment;
};

// LINKTYPE_CAN_SOCKETCAN 形式の標準 .pcapng ライタ（ARC-HAL-002 / FR-009 / FR-016）。
class PcapngCanWriter {
 public:
  PcapngCanWriter() = default;
  ~PcapngCanWriter();

  PcapngCanWriter(const PcapngCanWriter&) = delete;
  PcapngCanWriter& operator=(const PcapngCanWriter&) = delete;

  bool Open(const std::string& path);
  bool WriteFrame(const CanFrame& frame, uint64_t timestamp_ns, uint32_t interface_id = 0);
  void Close();
  [[nodiscard]] bool IsOpen() const noexcept { return file_.is_open(); }

 private:
  void WriteSectionHeader();
  void WriteInterfaceDescription();

  std::mutex mutex_;
  std::ofstream file_;
};

// 自己検証・L2 結合テスト向けのミニマル .pcapng リーダ。
[[nodiscard]] bool ReadPcapngCanRecords(const std::string& path,
                                        std::vector<PcapngCanRecord>& out_records);

}  // namespace anl::transport
