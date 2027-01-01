import type { LatencyDeltaUs, LatencyStatsUs, MetricsDiffResult, MetricsSnapshot } from '../api/types';

export function safeDeltaPct(baseline: number, candidate: number): number {
  if (Math.abs(baseline) < 1e-9) {
    return 0;
  }
  return ((candidate - baseline) / baseline) * 100;
}

export function diffLatencyStats(base: LatencyStatsUs, cand: LatencyStatsUs): LatencyDeltaUs {
  return {
    p50_delta_us: cand.p50_us - base.p50_us,
    p50_delta_pct: safeDeltaPct(base.p50_us, cand.p50_us),
    p95_delta_us: cand.p95_us - base.p95_us,
    p95_delta_pct: safeDeltaPct(base.p95_us, cand.p95_us),
    p99_delta_us: cand.p99_us - base.p99_us,
    p99_delta_pct: safeDeltaPct(base.p99_us, cand.p99_us),
    max_delta_us: cand.max_us - base.max_us,
    max_delta_pct: safeDeltaPct(base.max_us, cand.max_us),
    mean_delta_us: cand.mean_us - base.mean_us,
    mean_delta_pct: safeDeltaPct(base.mean_us, cand.mean_us),
  };
}

export function computeMetricsDiff(
  baseline: MetricsSnapshot,
  candidate: MetricsSnapshot,
): MetricsDiffResult {
  const seg = [0, 1, 2, 3, 4].map((i) =>
    diffLatencyStats(baseline.segment_latency[i], candidate.segment_latency[i]),
  ) as [LatencyDeltaUs, LatencyDeltaUs, LatencyDeltaUs, LatencyDeltaUs, LatencyDeltaUs];

  return {
    baseline_run_id: baseline.run_id,
    candidate_run_id: candidate.run_id,
    scenario_id: candidate.scenario_id || baseline.scenario_id,
    baseline_profile: baseline.profile_name,
    candidate_profile: candidate.profile_name,
    messages_per_sec_delta: candidate.messages_per_sec - baseline.messages_per_sec,
    messages_per_sec_delta_pct: safeDeltaPct(baseline.messages_per_sec, candidate.messages_per_sec),
    effective_payload_mbps_delta: candidate.effective_payload_mbps - baseline.effective_payload_mbps,
    effective_payload_mbps_delta_pct: safeDeltaPct(
      baseline.effective_payload_mbps,
      candidate.effective_payload_mbps,
    ),
    header_overhead_ratio_delta: candidate.header_overhead_ratio - baseline.header_overhead_ratio,
    loss_rate_delta: candidate.loss_rate - baseline.loss_rate,
    total_latency: diffLatencyStats(baseline.total_latency, candidate.total_latency),
    segment_latency: seg,
    baseline_snapshot: baseline,
    candidate_snapshot: candidate,
  };
}

export function formatSignedDelta(value: number, unit: string, digits = 1): string {
  const sign = value > 0 ? '+' : '';
  return `${sign}${value.toFixed(digits)} ${unit}`;
}

export function formatSignedDeltaInUnit(deltaUs: number, unit: 'µs' | 'ms'): string {
  if (unit === 'ms') {
    return formatSignedDelta(deltaUs / 1000, 'ms', 2);
  }
  return formatSignedDelta(deltaUs, 'µs', 1);
}

export function formatSignedPct(pct: number): string {
  const sign = pct > 0 ? '+' : '';
  return `${sign}${pct.toFixed(1)}%`;
}
