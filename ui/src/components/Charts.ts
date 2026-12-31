import type { MetricsDiffResult } from '../api/types';
import {
  chooseLatencyUnit,
  formatLatencyInUnit,
  type HopBreakdownItem,
  type TelemetryPoint,
} from '../logic/telemetry';

export function renderPercentileChartSvg(points: TelemetryPoint[]): string {
  const width = 460;
  const height = 210;
  const padL = 62;
  const padR = 16;
  const padT = 16;
  const padB = 26;
  const plotW = width - padL - padR;
  const plotH = height - padT - padB;

  if (points.length === 0) {
    return `
      <svg class="chart-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="レイテンシ分位点推移グラフ（データ待機中）">
        <rect x="${padL}" y="${padT}" width="${plotW}" height="${plotH}" rx="8" fill="none" stroke="var(--border-hairline)" stroke-dasharray="4 4"/>
        <text x="${padL + plotW / 2}" y="${height / 2}" text-anchor="middle" fill="var(--ink-secondary)" font-size="12">実行開始後にリアルタイム分位点が表示されます</text>
      </svg>`;
  }

  const maxVal = Math.max(
    10,
    ...points.map((p) => Math.max(p.p99_us, p.p95_us, p.p50_us)),
  );
  const yMax = maxVal * 1.15;
  const yUnit = chooseLatencyUnit([yMax]);

  const toX = (idx: number): number =>
    points.length === 1 ? padL + plotW / 2 : padL + (idx / (points.length - 1)) * plotW;
  const toY = (val: number): number => padT + plotH - (Math.min(val, yMax) / yMax) * plotH;

  const polyline = (getter: (p: TelemetryPoint) => number): string =>
    points.map((p, i) => `${toX(i).toFixed(1)},${toY(getter(p)).toFixed(1)}`).join(' ');

  const gridLines = [0, 0.5, 1].map((ratio) => {
    const val = yMax * ratio;
    const y = toY(val);
    const fmt = formatLatencyInUnit(val, yUnit);
    return `
      <line x1="${padL}" y1="${y.toFixed(1)}" x2="${width - padR}" y2="${y.toFixed(1)}" stroke="var(--border-hairline)" stroke-width="1"/>
      <text x="${padL - 8}" y="${(y + 4).toFixed(1)}" text-anchor="end" fill="var(--ink-secondary)" font-size="10" class="mono">${fmt.value} ${fmt.unit}</text>
    `;
  });

  const lastIdx = points.length - 1;
  const lastPt = points[lastIdx];
  const lastX = toX(lastIdx).toFixed(1);
  const markerR = points.length === 1 ? 4.5 : 3.2;
  const markers = `
    <circle cx="${lastX}" cy="${toY(lastPt.p50_us).toFixed(1)}" r="${markerR}" fill="var(--secondary)" stroke="var(--surface)" stroke-width="1.5" data-testid="chart-marker-p50" />
    <circle cx="${lastX}" cy="${toY(lastPt.p95_us).toFixed(1)}" r="${markerR}" fill="var(--hop-4)" stroke="var(--surface)" stroke-width="1.5" data-testid="chart-marker-p95" />
    <circle cx="${lastX}" cy="${toY(lastPt.p99_us).toFixed(1)}" r="${markerR}" fill="var(--primary)" stroke="var(--surface)" stroke-width="1.5" data-testid="chart-marker-p99" />
  `;

  return `
    <svg class="chart-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="レイテンシ分位点の時系列推移">
      ${gridLines.join('')}
      ${
        points.length > 1
          ? `
            <polyline fill="none" stroke="var(--secondary)" stroke-width="2" points="${polyline((p) => p.p50_us)}" />
            <polyline fill="none" stroke="var(--hop-4)" stroke-width="2" stroke-dasharray="5 3" points="${polyline((p) => p.p95_us)}" />
            <polyline fill="none" stroke="var(--primary)" stroke-width="2.6" points="${polyline((p) => p.p99_us)}" />
          `
          : ''
      }
      ${markers}
      <text x="${padL}" y="${height - 6}" fill="var(--ink-secondary)" font-size="10" class="mono">${points.length === 1 ? '1 点目受信' : `t-${points.length}`}</text>
      <text x="${width - padR}" y="${height - 6}" text-anchor="end" fill="var(--ink-secondary)" font-size="10" class="mono">最新</text>
    </svg>`;
}

