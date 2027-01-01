#include "adapters/grpc_vhal/vhal_adapter.hpp"

#include <grpcpp/grpcpp.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>

#include "automotive_vss_vhal.grpc.pb.h"
#include "platform/platform_presets.hpp"
#include "platform/platform_stage.hpp"

namespace anl::adapters::grpc_vhal {
namespace {

uint64_t SteadyNowNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

anl::proto::VhalProtoStatus ToProtoStatus(VhalStatusCode st) noexcept {
  switch (st) {
    case VhalStatusCode::kOk:
      return anl::proto::VHAL_PROTO_OK;
    case VhalStatusCode::kTryAgain:
      return anl::proto::VHAL_PROTO_TRY_AGAIN;
    case VhalStatusCode::kInvalidArg:
      return anl::proto::VHAL_PROTO_INVALID_ARG;
    case VhalStatusCode::kNotAvailable:
      return anl::proto::VHAL_PROTO_NOT_AVAILABLE;
    case VhalStatusCode::kAccessDenied:
      return anl::proto::VHAL_PROTO_ACCESS_DENIED;
    case VhalStatusCode::kInternalError:
      return anl::proto::VHAL_PROTO_INTERNAL_ERROR;
  }
  return anl::proto::VHAL_PROTO_INTERNAL_ERROR;
}

VhalStatusCode FromProtoStatus(anl::proto::VhalProtoStatus st) noexcept {
  switch (st) {
    case anl::proto::VHAL_PROTO_OK:
      return VhalStatusCode::kOk;
    case anl::proto::VHAL_PROTO_TRY_AGAIN:
      return VhalStatusCode::kTryAgain;
    case anl::proto::VHAL_PROTO_INVALID_ARG:
      return VhalStatusCode::kInvalidArg;
    case anl::proto::VHAL_PROTO_NOT_AVAILABLE:
      return VhalStatusCode::kNotAvailable;
    case anl::proto::VHAL_PROTO_ACCESS_DENIED:
      return VhalStatusCode::kAccessDenied;
    default:
      return VhalStatusCode::kInternalError;
  }
}

void FillProtoValue(const VhalPropertyValue& src, anl::proto::VhalPropValueMsg* dst) {
  dst->set_prop_id(src.prop_id);
  dst->set_area_id(src.area_id);
  dst->set_timestamp_ns(src.timestamp_ns);
  dst->set_trace_id(src.trace_id);
  dst->set_used_shm_large_parcelable(src.used_shm_large_parcelable);
  dst->set_string_value(src.string_value);
  for (const int32_t v : src.int32_values) dst->add_int32_values(v);
  for (const float v : src.float_values) dst->add_float_values(v);
  if (!src.byte_values.empty()) {
    dst->set_byte_values(reinterpret_cast<const char*>(src.byte_values.data()),
                         src.byte_values.size());
  }
}

VhalPropertyValue FromProtoValue(const anl::proto::VhalPropValueMsg& src) {
  VhalPropertyValue dst;
  dst.prop_id = src.prop_id();
  dst.area_id = src.area_id();
  dst.timestamp_ns = src.timestamp_ns();
  dst.trace_id = src.trace_id();
  dst.used_shm_large_parcelable = src.used_shm_large_parcelable();
  dst.string_value = src.string_value();
  for (int i = 0; i < src.int32_values_size(); ++i) {
    dst.int32_values.push_back(src.int32_values(i));
  }
  for (int i = 0; i < src.float_values_size(); ++i) {
    dst.float_values.push_back(src.float_values(i));
  }
  const auto& bytes = src.byte_values();
  if (!bytes.empty()) {
    dst.byte_values.assign(reinterpret_cast<const uint8_t*>(bytes.data()),
                           reinterpret_cast<const uint8_t*>(bytes.data()) + bytes.size());
  }
  return dst;
}

// 定速区間（値不変 → VUR 抑制対象）と加減速区間を含む車速サンプル列を生成する。
std::vector<float> BuildSpeedSequence(uint32_t count) {
  std::vector<float> seq;
  seq.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t bucket = i % 5;
    if (bucket < 3) {
      // 3 連続同値で VUR の抑制効果を再現する
      seq.push_back(16.67f + static_cast<float>((i / 5) * 2));
    } else {
      seq.push_back(18.0f + static_cast<float>(i));
    }
  }
  return seq;
}

void ApplyPlatformBoundary(anl::core::TraceTimestamps& ts,
                           anl::platform::PlatformPipeline& pipeline, uint64_t vclock_ns,
                           std::vector<anl::core::TraceTimestamps>& out_traces) {
  anl::platform::SimulatedPacket pkt;
  pkt.timestamps = ts;
  pkt.ready_time_ns = vclock_ns;
  std::vector<anl::platform::SimulatedPacket> ready;
  pipeline.ProcessPacket(pkt, vclock_ns, ready);
  pipeline.FlushAllDue(vclock_ns + 20'000'000ULL, ready);
  if (ready.empty()) {
    out_traces.push_back(ts);
    return;
  }
  for (auto& rp : ready) {
    rp.timestamps.FillRemainingFrom(rp.timestamps.t0_proto_tx_ns);
    out_traces.push_back(rp.timestamps);
  }
}

anl::platform::PlatformPipeline MakePipeline(const VhalRunConfig& cfg) {
  anl::platform::PresetId pid = anl::platform::PresetId::kAaosVhalCarService;
  (void)anl::platform::TryParsePresetId(cfg.profile_name, pid);
  auto pcfg = anl::platform::MakePresetConfig(pid, cfg.seed);
  // VHAL 側で既に VUR/レート制限を実施しているため Stage B は重複抑制を避け無効化する。
  pcfg.stage_b.enabled = false;
  return anl::platform::PlatformPipeline(pcfg);
}

class RemoteVhalServiceImpl final : public anl::proto::RemoteVehicleHalService::Service {
 public:
  grpc::Status GetAllPropConfigs(grpc::ServerContext*, const anl::proto::VhalGetAllConfigsRequest*,
                                 anl::proto::VhalGetAllConfigsResponse* resp) override {
    std::lock_guard<std::mutex> lock(mtx_);
    for (const auto& c : engine_.GetAllPropConfigs()) {
      auto* dst = resp->add_configs();
      dst->set_prop_id(c.prop_id);
      dst->set_name(c.name);
      dst->set_access(static_cast<int32_t>(c.access));
      dst->set_change_mode(static_cast<int32_t>(c.change_mode));
      dst->set_min_sample_rate_hz(c.min_sample_rate_hz);
      dst->set_max_sample_rate_hz(c.max_sample_rate_hz);
      dst->set_supports_vur(c.supports_vur);
      dst->set_has_float_bounds(c.has_float_bounds);
      dst->set_min_float_value(c.min_float_value);
      dst->set_max_float_value(c.max_float_value);
      for (const int32_t area : c.area_ids) dst->add_area_ids(area);
    }
    return grpc::Status::OK;
  }

