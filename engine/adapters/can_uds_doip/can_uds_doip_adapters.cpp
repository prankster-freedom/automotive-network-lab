#include "adapters/can_uds_doip/can_uds_doip_adapters.hpp"

#include <array>
#include <cstring>
#include <filesystem>
#include <thread>

namespace anl::adapters::can_uds_doip {

namespace {

constexpr uint32_t kNodeGateway = 1;
constexpr uint32_t kNodeEcu = 2;
constexpr uint32_t kReqPhysId = 0x7E0;
constexpr uint32_t kRespPhysId = 0x7E8;
constexpr uint32_t kReqFuncId = 0x7DF;

inline bool RecvExactDoipFrame(anl::transport::ITransportEndpoint& ep,
                               std::vector<std::byte>& out_frame,
                               anl::transport::ReceiveMetadata& out_meta) {
  out_frame.clear();
  std::array<std::byte, 4200> chunk{};
  for (int i = 0; i < 200; ++i) {
    const auto st = ep.PollReceive(chunk, out_meta);
    if (st == anl::transport::TransportStatus::kOk) {
      out_frame.insert(out_frame.end(), chunk.begin(),
                       chunk.begin() + static_cast<std::ptrdiff_t>(out_meta.bytes_received));
      if (out_frame.size() >= kDoipHeaderSize) {
        DoipHeader hdr;
        if (DecodeDoipHeader(out_frame, hdr) == DoipDecodeStatus::kOk &&
            out_frame.size() >= kDoipHeaderSize + hdr.payload_length) {
          return true;
        }
      }
    } else if (st == anl::transport::TransportStatus::kWouldBlock) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } else {
      return false;
    }
  }
  return false;
}

}  // namespace

CanBusAdapter::CanBusAdapter(anl::core::IClockStrategy* clock)
    : owned_clock_(clock == nullptr ? std::make_unique<anl::core::VirtualClockStrategy>()
                                    : nullptr),
      clock_(clock != nullptr ? clock : owned_clock_.get()) {}

CanBusAdapter::~CanBusAdapter() { Stop(); }

bool CanBusAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool CanBusAdapter::Start() {
  Stop();
  anl::transport::CanBusConfig bus_cfg;
  bus_cfg.nominal_bitrate_bps = cfg_.nominal_bitrate_bps;
  bus_cfg.data_bitrate_bps = cfg_.data_bitrate_bps;
  broker_ = std::make_unique<anl::transport::VirtualCanBroker>(*clock_, bus_cfg);
  broker_->RegisterNode(kNodeGateway);
  broker_->RegisterNode(kNodeEcu);
  if (!cfg_.output_dir.empty()) {
    std::filesystem::create_directories(cfg_.output_dir);
    pcap_writer_ = std::make_unique<anl::transport::PcapngCanWriter>();
    if (pcap_writer_->Open(cfg_.output_dir + "/capture.pcapng")) {
      broker_->AttachPcapngWriter(pcap_writer_.get());
    }
  }
  started_ = true;
  last_error_.clear();
  return true;
}

void CanBusAdapter::Stop() {
  if (pcap_writer_) {
    pcap_writer_->Close();
    pcap_writer_.reset();
  }
  broker_.reset();
  started_ = false;
}

bool CanBusAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_ || !broker_) {
    last_error_ = "CanBusAdapter が未起動です";
    return false;
  }
  anl::transport::CanFrame frame;
  if (env.payload.size() <= anl::transport::kCanClassicMaxPayload) {
    frame.format = anl::transport::CanFormat::kClassic;
  } else if (env.payload.size() <= anl::transport::kCanFdMaxPayload) {
    frame.format = anl::transport::CanFormat::kFd;
    frame.brs = cfg_.can_brs;
  } else if (env.payload.size() <= anl::transport::kCanXlMaxPayload) {
    frame.format = anl::transport::CanFormat::kXl;
    frame.sdt = 0x05;
  } else {
    last_error_ = "CAN XL 最大ペイロード（2048 B）を超過しました";
    return false;
  }
  frame.can_id = static_cast<uint32_t>(env.vss_path_hash & 0x7FFU);
  frame.length = static_cast<uint16_t>(env.payload.size());
  if (frame.length > 0) {
    std::memcpy(frame.data.data(), env.payload.data(), frame.length);
  }
  frame.timestamps = env.timestamps;
  if (frame.timestamps.t0_proto_tx_ns == 0) {
    frame.timestamps.t0_proto_tx_ns = clock_->NowNs();
  }
  if (!broker_->Transmit(kNodeGateway, frame)) {
    last_error_ = "CAN フレーム検証に失敗しました";
    return false;
  }
  return true;
}

void CanBusAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities CanBusAdapter::GetCapabilities() const {
  anl::gateway::AdapterCapabilities caps;
  caps.protocol_id = "can_fd_xl";
  caps.supports_can_frames = true;
  caps.supports_multiframe_tp = false;
  caps.supports_reliable_transport = false;
  caps.supports_service_discovery = false;
  caps.supports_fault_scenarios = true;
  caps.max_payload_bytes = static_cast<uint32_t>(anl::transport::kCanXlMaxPayload);
  return caps;
}

std::size_t CanBusAdapter::FlushAndDispatch() {
  if (!started_ || !broker_) {
    return 0;
  }
  const std::size_t delivered = broker_->FlushArbitrated();
  anl::transport::CanFrame rx;
  while (broker_->Receive(kNodeEcu, rx)) {
    if (on_receive_) {
      anl::core::SignalEnvelope env;
      env.vss_path_hash = rx.can_id;
      env.trace_id = rx.timestamps.trace_id;
      env.timestamps = rx.timestamps;
      env.timestamps.FillRemainingFrom(rx.timestamps.t1_bus_rx_ns);
      env.payload = std::span<const std::byte>(rx.data.data(), rx.length);
      on_receive_(env);
    }
  }
  return delivered;
}

DoipUdsGatewayAdapter::DoipUdsGatewayAdapter(anl::core::IClockStrategy* clock)
    : owned_clock_(clock == nullptr ? std::make_unique<anl::core::VirtualClockStrategy>()
                                    : nullptr),
      clock_(clock != nullptr ? clock : owned_clock_.get()) {}

DoipUdsGatewayAdapter::~DoipUdsGatewayAdapter() { Stop(); }

bool DoipUdsGatewayAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool DoipUdsGatewayAdapter::Start() {
  Stop();
  anl::transport::CanBusConfig bus_cfg;
  bus_cfg.nominal_bitrate_bps = cfg_.nominal_bitrate_bps;
  bus_cfg.data_bitrate_bps = cfg_.data_bitrate_bps;
  broker_ = std::make_unique<anl::transport::VirtualCanBroker>(*clock_, bus_cfg);
  broker_->RegisterNode(kNodeGateway);
  broker_->RegisterNode(kNodeEcu);
  if (!cfg_.output_dir.empty()) {
    std::filesystem::create_directories(cfg_.output_dir);
    pcap_writer_ = std::make_unique<anl::transport::PcapngCanWriter>();
    if (pcap_writer_->Open(cfg_.output_dir + "/capture.pcapng")) {
      broker_->AttachPcapngWriter(pcap_writer_.get());
    }
  }
  traces_.clear();
  started_ = true;
  last_error_.clear();
  return true;
}

void DoipUdsGatewayAdapter::Stop() {
  if (pcap_writer_) {
    pcap_writer_->Close();
    pcap_writer_.reset();
  }
  broker_.reset();
  started_ = false;
}

bool DoipUdsGatewayAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "DoipUdsGatewayAdapter が未起動です";
    return false;
  }
  std::vector<uint8_t> req(env.payload.size());
  if (!env.payload.empty()) {
    std::memcpy(req.data(), env.payload.data(), env.payload.size());
  }
  const bool activate = (cfg_.scenario_mode != "unactivated_sa");
  const auto res = ExecuteScenarioTransaction(req, 0x0E80, 0x0100, activate);
  if (on_receive_ && !res.uds_response.empty()) {
    anl::core::SignalEnvelope out_env;
    out_env.vss_path = env.vss_path;
    out_env.vss_path_hash = env.vss_path_hash;
    out_env.trace_id = env.trace_id;
    out_env.timestamps = res.traces.empty() ? env.timestamps : res.traces.back();
    out_env.payload = std::span<const std::byte>(
        reinterpret_cast<const std::byte*>(res.uds_response.data()), res.uds_response.size());
    on_receive_(out_env);
  }
  return !res.uds_response.empty() || res.diag_neg_ack;
}

void DoipUdsGatewayAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities DoipUdsGatewayAdapter::GetCapabilities() const {
  anl::gateway::AdapterCapabilities caps;
  caps.protocol_id = "can_uds_doip";
  caps.supports_can_frames = true;
  caps.supports_multiframe_tp = true;
  caps.supports_reliable_transport = true;
  caps.supports_service_discovery = true;
  caps.supports_fault_scenarios = true;
  caps.max_payload_bytes = 4095;
  return caps;
}

void DoipUdsGatewayAdapter::PumpCanBus(UdsClientNode& client, UdsServerNode& server,
                                       int max_steps) {
  for (int step = 0; step < max_steps; ++step) {
    client.Poll();
    server.Poll();
    (void)broker_->FlushArbitrated();

    anl::transport::CanFrame rx;
    while (broker_->Receive(kNodeEcu, rx)) {
      server.OnCanFrame(rx);
    }
    while (broker_->Receive(kNodeGateway, rx)) {
      client.OnCanFrame(rx);
    }
    if (client.HasResponse()) {
      break;
    }
    if (auto* vclk = dynamic_cast<anl::core::VirtualClockStrategy*>(clock_)) {
      vclk->AdvanceByNs(1'000'000ULL);
    }
  }
}

bool DoipUdsGatewayAdapter::PerformUdpDiscovery(DoipUdsTransactionResult& result) {
  anl::transport::IpEndpointConfig gw_cfg{anl::transport::IpProtocol::kUdp, {"127.0.0.20", 0}};
  anl::transport::IpEndpointConfig tester_cfg{anl::transport::IpProtocol::kUdp, {"127.0.0.10", 0}};
  auto gw_udp = anl::transport::CreateIpTransportEndpoint(gw_cfg, clock_);
  auto tester_udp = anl::transport::CreateIpTransportEndpoint(tester_cfg, clock_);
  if (!gw_udp || !tester_udp) {
    return false;
  }

  std::array<std::byte, 64> buf{};
  const std::size_t req_len = EncodeVehicleIdRequest(buf);
  anl::core::TraceTimestamps ts;
  ts.t0_proto_tx_ns = clock_->NowNs();
  if (tester_udp->Send(std::span<const std::byte>(buf.data(), req_len), gw_udp->LocalAddress(),
                       &ts) != anl::transport::TransportStatus::kOk) {
    return false;
  }

  std::vector<std::byte> rx_buf;
  anl::transport::ReceiveMetadata meta;
  if (!RecvExactDoipFrame(*gw_udp, rx_buf, meta)) {
    return false;
  }
  VehicleAnnouncement ann;
  std::memcpy(ann.vin.data(), "ANL2026LAB0000001", 17);
  ann.logical_address = 0x0100;
  const std::size_t ann_len = EncodeVehicleAnnouncement(ann, buf);
  if (gw_udp->Send(std::span<const std::byte>(buf.data(), ann_len), meta.from, &ts) !=
      anl::transport::TransportStatus::kOk) {
    return false;
  }
  if (!RecvExactDoipFrame(*tester_udp, rx_buf, meta)) {
    return false;
  }
  VehicleAnnouncement decoded;
  result.discovery_ok =
      (DecodeVehicleAnnouncement(std::span<const std::byte>(rx_buf).subspan(kDoipHeaderSize),
                                 decoded) == DoipDecodeStatus::kOk);
  return result.discovery_ok;
}

