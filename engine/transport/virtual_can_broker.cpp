#include "transport/virtual_can_broker.hpp"

#include <algorithm>

namespace anl::transport {

VirtualCanBroker::VirtualCanBroker(anl::core::IClockStrategy& clock, CanBusConfig cfg)
    : clock_(clock), cfg_(cfg) {}

void VirtualCanBroker::RegisterNode(uint32_t node_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  rx_queues_.try_emplace(node_id);
}

void VirtualCanBroker::AttachPcapngWriter(PcapngCanWriter* writer) noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  pcap_writer_ = writer;
}

bool VirtualCanBroker::Transmit(uint32_t node_id, const CanFrame& frame) noexcept {
  if (!ValidateCanFrame(frame)) {
    return false;
  }
  try {
    std::lock_guard<std::mutex> lock(mutex_);
    PendingItem item;
    item.src_node_id = node_id;
    item.enqueue_ns =
        (frame.timestamps.t0_proto_tx_ns != 0) ? frame.timestamps.t0_proto_tx_ns : clock_.NowNs();
    item.enqueue_seq = next_seq_++;
    item.frame = frame;
    if (item.frame.timestamps.t0_proto_tx_ns == 0) {
      item.frame.timestamps.t0_proto_tx_ns = item.enqueue_ns;
    }
    item.frame.timestamps.payload_bytes = item.frame.length;
    item.frame.timestamps.wire_bytes = ComputeCanWireBytes(item.frame);
    pending_.push(std::move(item));
    return true;
  } catch (...) {
    return false;
  }
}

void VirtualCanBroker::DeliverFrame(uint32_t src_node_id, CanFrame& frame) {
  const uint64_t start_ns = std::max(bus_busy_until_ns_, frame.timestamps.t0_proto_tx_ns);
  const uint64_t ser_ns = ComputeTheoreticalFrameSerializationNs(frame, cfg_);
  bus_busy_until_ns_ = start_ns + ser_ns;
  frame.timestamps.t1_bus_rx_ns = bus_busy_until_ns_;
  frame.timestamps.FillRemainingFrom(bus_busy_until_ns_);

  clock_.WaitUntilNs(bus_busy_until_ns_);

  if (pcap_writer_ != nullptr) {
    pcap_writer_->WriteFrame(frame, bus_busy_until_ns_);
  }
  for (auto& [node_id, queue] : rx_queues_) {
    if (node_id != src_node_id) {
      queue.push_back(frame);
    }
  }
}

std::size_t VirtualCanBroker::FlushArbitrated() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::size_t delivered = 0;
  while (!pending_.empty()) {
    PendingItem item = pending_.top();
    pending_.pop();
    DeliverFrame(item.src_node_id, item.frame);
    ++delivered;
  }
  return delivered;
}

bool VirtualCanBroker::Receive(uint32_t node_id, CanFrame& out_frame) noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = rx_queues_.find(node_id);
  if (it == rx_queues_.end() || it->second.empty()) {
    return false;
  }
  out_frame = it->second.front();
  it->second.pop_front();
  return true;
}

std::size_t VirtualCanBroker::PendingCount() const noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  return pending_.size();
}

}  // namespace anl::transport
