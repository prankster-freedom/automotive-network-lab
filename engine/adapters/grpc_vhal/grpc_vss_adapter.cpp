#include "adapters/grpc_vhal/grpc_vss_adapter.hpp"

#include <grpcpp/grpcpp.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "automotive_vss_vhal.grpc.pb.h"

namespace anl::adapters::grpc_vhal {
namespace {

uint64_t SteadyNowNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

class VssDatabrokerServiceImpl final : public anl::proto::VssDatabrokerService::Service {
 public:
  grpc::Status PublishValue(grpc::ServerContext*, const anl::proto::PublishValueRequest* req,
                            anl::proto::PublishValueResponse* resp) override {
    if (req == nullptr || req->signal().path().empty()) {
      return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "VSS path is empty");
    }
    const uint64_t rx_ns = SteadyNowNs();
    {
      std::lock_guard<std::mutex> lock(mtx_);
      anl::proto::VssSignalValue stored = req->signal();
      stored.set_t1_server_rx_ns(rx_ns);
      latest_[stored.path()] = std::move(stored);
    }
    resp->set_accepted(true);
    resp->set_server_rx_ns(rx_ns);
    resp->set_message("accepted");
    return grpc::Status::OK;
  }

  grpc::Status GetValue(grpc::ServerContext*, const anl::proto::GetValueRequest* req,
                        anl::proto::GetValueResponse* resp) override {
    if (req == nullptr || req->path().empty()) {
      return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "VSS path is empty");
    }
    std::lock_guard<std::mutex> lock(mtx_);
    const auto it = latest_.find(req->path());
    if (it == latest_.end()) {
      resp->set_found(false);
      return grpc::Status::OK;
    }
    resp->set_found(true);
    *resp->mutable_signal() = it->second;
    return grpc::Status::OK;
  }

  grpc::Status SubscribeSignals(grpc::ServerContext* ctx,
                                const anl::proto::SubscribeSignalsRequest* req,
                                grpc::ServerWriter<anl::proto::VssSignalValue>* writer) override {
    if (req == nullptr || writer == nullptr) {
      return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "invalid subscribe request");
    }
    if (req->simulate_stall()) {
      const uint32_t stall_ms = std::min<uint32_t>(req->stall_ms(), 2000);
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(stall_ms);
      while (std::chrono::steady_clock::now() < deadline && !ctx->IsCancelled()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
      if (ctx->IsCancelled()) {
        return grpc::Status(grpc::StatusCode::CANCELLED, "client deadline exceeded");
      }
    }

    const std::string path = req->paths_size() > 0 ? req->paths(0) : "Vehicle.Speed";
    const uint32_t count = std::max<uint32_t>(1, req->max_events());
    const uint32_t payload_len = req->payload_bytes();

    for (uint32_t i = 0; i < count; ++i) {
      if (ctx->IsCancelled()) {
        return grpc::Status(grpc::StatusCode::CANCELLED, "stream cancelled");
      }
      anl::proto::VssSignalValue msg;
      msg.set_path(path);
      msg.set_seq_id(i + 1);
      msg.set_t0_proto_tx_ns(SteadyNowNs());
      msg.set_double_val(60.0 + static_cast<double>(i % 20));
      if (payload_len > 0) {
        msg.set_payload(std::string(payload_len, static_cast<char>('0' + (i % 10))));
      }
      if (!writer->Write(msg)) {
        break;
      }
      if (req->interval_us() > 0) {
        std::this_thread::sleep_for(std::chrono::microseconds(req->interval_us()));
      }
    }
    return grpc::Status::OK;
  }

