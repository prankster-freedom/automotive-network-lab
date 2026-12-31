#include "platform/platform_presets.hpp"

namespace anl::platform {

std::vector<PresetId> AllPresetIds() noexcept {
  return {
      PresetId::kNativeBaseline,          PresetId::kQnx8IoSockRt,
      PresetId::kQnx8AlloyKoreIntegrated, PresetId::kAaosVhalCarService,
      PresetId::kAaosSdvSomeIpVsock,      PresetId::kHypervisorVirtioNet,
      PresetId::kHypervisorVirtioCan,
  };
}

std::string_view PresetName(PresetId id) noexcept {
  switch (id) {
    case PresetId::kNativeBaseline:
      return "NativeBaseline";
    case PresetId::kQnx8IoSockRt:
      return "Qnx8IoSockRt";
    case PresetId::kQnx8AlloyKoreIntegrated:
      return "Qnx8AlloyKoreIntegrated";
    case PresetId::kAaosVhalCarService:
      return "AaosVhalCarService";
    case PresetId::kAaosSdvSomeIpVsock:
      return "AaosSdvSomeIpVsock";
    case PresetId::kHypervisorVirtioNet:
      return "HypervisorVirtioNet";
    case PresetId::kHypervisorVirtioCan:
      return "HypervisorVirtioCan";
  }
  return "Unknown";
}

bool TryParsePresetId(std::string_view name, PresetId& out_id) noexcept {
  for (const PresetId id : AllPresetIds()) {
    if (PresetName(id) == name) {
      out_id = id;
      return true;
    }
  }
  return false;
}

PlatformProfileConfig MakePresetConfig(PresetId id, uint64_t seed) {
  PlatformProfileConfig cfg;
  cfg.name = std::string(PresetName(id));
  cfg.stage_d.seed = seed;

  switch (id) {
    case PresetId::kNativeBaseline:
      cfg.evidence_note = "All stages disabled (baseline reference)";
      break;
    case PresetId::kQnx8IoSockRt:
      cfg.evidence_note = "IST 10-20 us, RT MsgSend p50~12 us/p99~31 us, rx_budget=16, depth=700";
      cfg.stage_a = {true, 15.0, 16, 200};
      cfg.stage_c = {true, 1, 12.0, 32.0, 4096, 0, 2.0};
      cfg.stage_d.enabled = true;
      cfg.stage_d.jitter_dist_type = JitterDistType::kShiftedLogNormal;
      cfg.stage_d.jitter_median_us = 12.0;
      cfg.stage_d.jitter_sigma = 0.40;
      cfg.stage_d.max_queue_depth = 700;
      cfg.stage_d.overflow_policy = OverflowPolicy::kBlock;
      cfg.stage_d.service_time_us = 5.0;
      break;
    case PresetId::kQnx8AlloyKoreIntegrated:
      cfg.evidence_note = "io-sock + lock-free SHM queue (one-way floor ~55 us)";
      cfg.stage_a = {true, 12.0, 16, 150};
      cfg.stage_c = {true, 1, 43.0, 64.0, 1024, 0, 1.5};
      cfg.stage_d.enabled = true;
      cfg.stage_d.jitter_dist_type = JitterDistType::kShiftedLogNormal;
      cfg.stage_d.jitter_median_us = 8.0;
      cfg.stage_d.jitter_sigma = 0.30;
      cfg.stage_d.service_time_us = 4.0;
      break;
    case PresetId::kAaosVhalCarService:
      cfg.evidence_note = "2-hop Binder (31-68 us), SHM >=4096 B, VHAL 100 Hz/VUR, STW 1.5 ms";
      cfg.stage_a = {true, 25.0, 8, 500};
      cfg.stage_b = {true, 10'000, true, 0};
      cfg.stage_c = {true, 2, 24.0, 16.0, 4096, 0, 12.0};
      cfg.stage_d.enabled = true;
      cfg.stage_d.jitter_dist_type = JitterDistType::kShiftedLogNormal;
      cfg.stage_d.jitter_median_us = 45.0;
      cfg.stage_d.jitter_sigma = 0.65;
      cfg.stage_d.stw_pause_interval_ms = 500;
      cfg.stage_d.stw_pause_duration_ms = 2;
      cfg.stage_d.service_time_us = 20.0;
      break;
    case PresetId::kAaosSdvSomeIpVsock:
      cfg.evidence_note = "ISdvGateway + vhost-vsock (RTT ~120-222 us)";
      cfg.stage_a = {true, 30.0, 8, 300};
      cfg.stage_c = {true, 2, 85.0, 12.0, 4096, 0, 15.0};
      cfg.stage_d.enabled = true;
      cfg.stage_d.jitter_dist_type = JitterDistType::kShiftedLogNormal;
      cfg.stage_d.jitter_median_us = 180.0;
      cfg.stage_d.jitter_sigma = 0.55;
      cfg.stage_d.service_time_us = 30.0;
      break;
    case PresetId::kHypervisorVirtioNet:
      cfg.evidence_note = "virtio-net + Bridge + non-RT vCPU preemption window (165 us - 4 ms)";
      cfg.stage_a = {true, 20.0, 16, 250};
      cfg.stage_c = {true, 1, 22.0, 20.0, 4096, 0, 5.0};
      cfg.stage_d.enabled = true;
      cfg.stage_d.jitter_dist_type = JitterDistType::kShiftedLogNormal;
      cfg.stage_d.jitter_median_us = 40.0;
      cfg.stage_d.jitter_sigma = 0.60;
      cfg.stage_d.contended_window_prob = 0.05;
      cfg.stage_d.contended_window_dur_ms = 2;
      cfg.stage_d.contended_latency_mult = 6.0;
      cfg.stage_d.service_time_us = 15.0;
      break;
    case PresetId::kHypervisorVirtioCan:
      cfg.evidence_note = "virtio-can 3-queue (max_queue_depth=128) + host vCPU jitter";
      cfg.stage_a = {true, 35.0, 8, 250};
      cfg.stage_c = {true, 1, 18.0, 16.0, 4096, 0, 4.0};
      cfg.stage_d.enabled = true;
      cfg.stage_d.jitter_dist_type = JitterDistType::kShiftedLogNormal;
      cfg.stage_d.jitter_median_us = 30.0;
      cfg.stage_d.jitter_sigma = 0.55;
      cfg.stage_d.max_queue_depth = 128;
      cfg.stage_d.overflow_policy = OverflowPolicy::kDropTail;
      cfg.stage_d.service_time_us = 10.0;
      break;
  }
  return cfg;
}

}  // namespace anl::platform
