import { describe, expect, it } from 'vitest';
import type { MetricsSnapshot } from '../api/types';
import {
  computeMetricsDiff,
  formatSignedDelta,
  formatSignedDeltaInUnit,
  formatSignedPct,
  safeDeltaPct,
} from './diff';

function makeSnapshot(overrides: Partial<MetricsSnapshot> = {}): MetricsSnapshot {
  const zero = {
    count: 10,
    min_us: 10,
    p50_us: 100,
    p95_us: 150,
    p99_us: 200,
    p999_us: 220,
    max_us: 250,
    mean_us: 110,
    stddev_us: 15,
    iqr_us: 20,
    rfc3550_jitter_us: 5,
  };
  return {
    run_id: 'base',
    scenario_id: 'canfd_zcu_1722_someip',
    profile_name: 'NativeBaseline',
    sample_count: 32,
    dropped_count: 0,
    ring_dropped_count: 0,
    duration_sec: 1,
    messages_per_sec: 1000,
    effective_payload_mbps: 4.0,
    header_overhead_ratio: 0.2,
    loss_rate: 0,
    cpu_percent: 2.5,
    working_set_bytes: 16 * 1024 * 1024,
    total_latency: { ...zero },
    segment_latency: [{ ...zero }, { ...zero }, { ...zero }, { ...zero }, { ...zero }],
    clock_diag: {
      platform_name: 'Windows QPC',
      clock_frequency_hz: 10_000_000,
      median_call_cost_ns: 35,
      p99_call_cost_ns: 80,
      uncertainty_tick_ns: 100,
      likely_tsc_backed: true,
      timer_period_1ms_applied: true,
      power_throttling_disabled: true,
      high_res_waitable_timer_available: true,
      note: 'ok',
    },
    ...overrides,
  };
}

describe('diff pure logic', () => {
  it('handles zero baseline safely', () => {
    expect(safeDeltaPct(0, 120)).toBe(0);
    expect(safeDeltaPct(100, 150)).toBeCloseTo(50);
  });

  it('computes total and segment deltas accurately', () => {
    const base = makeSnapshot();
    const cand = makeSnapshot({
      run_id: 'cand',
      profile_name: 'AaosVhalCarService',
      messages_per_sec: 800,
      total_latency: { ...base.total_latency, p50_us: 150, p99_us: 500, max_us: 800 },
    });
    const diff = computeMetricsDiff(base, cand);
    expect(diff.total_latency.p50_delta_us).toBe(50);
    expect(diff.total_latency.p50_delta_pct).toBeCloseTo(50);
    expect(diff.total_latency.p99_delta_us).toBe(300);
    expect(diff.total_latency.p99_delta_pct).toBeCloseTo(150);
    expect(diff.messages_per_sec_delta).toBe(-200);
    expect(diff.messages_per_sec_delta_pct).toBeCloseTo(-20);
  });

  it('formats signed numbers cleanly', () => {
    expect(formatSignedDelta(12.34, 'µs')).toBe('+12.3 µs');
    expect(formatSignedDelta(-5, 'µs')).toBe('-5.0 µs');
    expect(formatSignedDeltaInUnit(18087.3, 'ms')).toBe('+18.09 ms');
    expect(formatSignedDeltaInUnit(-250.4, 'µs')).toBe('-250.4 µs');
    expect(formatSignedPct(25)).toBe('+25.0%');
    expect(formatSignedPct(-10.2)).toBe('-10.2%');
  });
});