  grpc::Status PushSignalStream(grpc::ServerContext*,
                                grpc::ServerReader<anl::proto::VssSignalValue>* reader,
                                anl::proto::PushStreamSummary* summary) override {
    if (reader == nullptr || summary == nullptr) {
      return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "invalid stream reader");
    }
    anl::proto::VssSignalValue item;
    uint32_t count = 0;
    uint64_t total_bytes = 0;
    while (reader->Read(&item)) {
      ++count;
      total_bytes += item.payload().size();
      std::lock_guard<std::mutex> lock(mtx_);
      latest_[item.path()] = item;
    }
    summary->set_received_count(count);
    summary->set_total_payload_bytes(total_bytes);
    summary->set_last_server_rx_ns(SteadyNowNs());
    return grpc::Status::OK;
  }

  grpc::Status Actuate(grpc::ServerContext*, const anl::proto::ActuateRequest* req,
                       anl::proto::ActuateResponse* resp) override {
    if (req == nullptr || req->path().empty()) {
      return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "path is empty");
    }
    if (!req->authorized() || req->path() == "Vehicle.Speed") {
      resp->set_applied(false);
      resp->set_message("read-only or unauthorized VSS actuator target");
      return grpc::Status(grpc::StatusCode::PERMISSION_DENIED,
                          "actuation denied for target VSS path");
    }
    {
      std::lock_guard<std::mutex> lock(mtx_);
      latest_[req->path()] = req->desired();
    }
    resp->set_applied(true);
    resp->set_message("actuated");
    return grpc::Status::OK;
  }

 private:
  std::mutex mtx_;
  std::unordered_map<std::string, anl::proto::VssSignalValue> latest_;
};

std::unique_ptr<grpc::Server> StartLocalServer(VssDatabrokerServiceImpl& svc, int& out_port) {
  out_port = 0;
  grpc::ServerBuilder builder;
  builder.AddListeningPort("127.0.0.1:0", grpc::InsecureServerCredentials(), &out_port);
  builder.RegisterService(&svc);
  return builder.BuildAndStart();
}

void RecordTrace(std::vector<anl::core::TraceTimestamps>& traces, uint64_t seq, uint64_t t0,
                 uint64_t t1, uint32_t payload_bytes, uint32_t overhead_bytes) {
  anl::core::TraceTimestamps ts{};
  ts.trace_id = seq;
  ts.msg_seq_id = seq;
  ts.signal_id = 0x7100ULL + (seq % 64);
  ts.payload_bytes = payload_bytes;
  ts.wire_bytes = payload_bytes + overhead_bytes;
  ts.t0_proto_tx_ns = t0;
  ts.t1_bus_rx_ns = std::max(t0, t1);
  ts.FillRemainingFrom(ts.t0_proto_tx_ns);
  traces.push_back(ts);
}

void ExecuteUnary(anl::proto::VssDatabrokerService::Stub& stub, const GrpcVssRunConfig& cfg,
                  GrpcVssExchangeResult& res) {
  const uint32_t count = std::max<uint32_t>(1, cfg.message_count);
  bool all_matched = true;
  for (uint32_t i = 0; i < count; ++i) {
    const std::string expected_payload(cfg.payload_bytes, static_cast<char>('A' + (i % 26)));
    anl::proto::PublishValueRequest preq;
    auto* sig = preq.mutable_signal();
    sig->set_path(cfg.vss_path);
    sig->set_seq_id(i + 1);
    sig->set_double_val(45.0 + static_cast<double>(i));
    sig->set_payload(expected_payload);

    grpc::ClientContext pctx;
    pctx.set_deadline(std::chrono::system_clock::now() +
                      std::chrono::milliseconds(cfg.deadline_ms));
    anl::proto::PublishValueResponse presp;
    const uint64_t t0 = SteadyNowNs();
    sig->set_t0_proto_tx_ns(t0);
    const grpc::Status pst = stub.PublishValue(&pctx, preq, &presp);
    res.grpc_status_code = static_cast<int32_t>(pst.error_code());
    res.grpc_status_message = pst.error_message();
    if (!pst.ok() || !presp.accepted()) {
      res.error = "PublishValue 失敗: " + pst.error_message();
      return;
    }
    ++res.sent_count;

    grpc::ClientContext gctx;
    gctx.set_deadline(std::chrono::system_clock::now() +
                      std::chrono::milliseconds(cfg.deadline_ms));
    anl::proto::GetValueRequest greq;
    greq.set_path(cfg.vss_path);
    anl::proto::GetValueResponse gresp;
    const grpc::Status gst = stub.GetValue(&gctx, greq, &gresp);
    const uint64_t t1 = SteadyNowNs();
    res.grpc_status_code = static_cast<int32_t>(gst.error_code());
    res.grpc_status_message = gst.error_message();
    if (!gst.ok() || !gresp.found()) {
      res.error = "GetValue 失敗: " + gst.error_message();
      return;
    }
    if (gresp.signal().payload() != expected_payload) {
      all_matched = false;
    }
    ++res.received_count;
    RecordTrace(res.traces, i + 1, t0, t1, cfg.payload_bytes, 44);
  }
  res.payload_matched = all_matched;
  res.ok = all_matched && (res.received_count == count);
}

