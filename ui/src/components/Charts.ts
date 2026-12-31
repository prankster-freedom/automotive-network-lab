import type { MetricsDiffResult } from '../api/types';
import { formatLatencyUs, type HopBreakdownItem, type TelemetryPoint } from '../logic/telemetry';

export function renderPercentileChartSvg(points: TelemetryPoint[]): string {
  const width = 460;
  const height = 210;
  const padL = 52;
  const padR = 14;
  const padT = 16;
  const padB = 26;
  const plotW = width - padL - padR;
  const plotH = height - padT - padB;

  if (points.length === 0) {
    return `
      <svg class="chart-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="レイテンシ分位点推移グラフ（データ待機中）">
        <rect x="${padL}" y="${padT}" width="${plotW}" height="${plotH}" rx="8" fill="none" stroke="var(--border-hairline)" stroke-dasharray="4 4"/>
        <text x="${width / 2}" y="${height / 2}" text-anchor="middle" fill="var(--ink-secondary)" font-size="12">実行開始後にリアルタイム分位点が表示されます</text>
      </svg>`;
  }

  const maxVal = Math.max(
    10,
    ...points.map((p) => Math.max(p.p99_us, p.p95_us, p.p50_us)),
  );
  const yMax = maxVal * 1.15;

  const toX = (idx: number): number =>
    points.length === 1 ? padL + plotW / 2 : padL + (idx / (points.length - 1)) * plotW;
  const toY = (val: number): number => padT + plotH - (Math.min(val, yMax) / yMax) * plotH;

  const polyline = (getter: (p: TelemetryPoint) => number): string =>
    points.map((p, i) => `${toX(i).toFixed(1)},${toY(getter(p)).toFixed(1)}`).join(' ');

  const gridLines = [0, 0.5, 1].map((ratio) => {
    const val = yMax * ratio;
    const y = toY(val);
    const fmt = formatLatencyUs(val);
    return `
      <line x1="${padL}" y1="${y.toFixed(1)}" x2="${width - padR}" y2="${y.toFixed(1)}" stroke="var(--border-hairline)" stroke-width="1"/>
      <text x="${padL - 6}" y="${(y + 4).toFixed(1)}" text-anchor="end" fill="var(--ink-secondary)" font-size="10" class="mono">${fmt.value}${fmt.unit}</text>
    `;
  });

  return `
    <svg class="chart-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="レイテンシ分位点の時系列推移">
      ${gridLines.join('')}
      <polyline fill="none" stroke="var(--secondary)" stroke-width="2" points="${polyline((p) => p.p50_us)}" />
      <polyline fill="none" stroke="var(--hop-4)" stroke-width="2" stroke-dasharray="5 3" points="${polyline((p) => p.p95_us)}" />
      <polyline fill="none" stroke="var(--primary)" stroke-width="2.6" points="${polyline((p) => p.p99_us)}" />
      <text x="${padL}" y="${height - 6}" fill="var(--ink-secondary)" font-size="10" class="mono">t-${points.length}</text>
      <text x="${width - padR}" y="${height - 6}" text-anchor="end" fill="var(--ink-secondary)" font-size="10" class="mono">最新</text>
    </svg>`;
}

export function renderHopBreakdownHtml(items: HopBreakdownItem[]): string {
  const barSegments = items
    .map(
      (item) =>
        `<div class="hop-segment" style="width:${Math.max(item.share_pct, item.p99_us > 0 ? 3 : 0).toFixed(1)}%;background:${item.colorVar}" title="${item.label}: ${item.p99_us.toFixed(1)} µs (${item.share_pct.toFixed(1)}%)"></div>`,
    )
    .join('');

  const rows = items
    .map((item) => {
      const p99 = formatLatencyUs(item.p99_us);
      return `
        <div class="hop-row">
          <span class="legend-swatch" style="background:${item.colorVar}"></span>
          <span class="hop-name">${item.label}</span>
          <span class="mono">${p99.value} ${p99.unit}</span>
          <span class="mono cell-meta">${item.share_pct.toFixed(0)}%</span>
        </div>`;
    })
    .join('');

  return `
    <div class="hop-stack-bar" role="img" aria-label="6 境界ホップ別 p99 遅延比率">${barSegments}</div>
    <div class="hop-list">${rows}</div>
  `;
}

export function renderCompareOverlaySvg(diff: MetricsDiffResult | null): string {
  const width = 480;
  const height = 148;
  if (!diff) {
    return `
      <svg class="chart-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="構成差分分布重ね合わせ（ラン未選択）">
        <rect x="8" y="8" width="${width - 16}" height="${height - 16}" rx="8" fill="none" stroke="var(--border-hairline)" stroke-dasharray="4 4"/>
        <text x="${width / 2}" y="${height / 2}" text-anchor="middle" fill="var(--ink-secondary)" font-size="12">2 件のランを選択して比較ボタンを押すと分布を重ね合わせます</text>
      </svg>`;
  }

  const metrics: Array<{ label: string; base: number; cand: number }> = [
    { label: 'p50', base: diff.baseline_snapshot.total_latency.p50_us, cand: diff.candidate_snapshot.total_latency.p50_us },
    { label: 'p95', base: diff.baseline_snapshot.total_latency.p95_us, cand: diff.candidate_snapshot.total_latency.p95_us },
    { label: 'p99', base: diff.baseline_snapshot.total_latency.p99_us, cand: diff.candidate_snapshot.total_latency.p99_us },
    { label: 'max', base: diff.baseline_snapshot.total_latency.max_us, cand: diff.candidate_snapshot.total_latency.max_us },
  ];
  const maxVal = Math.max(1, ...metrics.flatMap((m) => [m.base, m.cand]));
  const barX = 48;
  const barMaxW = 320;

  const rows = metrics.map((m, idx) => {
    const y = 16 + idx * 32;
    const baseW = (m.base / maxVal) * barMaxW;
    const candW = (m.cand / maxVal) * barMaxW;
    const bFmt = formatLatencyUs(m.base);
    const cFmt = formatLatencyUs(m.cand);
    return `
      <text x="40" y="${y + 13}" text-anchor="end" fill="var(--ink-secondary)" font-size="11" class="mono">${m.label}</text>
      <rect x="${barX}" y="${y}" width="${Math.max(2, baseW).toFixed(1)}" height="9" rx="3" fill="var(--secondary)" />
      <rect x="${barX}" y="${y + 11}" width="${Math.max(2, candW).toFixed(1)}" height="9" rx="3" fill="var(--alert)" />
      <text x="${barX + barMaxW + 8}" y="${y + 9}" fill="var(--ink-secondary)" font-size="10" class="mono">${bFmt.value}${bFmt.unit}</text>
      <text x="${barX + barMaxW + 8}" y="${y + 20}" fill="var(--ink-primary)" font-size="10" class="mono">${cFmt.value}${cFmt.unit}</text>
    `;
  });

  return `
    <svg class="chart-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="Baseline と Candidate の分位点分布比較">
      ${rows.join('')}
    </svg>`;
}
