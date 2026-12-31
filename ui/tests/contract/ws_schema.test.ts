import { describe, expect, it } from 'vitest';
import { isValidTelemetryMessage } from '../../src/api/client';

describe('WebSocket telemetry JSON contract (ARC-UI-001)', () => {
  it('accepts valid telemetry payload matching tools/schemas/telemetry.schema.json', () => {
    const msg = {
      type: 'telemetry',
      run_id: 'run-1-canfd_zcu_1722_someip',
      status: 'running',
      timestamp_ms: 1798722500000,
      snapshot: {
        run_id: 'run-1-canfd_zcu_1722_someip',
        scenario_id: 'canfd_zcu_1722_someip',
        profile_name: 'NativeBaseline',
        sample_count: 16,
        dropped_count: 0,
        ring_dropped_count: 0,
        duration_sec: 0.5,
        messages_per_sec: 32,
        effective_payload_mbps: 0.012,
        header_overhead_ratio: 0.4,
        loss_rate: 0,
        cpu_percent: 1.5,
        working_set_bytes: 12_000_000,
        total_latency: { p50_us: 120, p95_us: 180, p99_us: 210, max_us: 240 },
        segment_latency: [{}, {}, {}, {}, {}],
      },
      impairment: {
        extra_delay_us: 0,
        jitter_us: 0,
        loss_rate: 0,
        stage_enabled: [true, true, true, true],
      },
    };
    expect(isValidTelemetryMessage(msg)).toBe(true);
  });

  it('rejects malformed or partial messages', () => {
    expect(isValidTelemetryMessage(null)).toBe(false);
    expect(isValidTelemetryMessage({ type: 'connected' })).toBe(false);
    expect(
      isValidTelemetryMessage({
        type: 'telemetry',
        run_id: 'r1',
        status: 'running',
        timestamp_ms: 1,
        snapshot: { total_latency: {}, segment_latency: [{}] },
        impairment: { stage_enabled: [true, true, true, true] },
      }),
    ).toBe(false);
  });
});