void ExecuteServerStream(anl::proto::VssDatabrokerService::Stub& stub, const GrpcVssRunConfig& cfg,
                         GrpcVssExchangeResult& res) {
  const uint32_t count = std::max<uint32_t>(1, cfg.message_count);
  anl::proto::SubscribeSignalsRequest req;
  req.add_paths(cfg.vss_path);
  req.set_max_events(count);
  req.set_interval_us(cfg.interval_us);
  req.set_payload_bytes(cfg.payload_bytes);

  grpc::ClientContext ctx;
  ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(cfg.deadline_ms));
  auto reader = stub.SubscribeSignals(&ctx, req);
  anl::proto::VssSignalValue item;
  bool all_matched = true;
  uint32_t idx = 0;
  while (reader->Read(&item)) {
    const uint64_t t1 = SteadyNowNs();
    const std::string expected_payload(cfg.payload_bytes, static_cast<char>('0' + (idx % 10)));
    if (cfg.payload_bytes > 0 && item.payload() != expected_payload) {
      all_matched = false;
    }
    ++idx;
    ++res.received_count;
    RecordTrace(res.traces, idx, item.t0_proto_tx_ns(), t1, cfg.payload_bytes, 24);
  }
  res.sent_count = res.received_count;
  const grpc::Status st = reader->Finish();
  res.grpc_status_code = static_cast<int32_t>(st.error_code());
  res.grpc_status_message = st.error_message();
  res.payload_matched = all_matched && (res.received_count == count);
  res.ok = st.ok() && res.payload_matched;
  if (!st.ok()) {
    res.error = "SubscribeSignals 失敗: " + st.error_message();
  }
}

void ExecuteClientStream(anl::proto::VssDatabrokerService::Stub& stub, const GrpcVssRunConfig& cfg,
                         GrpcVssExchangeResult& res) {
  const uint32_t count = std::max<uint32_t>(1, cfg.message_count);
  grpc::ClientContext ctx;
  ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(cfg.deadline_ms));
  anl::proto::PushStreamSummary summary;
  auto writer = stub.PushSignalStream(&ctx, &summary);
  const uint64_t t0_start = SteadyNowNs();
  for (uint32_t i = 0; i < count; ++i) {
    anl::proto::VssSignalValue item;
    item.set_path(cfg.vss_path);
    item.set_seq_id(i + 1);
    item.set_t0_proto_tx_ns(SteadyNowNs());
    item.set_double_val(30.0 + static_cast<double>(i));
    item.set_payload(std::string(cfg.payload_bytes, static_cast<char>('a' + (i % 26))));
    if (!writer->Write(item)) {
      break;
    }
    ++res.sent_count;
  }
  writer->WritesDone();
  const grpc::Status st = writer->Finish();
  const uint64_t t1_end = SteadyNowNs();
  res.grpc_status_code = static_cast<int32_t>(st.error_code());
  res.grpc_status_message = st.error_message();
  res.received_count = summary.received_count();
  res.payload_matched =
      (summary.received_count() == count) &&
      (summary.total_payload_bytes() == static_cast<uint64_t>(count) * cfg.payload_bytes);
  res.ok = st.ok() && res.payload_matched;
  if (!st.ok()) {
    res.error = "PushSignalStream 失敗: " + st.error_message();
    return;
  }
  const uint64_t total_ns = (t1_end >= t0_start) ? (t1_end - t0_start) : 0ULL;
  const uint64_t per_msg_ns = total_ns / count;
  for (uint32_t i = 0; i < count; ++i) {
    RecordTrace(res.traces, i + 1, t0_start + per_msg_ns * i, t0_start + per_msg_ns * (i + 1),
                cfg.payload_bytes, 24);
  }
}

