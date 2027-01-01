export interface LatencyStatsUs {
  count: number;
  min_us: number;
  p50_us: number;
  p90_us?: number;
  p95_us: number;
  p99_us: number;
  p999_us: number;
  p9999_us?: number;
  max_us: number;
  mean_us: number;
  stddev_us: number;
  iqr_us: number;
  rfc3550_jitter_us: number;
}

export interface LatencyHistogramBucket {
  upper_bound_us: number;
  count: number;
  cumulative_pct: number;
  ccdf_pct: number;
}

export interface ClockDiagnostics {
  platform_name: string;
  clock_frequency_hz: number;
  median_call_cost_ns: number;
  p99_call_cost_ns: number;
  uncertainty_tick_ns: number;
  likely_tsc_backed: boolean;
  timer_period_1ms_applied: boolean;
  power_throttling_disabled: boolean;
  high_res_waitable_timer_available: boolean;
  note: string;
}

export interface MetricsSnapshot {
  run_id: string;
  scenario_id: string;
  profile_name: string;
  sample_count: number;
  dropped_count: number;
  ring_dropped_count: number;
  warmup_skipped_count?: number;
  non_monotonic_count?: number;
  deadline_us?: number;
  deadline_miss_count?: number;
  deadline_miss_rate?: number;
  duration_sec: number;
  messages_per_sec: number;
  effective_payload_mbps: number;
  header_overhead_ratio: number;
  loss_rate: number;
  cpu_percent: number;
  working_set_bytes: number;
  total_latency: LatencyStatsUs;
  segment_latency: [
    LatencyStatsUs,
    LatencyStatsUs,
    LatencyStatsUs,
    LatencyStatsUs,
    LatencyStatsUs,
  ];
  latency_histogram?: LatencyHistogramBucket[];
  clock_diag: ClockDiagnostics;
}

export interface RuntimeImpairmentConfig {
  extra_delay_us: number;
  jitter_us: number;
  loss_rate: number;
  stage_enabled: [boolean, boolean, boolean, boolean];
}

export interface TelemetryMessage {
  type: 'telemetry';
  run_id: string;
  status: 'running' | 'completed' | 'stopped' | 'error';
  timestamp_ms: number;
  snapshot: MetricsSnapshot;
  impairment: RuntimeImpairmentConfig;
}

export interface ScenarioNode {
  id: string;
  role: string;
  protocol_id: string;
  transport_mode: string;
  local_ip: string;
  local_port: number;
}

export interface ScenarioLink {
  id: string;
  source: string;
  target: string;
  protocol_id: string;
  bandwidth_bps: number;
  base_delay_us: number;
  jitter_us: number;
  loss_rate: number;
  profile_name: string;
}

export interface ScenarioDefinition {
  scenario_id: string;
  title: string;
  description: string;
  use_case: string;
  topology_kind: string;
  profile_name: string;
  nodes: ScenarioNode[];
  links: ScenarioLink[];
  traffic: {
    period_us: number;
    message_count: number;
    payload_bytes: number;
    continuous_interval_ms: number;
    seed: number;
    clock_strategy: 'virtual' | 'realtime';
    enable_vsomeip_hop: boolean;
  };
  thresholds: {
    max_p99_us: number;
    max_loss_rate: number;
  };
}

export interface HealthResponse {
  status: string;
  version: string;
  ws_url: string;
  clock_diag: ClockDiagnostics;
  presets: string[];
}

export interface StartRunRequest {
  scenario_id: string;
  profile_name: string;
  clock_strategy: 'virtual' | 'realtime';
  seed: number;
  has_seed: boolean;
  batch_mode?: boolean;
  extra_delay_us: number;
  jitter_us: number;
  loss_rate: number;
  stage_enabled: [boolean, boolean, boolean, boolean];
}

export interface StartRunResponse {
  run_id: string;
  scenario_id: string;
  profile_name: string;
  status: string;
  ws_url: string;
  clock_diag: ClockDiagnostics;
}

export interface ArtifactItem {
  name: string;
  path: string;
  download_url: string;
  size_bytes: number;
  exists: boolean;
}

export interface StopRunResponse {
  run_id: string;
  status: string;
  summary: MetricsSnapshot;
  artifacts: ArtifactItem[];
}

export interface RunListItem {
  run_id: string;
  scenario_id: string;
  profile_name: string;
  status: string;
  p99_us: number;
  p50_us: number;
  messages_per_sec: number;
  loss_rate: number;
}

export interface LatencyDeltaUs {
  p50_delta_us: number;
  p50_delta_pct: number;
  p95_delta_us: number;
  p95_delta_pct: number;
  p99_delta_us: number;
  p99_delta_pct: number;
  max_delta_us: number;
  max_delta_pct: number;
  mean_delta_us: number;
  mean_delta_pct: number;
}

export interface MetricsDiffResult {
  baseline_run_id: string;
  candidate_run_id: string;
  scenario_id: string;
  baseline_profile: string;
  candidate_profile: string;
  messages_per_sec_delta: number;
  messages_per_sec_delta_pct: number;
  effective_payload_mbps_delta: number;
  effective_payload_mbps_delta_pct: number;
  header_overhead_ratio_delta: number;
  loss_rate_delta: number;
  total_latency: LatencyDeltaUs;
  segment_latency: [
    LatencyDeltaUs,
    LatencyDeltaUs,
    LatencyDeltaUs,
    LatencyDeltaUs,
    LatencyDeltaUs,
  ];
  baseline_snapshot: MetricsSnapshot;
  candidate_snapshot: MetricsSnapshot;
}
