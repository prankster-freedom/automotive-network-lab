#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/trace_timestamps.hpp"

namespace anl::platform {

struct SimulatedPacket {
  anl::core::TraceTimestamps timestamps{};
  uint64_t ready_time_ns = 0;
  uint32_t chunk_index = 0;
  uint32_t chunk_count = 1;
};

enum class JitterDistType : uint8_t {
  kNone = 0,
  kShiftedLogNormal = 1,
  kGamma = 2,
  kPareto = 3,
  kEmpiricalCdf = 4,
};

enum class OverflowPolicy : uint8_t {
  kBlock = 0,
  kDropTail = 1,
  kDropOldest = 2,
};

struct CdfPoint {
  double probability = 0.0;  // 0.0〜1.0（昇順）
  double value_us = 0.0;     // 遅延（µs、非負）
};

struct StageAConfig {
  bool enabled = false;
  double ingress_base_us = 0.0;
  std::size_t rx_batch_budget_pkts = 1;
  uint64_t rx_batch_timeout_us = 0;
};

struct StageBConfig {
  bool enabled = false;
  uint64_t min_interval_us = 0;
  bool enable_vur_filter = false;
  uint64_t event_batch_window_us = 0;
};

struct StageCConfig {
  bool enabled = false;
  uint32_t ipc_hops = 1;
  double ipc_base_per_hop_us = 0.0;
  double copy_gbps = 0.0;  // 0 でコピー時間なし
  std::size_t shm_threshold_bytes = 4096;
  std::size_t max_chunk_payload_bytes = 0;  // 0 で分割なし
  double shm_setup_overhead_us = 0.0;
};

struct StageDConfig {
  bool enabled = false;
  uint64_t seed = 1001;
  JitterDistType jitter_dist_type = JitterDistType::kNone;
  double jitter_median_us = 0.0;
  double jitter_sigma = 0.0;
  std::vector<CdfPoint> empirical_cdf_points;
  uint64_t stw_pause_interval_ms = 0;
  uint64_t stw_pause_duration_ms = 0;
  double contended_window_prob = 0.0;
  uint64_t contended_window_dur_ms = 0;
  double contended_latency_mult = 1.0;
  double cold_start_penalty_ms = 0.0;
  std::size_t max_queue_depth = 0;  // 0 で無制限
  OverflowPolicy overflow_policy = OverflowPolicy::kDropTail;
  double service_time_us = 0.0;  // HoL 玉突き計算用の単位サービス時間
};

struct PlatformProfileConfig {
  std::string name = "NativeBaseline";
  std::string evidence_note;
  StageAConfig stage_a;
  StageBConfig stage_b;
  StageCConfig stage_c;
  StageDConfig stage_d;
};

// 対称アタッチ可能な 4 段直列ステージ共通契約（ARC-PLAT-002）。
class IPlatformImpairmentStage {
 public:
  virtual ~IPlatformImpairmentStage() = default;

  virtual void ProcessStage(const SimulatedPacket& pkt, uint64_t now_ns,
                            std::vector<SimulatedPacket>& out_ready) = 0;
  virtual void FlushDueBatches(uint64_t now_ns, std::vector<SimulatedPacket>& out_ready) = 0;
  virtual void SetEnabled(bool enabled) noexcept = 0;
  [[nodiscard]] virtual bool IsEnabled() const noexcept = 0;
  [[nodiscard]] virtual const char* Name() const noexcept = 0;
};

// Stage A: T1 -> T2（ドライバ / IST / VirtIO 受信バッチ）
class IngressBatchStage final : public IPlatformImpairmentStage {
 public:
  explicit IngressBatchStage(StageAConfig cfg = {});

  void ProcessStage(const SimulatedPacket& pkt, uint64_t now_ns,
                    std::vector<SimulatedPacket>& out_ready) override;
  void FlushDueBatches(uint64_t now_ns, std::vector<SimulatedPacket>& out_ready) override;
  void SetEnabled(bool enabled) noexcept override { cfg_.enabled = enabled; }
  [[nodiscard]] bool IsEnabled() const noexcept override { return cfg_.enabled; }
  [[nodiscard]] const char* Name() const noexcept override { return "StageA_Ingress"; }

 private:
  void ReleaseBatch(uint64_t release_ns, std::vector<SimulatedPacket>& out_ready);

  StageAConfig cfg_;
  std::vector<SimulatedPacket> pending_;
  uint64_t batch_deadline_ns_ = 0;
};

// Stage B: T2 -> T3（レート制限・VUR 値不変間引き・イベントバッチ）
class RateAndVurFilterStage final : public IPlatformImpairmentStage {
 public:
  explicit RateAndVurFilterStage(StageBConfig cfg = {});

  void ProcessStage(const SimulatedPacket& pkt, uint64_t now_ns,
                    std::vector<SimulatedPacket>& out_ready) override;
  void FlushDueBatches(uint64_t now_ns, std::vector<SimulatedPacket>& out_ready) override;
  void SetEnabled(bool enabled) noexcept override { cfg_.enabled = enabled; }
  [[nodiscard]] bool IsEnabled() const noexcept override { return cfg_.enabled; }
  [[nodiscard]] const char* Name() const noexcept override { return "StageB_RateVur"; }

  [[nodiscard]] uint64_t FilteredCount() const noexcept { return filtered_count_; }

