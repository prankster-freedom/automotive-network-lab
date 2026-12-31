#pragma once

#include <cstdint>
#include <deque>
#include <mutex>
#include <queue>
#include <unordered_map>
#include <vector>

#include "core/clock_strategy.hpp"
#include "transport/can_transport.hpp"
#include "transport/pcapng_writer.hpp"

namespace anl::transport {

// 小 CAN ID 優先度キューと理論バス占有時間シリアライザを備える仮想 CAN ブローカー（ARC-HAL-002）。
class VirtualCanBroker final : public ICanTransport {
 public:
  VirtualCanBroker(anl::core::IClockStrategy& clock, CanBusConfig cfg = {});

  void RegisterNode(uint32_t node_id);
  void AttachPcapngWriter(PcapngCanWriter* writer) noexcept;

  // 送信フレームを調停待ちキューへ投入する。不正フレーム時は false。
  bool Transmit(uint32_t node_id, const CanFrame& frame) noexcept override;

  // 調停・占有時間シリアライズを実行し、受信キューへ配信する。
  // 戻り値は今回配信したフレーム数。
  std::size_t FlushArbitrated();

  bool Receive(uint32_t node_id, CanFrame& out_frame) noexcept override;

  [[nodiscard]] uint64_t BusBusyUntilNs() const noexcept { return bus_busy_until_ns_; }
  [[nodiscard]] std::size_t PendingCount() const noexcept;
  [[nodiscard]] const CanBusConfig& Config() const noexcept { return cfg_; }

 private:
  struct PendingItem {
    uint32_t src_node_id = 0;
    uint64_t enqueue_ns = 0;
    uint64_t enqueue_seq = 0;
    CanFrame frame;
  };

  struct PendingCompare {
    bool operator()(const PendingItem& a, const PendingItem& b) const noexcept {
      if (a.frame.can_id != b.frame.can_id) {
        return a.frame.can_id > b.frame.can_id;
      }
      return a.enqueue_seq > b.enqueue_seq;
    }
  };

  void DeliverFrame(uint32_t src_node_id, CanFrame& frame);

  anl::core::IClockStrategy& clock_;
  CanBusConfig cfg_;
  PcapngCanWriter* pcap_writer_ = nullptr;
  mutable std::mutex mutex_;
  uint64_t next_seq_ = 0;
  uint64_t bus_busy_until_ns_ = 0;
  std::priority_queue<PendingItem, std::vector<PendingItem>, PendingCompare> pending_;
  std::unordered_map<uint32_t, std::deque<CanFrame>> rx_queues_;
};

}  // namespace anl::transport