bool DoipUdsGatewayAdapter::PerformTcpRoutingActivation(
    anl::transport::ITransportEndpoint& client_tcp, anl::transport::ITransportEndpoint& server_tcp,
    uint16_t tester_sa, DoipUdsTransactionResult& result) {
  std::array<std::byte, 64> buf{};
  RoutingActivationRequest ra_req{tester_sa, 0x00, 0};
  const std::size_t ra_len = EncodeRoutingActivationRequest(ra_req, buf);
  anl::core::TraceTimestamps ts;
  if (client_tcp.Send(std::span<const std::byte>(buf.data(), ra_len), {}, &ts) !=
      anl::transport::TransportStatus::kOk) {
    return false;
  }
  std::vector<std::byte> rx_buf;
  anl::transport::ReceiveMetadata meta;
  if (!RecvExactDoipFrame(server_tcp, rx_buf, meta)) {
    return false;
  }
  RoutingActivationRequest decoded_req;
  if (DecodeRoutingActivationRequest(std::span<const std::byte>(rx_buf).subspan(kDoipHeaderSize),
                                     decoded_req) != DoipDecodeStatus::kOk) {
    return false;
  }
  RoutingActivationResponse ra_resp;
  ra_resp.tester_logical_address = decoded_req.source_address;
  ra_resp.entity_logical_address = 0x0100;
  ra_resp.response_code = static_cast<uint8_t>(DoipRoutingResponseCode::kSuccessfullyActivated);
  const std::size_t resp_len = EncodeRoutingActivationResponse(ra_resp, buf);
  if (server_tcp.Send(std::span<const std::byte>(buf.data(), resp_len), {}, &ts) !=
      anl::transport::TransportStatus::kOk) {
    return false;
  }
  if (!RecvExactDoipFrame(client_tcp, rx_buf, meta)) {
    return false;
  }
  RoutingActivationResponse decoded_resp;
  if (DecodeRoutingActivationResponse(std::span<const std::byte>(rx_buf).subspan(kDoipHeaderSize),
                                      decoded_resp) != DoipDecodeStatus::kOk) {
    return false;
  }
  result.routing_response_code = decoded_resp.response_code;
  result.routing_activated = decoded_resp.response_code ==
                             static_cast<uint8_t>(DoipRoutingResponseCode::kSuccessfullyActivated);
  return result.routing_activated;
}