export function renderHopBreakdownHtml(items: HopBreakdownItem[]): string {
  const unit = chooseLatencyUnit(items.map((i) => i.p99_us));
  let maxShare = 0;
  let bottleneckIdx = -1;
  items.forEach((item, idx) => {
    if (item.p99_us > 0 && item.share_pct > maxShare) {
      maxShare = item.share_pct;
      bottleneckIdx = idx;
    }
  });

  const barSegments = items
    .map((item) => {
      const fmt = formatLatencyInUnit(item.p99_us, unit);
      return `<div class="hop-segment" style="width:${Math.max(item.share_pct, item.p99_us > 0 ? 3 : 0).toFixed(1)}%;background:${item.colorVar}" title="${item.label}: ${fmt.value} ${fmt.unit} (${item.share_pct.toFixed(1)}%)"></div>`;
    })
    .join('');

  const rows = items
    .map((item, idx) => {
      const p99 = formatLatencyInUnit(item.p99_us, unit);
      const badge =
        idx === bottleneckIdx && item.share_pct >= 25
          ? `<span class="hop-badge" title="最大遅延区間">最大</span>`
          : '';
      return `
        <div class="hop-row">
          <span class="legend-swatch" style="background:${item.colorVar}"></span>
          <span class="hop-name">${item.label}${badge}</span>
          <span class="mono hop-val">${p99.value} ${p99.unit}</span>
          <span class="mono cell-meta hop-pct">${item.share_pct.toFixed(0)}%</span>
        </div>`;
    })
    .join('');

  return `
    <div class="hop-stack-bar" role="img" aria-label="6 境界ホップ別 p99 遅延比率">${barSegments}</div>
    <div class="hop-list">${rows}</div>
  `;
}

export function renderCompareOverlaySvg(diff: MetricsDiffResult | null): string {
  const width = 560;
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
  const allVals = metrics.flatMap((m) => [m.base, m.cand]);
  const unit = chooseLatencyUnit(allVals);
  const maxVal = Math.max(1, ...allVals);
  const barX = 48;
  const barMaxW = 396;

  const rows = metrics.map((m, idx) => {
    const y = 16 + idx * 32;
    const baseW = (m.base / maxVal) * barMaxW;
    const candW = (m.cand / maxVal) * barMaxW;
    const bFmt = formatLatencyInUnit(m.base, unit);
    const cFmt = formatLatencyInUnit(m.cand, unit);
    return `
      <text x="40" y="${y + 14}" text-anchor="end" fill="var(--ink-secondary)" font-size="12" class="mono">${m.label}</text>
      <rect x="${barX}" y="${y}" width="${Math.max(2, baseW).toFixed(1)}" height="9" rx="3" fill="var(--secondary)" />
      <rect x="${barX}" y="${y + 11}" width="${Math.max(2, candW).toFixed(1)}" height="9" rx="3" fill="var(--alert)" />
      <text x="${barX + barMaxW + 10}" y="${y + 9}" fill="var(--ink-secondary)" font-size="11.5" class="mono">${bFmt.value} ${bFmt.unit}</text>
      <text x="${barX + barMaxW + 10}" y="${y + 21}" fill="var(--ink-primary)" font-size="11.5" class="mono">${cFmt.value} ${cFmt.unit}</text>
    `;
  });

  return `
    <div class="compare-svg-scroll">
      <svg class="chart-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="Baseline と Candidate の分位点分布比較">
        ${rows.join('')}
      </svg>
    </div>`;
}
