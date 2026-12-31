#include "adapters/someip_avtp/open1722_udp_adapter.hpp"

#include <array>
#include <cstring>

namespace anl::adapters::someip_avtp {

Open1722UdpAdapter::Open1722UdpAdapter(anl::core::IClockStrategy* clock)
    : clock_(clock), fault_queue_(cfg_.fault_cfg) {}

Open1722UdpAdapter::~Open1722UdpAdapter() { Stop(); }

bool Open1722UdpAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  Open1722AdapterConfig direct;
  direct.mode = (cfg.transport_mode == "tscf") ? AvtpStreamMode::kTscf : AvtpStreamMode::kNtscf;
  direct.local_addr = {cfg.local_ip, cfg.local_port};
  direct.remote_addr = {cfg.remote_ip, cfg.remote_port};
  const auto it = cfg.extra_params.find("tscf_batch_size");
  if (it != cfg.extra_params.end()) {
    uint64_t parsed = 0;
    if (anl::gateway::detail::ParseUint64Value(it->second, parsed) && parsed >= 1) {
      direct.tscf_batch_size = static_cast<std::size_t>(parsed);
    }
  }
  return ConfigureDirect(direct);
}

bool Open1722UdpAdapter::ConfigureDirect(const Open1722AdapterConfig& cfg) {
  cfg_ = cfg;
  fault_queue_.UpdateConfig(cfg_.fault_cfg);
  return true;
}

bool Open1722UdpAdapter::Start() {
  Stop();
  anl::transport::IpEndpointConfig ep_cfg;
  ep_cfg.protocol = anl::transport::IpProtocol::kUdp;
  ep_cfg.bind_address = cfg_.local_addr;
  ep_cfg.reuse_address = true;
  endpoint_ = anl::transport::CreateIpTransportEndpoint(ep_cfg, clock_, &fault_queue_);
  if (!endpoint_) {
    last_error_ = "Open1722 UDP エンドポイントの作成に失敗しました";
    return false;
  }
  started_ = true;
  last_error_.clear();
  return true;
}

void Open1722UdpAdapter::Stop() {
  if (endpoint_) {
    endpoint_->Close();
    endpoint_.reset();
  }
  pending_batch_.clear();
  started_ = false;
}

bool Open1722UdpAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "Open1722UdpAdapter が未起動です";
    return false;
  }
  anl::transport::CanFrame frame;
  frame.can_id = static_cast<uint32_t>(env.vss_path_hash & 0x7FFU);
  if (env.payload.size() <= anl::transport::kCanFdMaxPayload) {
    frame.format = anl::transport::CanFormat::kFd;
    frame.brs = true;
  } else if (env.payload.size() <= anl::transport::kCanXlMaxPayload) {
    frame.format = anl::transport::CanFormat::kXl;
    frame.sdt = 0x05;
  } else {
    last_error_ = "Open1722 ACF-CAN-XL ペイロード上限（2048 B）を超過しました";
    return false;
  }
  frame.length = static_cast<uint16_t>(env.payload.size());
  if (frame.length > 0) {
    std::memcpy(frame.data.data(), env.payload.data(), frame.length);
  }
  frame.timestamps = env.timestamps;
  return SendCanFrame(frame);
}

void Open1722UdpAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities Open1722UdpAdapter::GetCapabilities() const {
  anl::gateway::AdapterCapabilities caps;
  caps.protocol_id = "avtp_1722";
  caps.supports_can_frames = true;
  caps.supports_multiframe_tp = false;
  caps.supports_reliable_transport = false;
  caps.supports_service_discovery = false;
  caps.supports_fault_scenarios = true;
  caps.max_payload_bytes = static_cast<uint32_t>(anl::transport::kCanXlMaxPayload);
  return caps;
}