  grpc::Status GetValues(grpc::ServerContext*, const anl::proto::VhalGetValuesRequest* req,
                         anl::proto::VhalGetValuesResponse* resp) override {
    std::lock_guard<std::mutex> lock(mtx_);
    for (int i = 0; i < req->items_size(); ++i) {
      const auto& item = req->items(i);
      const auto r = engine_.GetValue(item.prop_id(), item.area_id());
      auto* out = resp->add_results();
      out->set_status(ToProtoStatus(r.status));
      out->set_error_message(r.message);
      if (r.status == VhalStatusCode::kOk) {
        FillProtoValue(r.value, out->mutable_value());
      }
    }
    return grpc::Status::OK;
  }

  grpc::Status SetValues(grpc::ServerContext*, const anl::proto::VhalSetValuesRequest* req,
                         anl::proto::VhalSetValuesResponse* resp) override {
    std::lock_guard<std::mutex> lock(mtx_);
    for (int i = 0; i < req->values_size(); ++i) {
      const auto r = engine_.SetValue(FromProtoValue(req->values(i)), false);
      auto* out = resp->add_results();
      out->set_prop_id(r.prop_id);
      out->set_area_id(r.area_id);
      out->set_status(ToProtoStatus(r.status));
      out->set_error_message(r.message);
    }
    return grpc::Status::OK;
  }

  grpc::Status StartPropertyValuesStream(
      grpc::ServerContext* ctx, const anl::proto::VhalStreamSubscribeRequest* req,
      grpc::ServerWriter<anl::proto::VhalStreamEventMsg>* writer) override {
    VhalSubscriptionState sub;
    {
      std::lock_guard<std::mutex> lock(mtx_);
      engine_.ResetStats();
      const auto st = engine_.ConfigureSubscription(
          req->prop_id(), req->area_id(), req->requested_sample_rate_hz(), req->enable_vur(), sub);
      if (st != VhalStatusCode::kOk) {
        return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "invalid VHAL subscription");
      }
    }