 private:
  StageBConfig cfg_;
  std::unordered_map<uint64_t, uint64_t> last_emit_by_signal_;
  std::vector<SimulatedPacket> pending_;
  uint64_t batch_deadline_ns_ = 0;
  uint64_t filtered_count_ = 0;
};

// Stage C: T3 -> T4（IPC ホップ・コピー・SHM 切替・チャンク分割 1->M）
class IpcSerializationStage final : public IPlatformImpairmentStage {
 public:
  explicit IpcSerializationStage(StageCConfig cfg = {});

  void ProcessStage(const SimulatedPacket& pkt, uint64_t now_ns,
                    std::vector<SimulatedPacket>& out_ready) override;
  void FlushDueBatches(uint64_t now_ns, std::vector<SimulatedPacket>& out_ready) override;
  void SetEnabled(bool enabled) noexcept override { cfg_.enabled = enabled; }
  [[nodiscard]] bool IsEnabled() const noexcept override { return cfg_.enabled; }
  [[nodiscard]] const char* Name() const noexcept override { return "StageC_Ipc"; }

 private:
  StageCConfig cfg_;
};

// Stage D: T4 -> T5（非負分布ジッタ・2 状態マルコフ競合窓・STW 停止・HoL・キュー上限）
class SchedulerQueueStage final : public IPlatformImpairmentStage {
 public:
  explicit SchedulerQueueStage(StageDConfig cfg = {});

  void ProcessStage(const SimulatedPacket& pkt, uint64_t now_ns,
                    std::vector<SimulatedPacket>& out_ready) override;
  void FlushDueBatches(uint64_t now_ns, std::vector<SimulatedPacket>& out_ready) override;
  void SetEnabled(bool enabled) noexcept override { cfg_.enabled = enabled; }
  [[nodiscard]] bool IsEnabled() const noexcept override { return cfg_.enabled; }
  [[nodiscard]] const char* Name() const noexcept override { return "StageD_Scheduler"; }

  [[nodiscard]] uint64_t DroppedCount() const noexcept { return dropped_count_; }
  [[nodiscard]] uint64_t BlockedCount() const noexcept { return blocked_count_; }
  [[nodiscard]] std::size_t QueueDepth() const noexcept { return in_flight_.size(); }

 private:
  [[nodiscard]] double SampleJitterUs();
  [[nodiscard]] uint64_t ComputeStwPenaltyNs(uint64_t arrival_ns) const noexcept;
  void DrainCompletedLocked(uint64_t now_ns);

  StageDConfig cfg_;
  std::mt19937_64 rng_;
  bool cold_start_done_ = false;
  bool in_contended_window_ = false;
  uint64_t contended_until_ns_ = 0;
  uint64_t last_done_ns_ = 0;
  uint64_t dropped_count_ = 0;
  uint64_t blocked_count_ = 0;
  std::deque<uint64_t> in_flight_;
};

// 単一 Platform Profile を構成する 4 段直列パイプライン。
class PlatformPipeline {
 public:
  explicit PlatformPipeline(const PlatformProfileConfig& cfg);

  void ProcessPacket(const SimulatedPacket& pkt, uint64_t now_ns,
                     std::vector<SimulatedPacket>& out_ready);
  void FlushAllDue(uint64_t now_ns, std::vector<SimulatedPacket>& out_ready);

  void SetStageEnabled(std::size_t stage_index, bool enabled) noexcept;
  [[nodiscard]] bool IsStageEnabled(std::size_t stage_index) const noexcept;
  [[nodiscard]] const std::string& ProfileName() const noexcept { return name_; }

  [[nodiscard]] uint64_t StageBFilteredCount() const noexcept {
    return stage_b_ ? stage_b_->FilteredCount() : 0;
  }
  [[nodiscard]] uint64_t StageDDroppedCount() const noexcept {
    return stage_d_ ? stage_d_->DroppedCount() : 0;
  }

 private:
  std::string name_;
  std::unique_ptr<IngressBatchStage> stage_a_;
  std::unique_ptr<RateAndVurFilterStage> stage_b_;
  std::unique_ptr<IpcSerializationStage> stage_c_;
  std::unique_ptr<SchedulerQueueStage> stage_d_;
};

// Egress / Bridge / Ingress 等の複数プロファイルを対称に直列合成するパイプライン。
class CompositePlatformPipeline {
 public:
  void AddPipeline(std::unique_ptr<PlatformPipeline> pipeline);
  void ProcessPacket(const SimulatedPacket& pkt, uint64_t now_ns,
                     std::vector<SimulatedPacket>& out_ready);
  void FlushAllDue(uint64_t now_ns, std::vector<SimulatedPacket>& out_ready);
  [[nodiscard]] std::size_t PipelineCount() const noexcept { return pipelines_.size(); }

 private:
  std::vector<std::unique_ptr<PlatformPipeline>> pipelines_;
};

// EmpiricalCDF 配列の昇順性と範囲を検証する純粋関数。
[[nodiscard]] bool ValidateEmpiricalCdf(const std::vector<CdfPoint>& points) noexcept;

// 一様乱数 u ∈ [0, 1] から EmpiricalCDF を線形補間評価する純粋関数。
[[nodiscard]] double EvaluateEmpiricalCdfUs(const std::vector<CdfPoint>& points, double u) noexcept;

}  // namespace anl::platform