DoipUdsTransactionResult DoipUdsGatewayAdapter::ExecuteScenarioTransaction(
    const std::vector<uint8_t>& uds_request, uint16_t tester_sa, uint16_t target_ecu,
    bool activate_routing) {
  DoipUdsTransactionResult result;
  if (!started_ || !broker_) {
    return result;
  }

  anl::core::TraceTimestamps ts;
  ts.trace_id = traces_.size() + 1;
  ts.payload_bytes = static_cast<uint32_t>(uds_request.size());
  ts.t0_proto_tx_ns = clock_->NowNs();

  (void)PerformUdpDiscovery(result);

  anl::transport::IpEndpointConfig listen_cfg{
      anl::transport::IpProtocol::kTcp, {"127.0.0.21", 0}, {}, true};
  auto listener = anl::transport::CreateIpTransportEndpoint(listen_cfg, clock_);
  if (!listener) {
    return result;
  }
  anl::transport::IpEndpointConfig client_cfg{
      anl::transport::IpProtocol::kTcp, {"127.0.0.11", 0}, listener->LocalAddress(), false};
  auto tester_tcp = anl::transport::CreateIpTransportEndpoint(client_cfg, clock_);
  std::unique_ptr<anl::transport::ITransportEndpoint> gw_tcp;
  for (int i = 0; i < 50 && !gw_tcp; ++i) {
    gw_tcp = anl::transport::AcceptTcpConnection(*listener, clock_);
    if (!gw_tcp) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
  if (!tester_tcp || !gw_tcp) {
    return result;
  }

  if (activate_routing) {
    (void)PerformTcpRoutingActivation(*tester_tcp, *gw_tcp, tester_sa, result);
  }

  std::array<std::byte, 4200> buf{};
  const auto req_span = std::span<const std::byte>(
      reinterpret_cast<const std::byte*>(uds_request.data()), uds_request.size());
  const std::size_t diag_len = EncodeDiagnosticMessage(tester_sa, target_ecu, req_span, buf);
  ts.wire_bytes = static_cast<uint32_t>(diag_len);
  (void)tester_tcp->Send(std::span<const std::byte>(buf.data(), diag_len), {}, &ts);

  std::vector<std::byte> rx_buf;
  anl::transport::ReceiveMetadata meta;
  if (!RecvExactDoipFrame(*gw_tcp, rx_buf, meta)) {
    return result;
  }
  ts.t1_bus_rx_ns = std::max(ts.t0_proto_tx_ns, clock_->NowNs());

  if (!result.routing_activated) {
    DiagnosticAck nack{target_ecu, tester_sa,
                       static_cast<uint8_t>(DoipDiagNackCode::kInvalidSourceAddress)};
    const std::size_t nack_len = EncodeDiagnosticAck(false, nack, buf);
    (void)gw_tcp->Send(std::span<const std::byte>(buf.data(), nack_len), {}, &ts);
    if (RecvExactDoipFrame(*tester_tcp, rx_buf, meta)) {
      DiagnosticAck decoded_ack;
      if (DecodeDiagnosticAck(std::span<const std::byte>(rx_buf).subspan(kDoipHeaderSize),
                              decoded_ack) == DoipDecodeStatus::kOk) {
        result.diag_neg_ack = true;
        result.diag_ack_code = decoded_ack.ack_code;
      }
    }
    ts.FillRemainingFrom(ts.t1_bus_rx_ns);
    result.traces.push_back(ts);
    traces_.push_back(ts);
    return result;
  }

  DiagnosticMessageView diag_view;
  if (DecodeDiagnosticMessage(std::span<const std::byte>(rx_buf).subspan(kDoipHeaderSize),
                              diag_view) != DoipDecodeStatus::kOk) {
    return result;
  }
  ts.t2_hal_ingress_ns = std::max(ts.t1_bus_rx_ns, clock_->NowNs());

  UdsServerNode server(*broker_, *clock_, kNodeEcu, kReqPhysId, kRespPhysId, kReqFuncId);
  UdsClientNode client(*broker_, *clock_, kNodeGateway, kReqPhysId, kRespPhysId, kReqFuncId);
  std::vector<uint8_t> uds_req(diag_view.uds_payload.size());
  std::memcpy(uds_req.data(), diag_view.uds_payload.data(), diag_view.uds_payload.size());
  (void)client.SendRawRequest(uds_req);
  PumpCanBus(client, server, 120);
  ts.t3_ipc_ready_ns = std::max(ts.t2_hal_ingress_ns, clock_->NowNs());

  if (client.HasResponse()) {
    const auto& resp = client.LastResponse();
    const auto resp_span =
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(resp.data()), resp.size());
    const std::size_t resp_len = EncodeDiagnosticMessage(target_ecu, tester_sa, resp_span, buf);
    (void)gw_tcp->Send(std::span<const std::byte>(buf.data(), resp_len), {}, &ts);
    ts.t4_ipc_delivered_ns = std::max(ts.t3_ipc_ready_ns, clock_->NowNs());

    if (RecvExactDoipFrame(*tester_tcp, rx_buf, meta)) {
      DiagnosticMessageView rx_diag;
      if (DecodeDiagnosticMessage(std::span<const std::byte>(rx_buf).subspan(kDoipHeaderSize),
                                  rx_diag) == DoipDecodeStatus::kOk) {
        result.uds_response.assign(reinterpret_cast<const uint8_t*>(rx_diag.uds_payload.data()),
                                   reinterpret_cast<const uint8_t*>(rx_diag.uds_payload.data()) +
                                       rx_diag.uds_payload.size());
      }
    }
  }
  ts.t5_app_callback_ns = std::max(ts.t4_ipc_delivered_ns, clock_->NowNs());
  ts.FillRemainingFrom(ts.t0_proto_tx_ns);
  result.traces.push_back(ts);
  traces_.push_back(ts);
  return result;
}

void RegisterCanUdsDoipAdapters(anl::gateway::ProtocolAdapterRegistry& registry) {
  (void)registry.Register("can_fd_xl", [] { return std::make_unique<CanBusAdapter>(); });
  (void)registry.Register("can_uds_doip", [] { return std::make_unique<DoipUdsGatewayAdapter>(); });
  (void)registry.Register("doip", [] { return std::make_unique<DoipUdsGatewayAdapter>(); });
  (void)registry.Register("docan_uds", [] { return std::make_unique<DoipUdsGatewayAdapter>(); });
}

}  // namespace anl::adapters::can_uds_doip