void ExecuteUnavailableScenario(const GrpcVssRunConfig& cfg, GrpcVssExchangeResult& res) {
  auto channel = grpc::CreateChannel("127.0.0.1:59997", grpc::InsecureChannelCredentials());
  auto stub = anl::proto::VssDatabrokerService::NewStub(channel);
  grpc::ClientContext ctx;
  ctx.set_deadline(std::chrono::system_clock::now() +
                   std::chrono::milliseconds(std::min<uint32_t>(cfg.deadline_ms, 250)));
  anl::proto::GetValueRequest req;
  req.set_path(cfg.vss_path);
  anl::proto::GetValueResponse resp;
  const grpc::Status st = stub->GetValue(&ctx, req, &resp);
  res.grpc_status_code = static_cast<int32_t>(st.error_code());
  res.grpc_status_message = st.error_message();
  res.ok = (st.error_code() == grpc::StatusCode::UNAVAILABLE ||
            st.error_code() == grpc::StatusCode::DEADLINE_EXCEEDED);
  if (!res.ok) {
    res.error = "期待した UNAVAILABLE/DEADLINE_EXCEEDED ではありません: " + st.error_message();
  }
}

}  // namespace

GrpcVssMode GrpcVssAdapter::ParseMode(const std::string& mode_text) noexcept {
  if (mode_text == "unary") return GrpcVssMode::kUnary;
  if (mode_text == "client_stream") return GrpcVssMode::kClientStream;
  return GrpcVssMode::kServerStream;
}

bool GrpcVssAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool GrpcVssAdapter::Start() {
  started_ = true;
  return true;
}

void GrpcVssAdapter::Stop() { started_ = false; }

bool GrpcVssAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "GrpcVssAdapter が未起動です";
    return false;
  }
  if (on_receive_) on_receive_(env);
  return true;
}

void GrpcVssAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities GrpcVssAdapter::GetCapabilities() const {
  return {"grpc_vss", false, true, true, false, true, 65536};
}

GrpcVssExchangeResult GrpcVssAdapter::RunLoopbackExchange(const GrpcVssRunConfig& run_cfg) {
  GrpcVssExchangeResult res;
  if (run_cfg.scenario_mode == "unavailable") {
    ExecuteUnavailableScenario(run_cfg, res);
    return res;
  }

  VssDatabrokerServiceImpl svc;
  int port = 0;
  auto server = StartLocalServer(svc, port);
  if (!server || port <= 0) {
    res.error = "gRPC Databroker ローカルサーバー起動失敗";
    return res;
  }

  auto channel =
      grpc::CreateChannel("127.0.0.1:" + std::to_string(port), grpc::InsecureChannelCredentials());
  auto stub = anl::proto::VssDatabrokerService::NewStub(channel);
  res.connected = true;

  if (run_cfg.scenario_mode == "deadline_exceeded") {
    anl::proto::SubscribeSignalsRequest req;
    req.add_paths(run_cfg.vss_path);
    req.set_max_events(1);
    req.set_simulate_stall(true);
    req.set_stall_ms(400);
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(60));
    auto reader = stub->SubscribeSignals(&ctx, req);
    anl::proto::VssSignalValue dummy;
    while (reader->Read(&dummy)) {
    }
    const grpc::Status st = reader->Finish();
    res.grpc_status_code = static_cast<int32_t>(st.error_code());
    res.grpc_status_message = st.error_message();
    res.ok = (st.error_code() == grpc::StatusCode::DEADLINE_EXCEEDED);
  } else if (run_cfg.scenario_mode == "permission_denied") {
    anl::proto::ActuateRequest req;
    req.set_path("Vehicle.Speed");
    req.set_authorized(false);
    req.mutable_desired()->set_double_val(100.0);
    anl::proto::ActuateResponse resp;
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(2000));
    const grpc::Status st = stub->Actuate(&ctx, req, &resp);
    res.grpc_status_code = static_cast<int32_t>(st.error_code());
    res.grpc_status_message = st.error_message();
    res.ok = (st.error_code() == grpc::StatusCode::PERMISSION_DENIED) && !resp.applied();
  } else if (run_cfg.mode == GrpcVssMode::kUnary) {
    ExecuteUnary(*stub, run_cfg, res);
  } else if (run_cfg.mode == GrpcVssMode::kClientStream) {
    ExecuteClientStream(*stub, run_cfg, res);
  } else {
    ExecuteServerStream(*stub, run_cfg, res);
  }

  server->Shutdown();
  return res;
}

}  // namespace anl::adapters::grpc_vhal
