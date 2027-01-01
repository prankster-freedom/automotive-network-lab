import type { MetricsSnapshot } from '../api/types';

export interface TelemetryPoint {
  timestamp_ms: number;
  p50_us: number;
  p95_us: number;
  p99_us: number;
  max_us: number;
}

export interface HopBreakdownItem {
  id: string;
  label: string;
  shortLabel: string;
  p50_us: number;
  p99_us: number;
  share_pct: number;
  colorVar: string;
}

export const HOP_META = [
  { id: 'T1-T0', label: 'T1-T0 Wire / Bus', shortLabel: 'T1-T0', colorVar: 'var(--hop-1)' },
  { id: 'T2-T1', label: 'T2-T1 Ingress / VirtIO', shortLabel: 'T2-T1', colorVar: 'var(--hop-2)' },
  { id: 'T3-T2', label: 'T3-T2 HAL / Rate・VUR', shortLabel: 'T3-T2', colorVar: 'var(--hop-3)' },
  { id: 'T4-T3', label: 'T4-T3 IPC / Binder・RPMsg', shortLabel: 'T4-T3', colorVar: 'var(--hop-4)' },
  { id: 'T5-T4', label: 'T5-T4 App Sched / GC', shortLabel: 'T5-T4', colorVar: 'var(--hop-5)' },
] as const;

export function appendTelemetryPoint(
  history: TelemetryPoint[],
  snapshot: MetricsSnapshot,
  timestampMs: number,
  maxPoints = 60,
): TelemetryPoint[] {
  const next: TelemetryPoint = {
    timestamp_ms: timestampMs,
    p50_us: snapshot.total_latency.p50_us,
    p95_us: snapshot.total_latency.p95_us,
    p99_us: snapshot.total_latency.p99_us,
    max_us: snapshot.total_latency.max_us,
  };
  const merged = [...history, next];
  return merged.length > maxPoints ? merged.slice(merged.length - maxPoints) : merged;
}

export function buildHopBreakdown(snapshot: MetricsSnapshot): HopBreakdownItem[] {
  const p99Values = snapshot.segment_latency.map((s) => Math.max(0, s.p99_us));
  const sum = p99Values.reduce((acc, v) => acc + v, 0);

  return HOP_META.map((meta, idx) => {
    const p99 = p99Values[idx] ?? 0;
    const p50 = Math.max(0, snapshot.segment_latency[idx]?.p50_us ?? 0);
    const share_pct = sum > 1e-9 ? (p99 / sum) * 100 : 0;
    return {
      ...meta,
      p50_us: p50,
      p99_us: p99,
      share_pct,
    };
  });
}

export type LatencyUnit = 'µs' | 'ms';

export function chooseLatencyUnit(valuesUs: readonly number[]): LatencyUnit {
  let maxVal = 0;
  for (const v of valuesUs) {
    if (Number.isFinite(v) && v > maxVal) {
      maxVal = v;
    }
  }
  return maxVal >= 10_000 ? 'ms' : 'µs';
}

export function formatLatencyInUnit(us: number, unit: LatencyUnit): { value: string; unit: LatencyUnit } {
  if (!Number.isFinite(us) || us < 0) {
    return { value: unit === 'ms' ? '0.00' : '0.0', unit };
  }
  if (unit === 'ms') {
    return { value: (us / 1000).toFixed(2), unit: 'ms' };
  }
  return { value: us.toFixed(1), unit: 'µs' };
}

export function formatLatencyUs(us: number): { value: string; unit: string } {
  const unit = chooseLatencyUnit([us]);
  return formatLatencyInUnit(us, unit);
}

export function formatBytes(bytes: number): string {
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
  return `${(bytes / (1024 * 1024)).toFixed(1)} MB`;
}
