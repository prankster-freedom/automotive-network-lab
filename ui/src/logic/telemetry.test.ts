import { describe, expect, it } from 'vitest';
import type { MetricsSnapshot } from '../api/types';
import {
  appendTelemetryPoint,
  buildHopBreakdown,
  chooseLatencyUnit,
  formatBytes,
  formatLatencyInUnit,
  formatLatencyUs,
} from './telemetry';

function makeSnapWithSegments(segP99: [number, number, number, number, number]): MetricsSnapshot {
  const mk = (p99_us: number) => ({
    count: 10,
    min_us: p99_us * 0.5,
    p50_us: p99_us * 0.7,
    p95_us: p99_us * 0.9,
    p99_us,
    p999_us: p99_us,
    max_us: p99_us * 1.1,
    mean_us: p99_us * 0.75,
    stddev_us: 1,
    iqr_us: 1,
    rfc3550_jitter_us: 1,
  });
  return {
    run_id: 'r1',
    scenario_id: 'canfd_zcu_1722_someip',
    profile_name: 'NativeBaseline',
    sample_count: 10,
    dropped_count: 0,
    ring_dropped_count: 0,
    duration_sec: 1,
    messages_per_sec: 100,
    effective_payload_mbps: 1,
    header_overhead_ratio: 0.1,
    loss_rate: 0,
    cpu_percent: 1,
    working_set_bytes: 2048,
    total_latency: mk(segP99.reduce((a, b) => a + b, 0)),
    segment_latency: [mk(segP99[0]), mk(segP99[1]), mk(segP99[2]), mk(segP99[3]), mk(segP99[4])],
    clock_diag: {
      platform_name: 'Windows',
      clock_frequency_hz: 10_000_000,
      median_call_cost_ns: 30,
      p99_call_cost_ns: 60,
      uncertainty_tick_ns: 100,
      likely_tsc_backed: true,
      timer_period_1ms_applied: true,
      power_throttling_disabled: true,
      high_res_waitable_timer_available: true,
      note: '',
    },
  };
}

describe('telemetry pure logic', () => {
  it('caps history length to maxPoints', () => {
    const snap = makeSnapWithSegments([20, 10, 10, 30, 30]);
    let hist = appendTelemetryPoint([], snap, 1000, 3);
    hist = appendTelemetryPoint(hist, snap, 1100, 3);
    hist = appendTelemetryPoint(hist, snap, 1200, 3);
    hist = appendTelemetryPoint(hist, snap, 1300, 3);
    expect(hist).toHaveLength(3);
    expect(hist[0].timestamp_ms).toBe(1100);
    expect(hist[2].timestamp_ms).toBe(1300);
  });

  it('computes 6-boundary hop breakdown percentages summing to 100%', () => {
    const snap = makeSnapWithSegments([100, 50, 50, 100, 200]);
    const items = buildHopBreakdown(snap);
    expect(items).toHaveLength(5);
    expect(items[4].share_pct).toBeCloseTo(40);
    const totalPct = items.reduce((a, b) => a + b.share_pct, 0);
    expect(totalPct).toBeCloseTo(100);
  });

  it('formats latency units and byte sizes cleanly', () => {
    expect(formatLatencyUs(250.4)).toEqual({ value: '250.4', unit: 'µs' });
    expect(formatLatencyUs(12500)).toEqual({ value: '12.50', unit: 'ms' });
    expect(formatBytes(512)).toBe('512 B');
    expect(formatBytes(2048)).toBe('2.0 KB');
  });

  it('unifies unit selection across mixed-scale series', () => {
    expect(chooseLatencyUnit([120, 850, 9999])).toBe('µs');
    expect(chooseLatencyUnit([120, 7106.4, 10860])).toBe('ms');
    expect(formatLatencyInUnit(7106.4, 'ms')).toEqual({ value: '7.11', unit: 'ms' });
    expect(formatLatencyInUnit(0, 'ms')).toEqual({ value: '0.00', unit: 'ms' });
    expect(formatLatencyInUnit(-5, 'µs')).toEqual({ value: '0.0', unit: 'µs' });
  });
});