bool Open1722UdpAdapter::SendCanFrame(const anl::transport::CanFrame& frame) {
  if (!started_ || !endpoint_) {
    return false;
  }
  if (cfg_.mode == AvtpStreamMode::kNtscf) {
    return SendBatchEnvelope({frame});
  }
  pending_batch_.push_back(frame);
  if (pending_batch_.size() >= cfg_.tscf_batch_size) {
    return FlushPendingBatch() > 0;
  }
  return true;
}

std::size_t Open1722UdpAdapter::FlushPendingBatch() {
  if (!started_ || pending_batch_.empty()) {
    return 0;
  }
  const std::size_t count = pending_batch_.size();
  const bool ok = SendBatchEnvelope(pending_batch_);
  pending_batch_.clear();
  return ok ? count : 0;
}

bool Open1722UdpAdapter::SendBatchEnvelope(const std::vector<anl::transport::CanFrame>& frames) {
  AvtpUdpEnvelope env;
  env.encapsulation_seq_no = encap_seq_++;
  env.mode = cfg_.mode;
  env.avtp_sequence_num = avtp_seq_++;
  env.stream_id = cfg_.stream_id;
  env.avtp_timestamp_ns =
      (clock_ != nullptr) ? clock_->NowNs() : frames.front().timestamps.t0_proto_tx_ns;
  env.can_frames = frames;

  std::array<std::byte, 4096> buf{};
  const std::size_t encoded = EncodeAvtpUdpAcfPacket(env, buf);
  if (encoded == 0) {
    last_error_ = "AVTP-UDP パケットのエンコードに失敗しました";
    return false;
  }

  anl::core::TraceTimestamps ts = frames.front().timestamps;
  ts.wire_bytes = static_cast<uint32_t>(encoded);
  const auto st =
      endpoint_->Send(std::span<const std::byte>(buf.data(), encoded), cfg_.remote_addr, &ts);
  if (st != anl::transport::TransportStatus::kOk) {
    last_error_ = "AVTP-UDP 送信に失敗しました";
    return false;
  }
  return true;
}

std::size_t Open1722UdpAdapter::PollReceiveAll(std::vector<AvtpUdpEnvelope>& out_packets) {
  if (!started_ || !endpoint_) {
    return 0;
  }
  std::size_t received_packets = 0;
  std::array<std::byte, 4096> buf{};
  for (;;) {
    anl::transport::ReceiveMetadata meta;
    const auto st = endpoint_->PollReceive(buf, meta);
    if (st != anl::transport::TransportStatus::kOk) {
      break;
    }
    AvtpUdpEnvelope env;
    if (DecodeAvtpUdpAcfPacket(std::span<const std::byte>(buf.data(), meta.bytes_received), env) !=
        AvtpDecodeStatus::kOk) {
      continue;
    }
    if (has_last_rx_seq_ && HasSequenceGap(last_rx_seq_, env.avtp_sequence_num)) {
      ++seq_gaps_;
    }
    last_rx_seq_ = env.avtp_sequence_num;
    has_last_rx_seq_ = true;

    for (auto& frame : env.can_frames) {
      frame.timestamps.t1_bus_rx_ns =
          (meta.timestamps.t1_bus_rx_ns >= frame.timestamps.t0_proto_tx_ns)
              ? meta.timestamps.t1_bus_rx_ns
              : frame.timestamps.t0_proto_tx_ns;
      frame.timestamps.FillRemainingFrom(frame.timestamps.t1_bus_rx_ns);
      if (on_receive_) {
        anl::core::SignalEnvelope sig;
        sig.vss_path_hash = frame.can_id;
        sig.trace_id = frame.timestamps.trace_id;
        sig.timestamps = frame.timestamps;
        sig.payload = std::span<const std::byte>(frame.data.data(), frame.length);
        on_receive_(sig);
      }
    }
    out_packets.push_back(std::move(env));
    ++received_packets;
  }
  return received_packets;
}

uint16_t Open1722UdpAdapter::BoundPort() const {
  return endpoint_ ? endpoint_->LocalAddress().port : 0;
}

}  // namespace anl::adapters::someip_avtp