    const uint32_t count = std::max<uint32_t>(1, req->event_count());
    const bool is_large = (req->scenario_mode() == "large_parcelable");
    const auto speeds = BuildSpeedSequence(count);
    const int64_t step_ns =
        static_cast<int64_t>(std::max<uint32_t>(req->interval_us(), 10000)) * 1000LL;
    int64_t logical_ns = 1'000'000LL;

    uint64_t seq = 0;
    for (uint32_t i = 0; i < count; ++i) {
      if (ctx->IsCancelled()) break;
      VhalPropertyValue candidate;
      candidate.prop_id = req->prop_id();
      candidate.area_id = req->area_id();
      candidate.timestamp_ns = logical_ns;
      candidate.trace_id = i + 1;
      if (is_large) {
        const std::size_t n = std::max<std::size_t>(req->large_payload_bytes(), 4096);
        candidate.byte_values.assign(n, static_cast<uint8_t>(0xA0 + (i % 16)));
      } else {
        candidate.float_values = {speeds[i]};
      }

      bool emit = false;
      VhalEngineStats stats{};
      {
        std::lock_guard<std::mutex> lock(mtx_);
        (void)engine_.SetValue(candidate, true);
        emit = engine_.ShouldEmitEvent(sub, candidate);
        stats = engine_.Stats();
      }
      if (emit) {
        anl::proto::VhalStreamEventMsg ev;
        ev.set_seq_id(++seq);
        ev.set_t0_tx_ns(SteadyNowNs());
        ev.set_vur_filtered_total(stats.vur_filtered_count);
        ev.set_rate_limited_total(stats.rate_limited_count);
        ev.set_shm_parcelable_total(stats.shm_large_parcelable_count);
        FillProtoValue(candidate, ev.mutable_value());
        ev.mutable_value()->set_used_shm_large_parcelable(
            VhalPropertyEngine::EstimateParcelBytes(candidate) >= kLargeParcelableThresholdBytes);
        if (!writer->Write(ev)) break;
      }
      logical_ns += step_ns;
    }
    return grpc::Status::OK;
  }

 private:
  std::mutex mtx_;
  VhalPropertyEngine engine_;
};

VhalRunResult RunInprocScenario(const VhalRunConfig& cfg) {
  VhalRunResult res;
  VhalPropertyEngine engine;
  auto pipeline = MakePipeline(cfg);
  res.connected = true;
  res.config_count = static_cast<uint32_t>(engine.GetAllPropConfigs().size());

  if (cfg.scenario_mode == "access_denied") {
    VhalPropertyValue ro;
    ro.prop_id = vhal_prop::kPerfVehicleSpeed;
    ro.area_id = vhal_area::kGlobal;
    ro.float_values = {20.0f};
    const auto r = engine.SetValue(ro, false);
    res.last_status = r.status;
    res.last_message = r.message;
    res.ok = (r.status == VhalStatusCode::kAccessDenied);
    return res;
  }
  if (cfg.scenario_mode == "invalid_arg") {
    VhalPropertyValue bad;
    bad.prop_id = vhal_prop::kHvacTemperatureSet;
    bad.area_id = vhal_area::kSeatRow1Left;
    bad.float_values = {45.0f};
    const auto r = engine.SetValue(bad, false);
    res.last_status = r.status;
    res.last_message = r.message;
    res.ok = (r.status == VhalStatusCode::kInvalidArg);
    return res;
  }

  const bool is_large = (cfg.scenario_mode == "large_parcelable");
  const bool enable_vur = (cfg.scenario_mode != "vur_off");
  const int32_t prop_id =
      is_large ? vhal_prop::kClusterNavigationState : vhal_prop::kPerfVehicleSpeed;
  VhalSubscriptionState sub;
  const auto sub_st = engine.ConfigureSubscription(prop_id, vhal_area::kGlobal,
                                                   cfg.requested_sample_rate_hz, enable_vur, sub);
  if (sub_st != VhalStatusCode::kOk) {
    res.error = "VHAL 購読登録に失敗しました";
    return res;
  }

  const uint32_t count = std::max<uint32_t>(1, cfg.event_count);
  const auto speeds = BuildSpeedSequence(count);
  const int64_t step_ns = static_cast<int64_t>(std::max<uint32_t>(cfg.interval_us, 10000)) * 1000LL;
  uint64_t vclock_ns = 1'000'000ULL;

  for (uint32_t i = 0; i < count; ++i) {
    VhalPropertyValue val;
    val.prop_id = prop_id;
    val.area_id = vhal_area::kGlobal;
    val.timestamp_ns = static_cast<int64_t>(vclock_ns);
    val.trace_id = i + 1;
    if (is_large) {
      val.byte_values.assign(std::max<std::size_t>(cfg.large_payload_bytes, 4096),
                             static_cast<uint8_t>(0x50 + (i % 16)));
    } else {
      val.float_values = {speeds[i]};
    }
    ++res.injected_count;
    (void)engine.SetValue(val, true);
    if (engine.ShouldEmitEvent(sub, val)) {
      ++res.delivered_count;
      anl::core::TraceTimestamps ts{};
      ts.trace_id = i + 1;
      ts.msg_seq_id = res.delivered_count;
      ts.signal_id = static_cast<uint64_t>(prop_id);
      ts.payload_bytes = static_cast<uint32_t>(VhalPropertyEngine::EstimateParcelBytes(val));
      ts.wire_bytes = ts.payload_bytes + 24;
      ts.t0_proto_tx_ns = vclock_ns;
      ts.t1_bus_rx_ns = vclock_ns + 15'000ULL;
      ts.FillRemainingFrom(ts.t0_proto_tx_ns);
      ApplyPlatformBoundary(ts, pipeline, vclock_ns, res.traces);
    }
    vclock_ns += static_cast<uint64_t>(step_ns);
  }
  const auto st = engine.Stats();
  res.vur_filtered_count = st.vur_filtered_count;
  res.rate_limited_count = st.rate_limited_count;
  res.shm_large_parcelable_count = st.shm_large_parcelable_count;
  res.ok = (res.delivered_count > 0);
  return res;
}

}  // namespace

VhalTransportMode VhalAdapter::ParseMode(const std::string& mode_text) noexcept {
  if (mode_text == "inproc_aidl") return VhalTransportMode::kInprocAidl;
  return VhalTransportMode::kRemoteGrpc;
}

bool VhalAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool VhalAdapter::Start() {
  started_ = true;
  return true;
}

void VhalAdapter::Stop() { started_ = false; }

bool VhalAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "VhalAdapter が未起動です";
    return false;
  }
  if (on_receive_) on_receive_(env);
  return true;
}

void VhalAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities VhalAdapter::GetCapabilities() const {
  return {"vhal", false, true, true, false, true, 65536};
}

VhalRunResult VhalAdapter::RunVhalScenario(const VhalRunConfig& run_cfg) {
  if (run_cfg.transport_mode == VhalTransportMode::kInprocAidl) {
    return RunInprocScenario(run_cfg);
  }

  VhalRunResult res;
  RemoteVhalServiceImpl svc;
  int port = 0;
  grpc::ServerBuilder builder;
  builder.AddListeningPort("127.0.0.1:0", grpc::InsecureServerCredentials(), &port);
  builder.RegisterService(&svc);
  auto server = builder.BuildAndStart();
  if (!server || port <= 0) {
    res.error = "Remote VHAL gRPC サーバー起動失敗";
    return res;
  }

  auto channel =
      grpc::CreateChannel("127.0.0.1:" + std::to_string(port), grpc::InsecureChannelCredentials());
  auto stub = anl::proto::RemoteVehicleHalService::NewStub(channel);
  res.connected = true;

  {
    grpc::ClientContext ctx;
    anl::proto::VhalGetAllConfigsRequest req;
    anl::proto::VhalGetAllConfigsResponse resp;
    const auto st = stub->GetAllPropConfigs(&ctx, req, &resp);
    if (!st.ok()) {
      res.error = "GetAllPropConfigs 失敗: " + st.error_message();
      server->Shutdown();
      return res;
    }
    res.config_count = static_cast<uint32_t>(resp.configs_size());
  }

  if (run_cfg.scenario_mode == "access_denied" || run_cfg.scenario_mode == "invalid_arg") {
    grpc::ClientContext ctx;
    anl::proto::VhalSetValuesRequest req;
    auto* v = req.add_values();
    if (run_cfg.scenario_mode == "access_denied") {
      v->set_prop_id(vhal_prop::kPerfVehicleSpeed);
      v->set_area_id(vhal_area::kGlobal);
      v->add_float_values(25.0f);
    } else {
      v->set_prop_id(vhal_prop::kHvacTemperatureSet);
      v->set_area_id(vhal_area::kSeatRow1Left);
      v->add_float_values(45.0f);
    }
    anl::proto::VhalSetValuesResponse resp;
    const auto st = stub->SetValues(&ctx, req, &resp);
    if (st.ok() && resp.results_size() > 0) {
      res.last_status = FromProtoStatus(resp.results(0).status());
      res.last_message = resp.results(0).error_message();
      const auto expected = (run_cfg.scenario_mode == "access_denied")
                                ? VhalStatusCode::kAccessDenied
                                : VhalStatusCode::kInvalidArg;
      res.ok = (res.last_status == expected);
    } else {
      res.error = "SetValues 呼び出し失敗: " + st.error_message();
    }
    server->Shutdown();
    return res;
  }

  // 正常系では HVAC 書き込み疎通も 1 回確認する
  {
    grpc::ClientContext ctx;
    anl::proto::VhalSetValuesRequest req;
    auto* v = req.add_values();
    v->set_prop_id(vhal_prop::kHvacTemperatureSet);
    v->set_area_id(vhal_area::kSeatRow1Left);
    v->add_float_values(23.5f);
    anl::proto::VhalSetValuesResponse resp;
    (void)stub->SetValues(&ctx, req, &resp);
  }

  const bool is_large = (run_cfg.scenario_mode == "large_parcelable");
  const bool enable_vur = (run_cfg.scenario_mode != "vur_off");
  const int32_t prop_id =
      is_large ? vhal_prop::kClusterNavigationState : vhal_prop::kPerfVehicleSpeed;

  anl::proto::VhalStreamSubscribeRequest sreq;
  sreq.set_prop_id(prop_id);
  sreq.set_area_id(vhal_area::kGlobal);
  sreq.set_requested_sample_rate_hz(run_cfg.requested_sample_rate_hz);
  sreq.set_enable_vur(enable_vur);
  sreq.set_event_count(std::max<uint32_t>(1, run_cfg.event_count));
  sreq.set_interval_us(run_cfg.interval_us);
  sreq.set_scenario_mode(run_cfg.scenario_mode);
  sreq.set_large_payload_bytes(run_cfg.large_payload_bytes);
  res.injected_count = sreq.event_count();

  auto pipeline = MakePipeline(run_cfg);
  grpc::ClientContext sctx;
  sctx.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(5));
  auto reader = stub->StartPropertyValuesStream(&sctx, sreq);
  anl::proto::VhalStreamEventMsg ev;
  uint64_t vclock_ns = 1'000'000ULL;
  const uint64_t period_ns =
      static_cast<uint64_t>(std::max<uint32_t>(run_cfg.interval_us, 10000)) * 1000ULL;

  while (reader->Read(&ev)) {
    const uint64_t t1 = SteadyNowNs();
    const uint64_t wire_ns = (t1 >= ev.t0_tx_ns()) ? (t1 - ev.t0_tx_ns()) : 0ULL;
    ++res.delivered_count;
    res.vur_filtered_count = ev.vur_filtered_total();
    res.rate_limited_count = ev.rate_limited_total();
    res.shm_large_parcelable_count = ev.shm_parcelable_total();

    const uint32_t payload_len =
        static_cast<uint32_t>(ev.value().byte_values().size() +
                              static_cast<std::size_t>(ev.value().float_values_size()) * 4);
    anl::core::TraceTimestamps ts{};
    ts.trace_id = ev.seq_id();
    ts.msg_seq_id = ev.seq_id();
    ts.signal_id = static_cast<uint64_t>(prop_id);
    ts.payload_bytes = payload_len;
    ts.wire_bytes = payload_len + 32;
    ts.t0_proto_tx_ns = vclock_ns;
    ts.t1_bus_rx_ns = vclock_ns + std::max<uint64_t>(wire_ns, 1000ULL);
    ts.FillRemainingFrom(ts.t0_proto_tx_ns);
    ApplyPlatformBoundary(ts, pipeline, vclock_ns, res.traces);
    vclock_ns += period_ns;
  }

  const auto st = reader->Finish();
  server->Shutdown();
  if (!st.ok()) {
    res.error = "Remote VHAL Stream 失敗: " + st.error_message();
    return res;
  }
  res.ok = (res.delivered_count > 0);
  return res;
}

}  // namespace anl::adapters::grpc_vhal
