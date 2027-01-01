import {
  computeWireOverheadPct,
  type BoundaryId,
  type ProtocolGuideSpec,
  type ProtocolScenarioMode,
} from '../logic/protocolExplorer';

export interface ProtocolPlayerRenderOptions {
  guide: ProtocolGuideSpec;
  mode: ProtocolScenarioMode;
  stepIndex: number;
  isPlaying: boolean;
}

const ALL_BOUNDARIES: readonly { id: BoundaryId; label: string; colorVar: string }[] = [
  { id: 'T0-T1', label: 'T0→T1 Wire/Bus', colorVar: 'var(--hop-1)' },
  { id: 'T1-T2', label: 'T1→T2 Ingress', colorVar: 'var(--hop-2)' },
  { id: 'T2-T3', label: 'T2→T3 HAL/VUR', colorVar: 'var(--hop-3)' },
  { id: 'T3-T4', label: 'T3→T4 IPC/SHM', colorVar: 'var(--hop-4)' },
  { id: 'T4-T5', label: 'T4→T5 App/GC', colorVar: 'var(--hop-5)' },
];

function escapeHtml(text: string): string {
  return text
    .replaceAll('&', '&amp;')
    .replaceAll('<', '&lt;')
    .replaceAll('>', '&gt;')
    .replaceAll('"', '&quot;')
    .replaceAll("'", '&#39;');
}

function stepStatusColor(status: 'normal' | 'warning' | 'error'): string {
  if (status === 'error') return 'var(--danger)';
  if (status === 'warning') return 'var(--alert)';
  return 'var(--primary)';
}

function wireKindColor(kind: 'transport' | 'protocol' | 'security' | 'payload'): string {
  switch (kind) {
    case 'transport':
      return 'var(--hop-1)';
    case 'protocol':
      return 'var(--hop-2)';
    case 'security':
      return 'var(--hop-5)';
    case 'payload':
      return 'var(--good)';
  }
}

export function renderProtocolDiagramPlayerHtml(opts: ProtocolPlayerRenderOptions): string {
  const { guide, mode, isPlaying } = opts;
  const safeIdx = Math.max(0, Math.min(opts.stepIndex, Math.max(0, mode.steps.length - 1)));
  const activeStep = mode.steps[safeIdx];

  const width = 760;
  const laneCount = guide.actors.length;
  const padX = 68;
  const laneSpan = laneCount > 1 ? (width - padX * 2) / (laneCount - 1) : 0;
  const laneX = (idx: number): number => padX + idx * laneSpan;
  const rowStartY = 58;
  const rowGap = 36;
  const height = Math.max(190, rowStartY + mode.steps.length * rowGap + 24);

  const actorHeaders = guide.actors
    .map((actor, idx) => {
      const cx = laneX(idx);
      const isParticipant =
        activeStep && (activeStep.fromIdx === idx || activeStep.toIdx === idx);
      return `
        <g>
          <line x1="${cx.toFixed(1)}" y1="42" x2="${cx.toFixed(1)}" y2="${height - 14}" stroke="${isParticipant ? 'var(--primary)' : 'var(--border-hairline)'}" stroke-width="${isParticipant ? '1.8' : '1.2'}" stroke-dasharray="4 4"/>
          <rect x="${(cx - 64).toFixed(1)}" y="10" width="128" height="30" rx="8" fill="${isParticipant ? 'var(--primary-soft)' : 'var(--surface-subtle)'}" stroke="${isParticipant ? 'var(--primary)' : 'var(--border-hairline)'}" stroke-width="1.4"/>
          <text x="${cx.toFixed(1)}" y="29" text-anchor="middle" fill="var(--ink-primary)" font-size="10.5" font-weight="700">${escapeHtml(actor)}</text>
        </g>`;
    })
    .join('');

  const stepArrows = mode.steps
    .map((step, idx) => {
      const y = rowStartY + idx * rowGap;
      const x1 = laneX(step.fromIdx);
      const x2 = laneX(step.toIdx);
      const isActive = idx === safeIdx;
      const isPast = idx < safeIdx;
      const color = isActive ? stepStatusColor(step.status) : isPast ? 'var(--secondary)' : 'var(--border-hairline)';
      const opacity = isActive ? '1' : isPast ? '0.78' : '0.45';
      const selfLoop = step.fromIdx === step.toIdx;
      const pathId = `proto-step-path-${idx}`;

      let pathD: string;
      let labelX: number;
      let arrowHead: string;
      if (selfLoop) {
        pathD = `M ${x1.toFixed(1)} ${(y - 6).toFixed(1)} C ${(x1 + 52).toFixed(1)} ${(y - 16).toFixed(1)}, ${(x1 + 52).toFixed(1)} ${(y + 16).toFixed(1)}, ${x1.toFixed(1)} ${(y + 8).toFixed(1)}`;
        labelX = x1 + 60;
        arrowHead = `<circle cx="${x1.toFixed(1)}" cy="${(y + 8).toFixed(1)}" r="3.2" fill="${color}"/>`;
      } else {
        const dir = x2 >= x1 ? 1 : -1;
        pathD = `M ${x1.toFixed(1)} ${y.toFixed(1)} L ${(x2 - dir * 6).toFixed(1)} ${y.toFixed(1)}`;
        labelX = (x1 + x2) / 2;
        arrowHead = `<polygon points="${x2.toFixed(1)},${y.toFixed(1)} ${(x2 - dir * 8).toFixed(1)},${(y - 4.5).toFixed(1)} ${(x2 - dir * 8).toFixed(1)},${(y + 4.5).toFixed(1)}" fill="${color}"/>`;
      }

      const activePulse = isActive
        ? `<circle r="4.6" fill="${color}" class="flow-packet-dot">
             <animateMotion dur="1.15s" repeatCount="indefinite">
               <mpath href="#${pathId}" />
             </animateMotion>
           </circle>`
        : '';

      return `
        <g opacity="${opacity}" class="${isActive ? 'proto-step-active' : ''}">
          <path id="${pathId}" d="${pathD}" fill="none" stroke="${color}" stroke-width="${isActive ? '2.6' : '1.6'}" ${step.status === 'error' ? 'stroke-dasharray="5 3"' : ''}/>
          ${arrowHead}
          <text x="${labelX.toFixed(1)}" y="${(y - 8).toFixed(1)}" text-anchor="${selfLoop ? 'start' : 'middle'}" fill="${isActive ? 'var(--ink-primary)' : 'var(--ink-secondary)'}" font-size="10.5" font-weight="${isActive ? '700' : '500'}">${idx + 1}. ${escapeHtml(step.label)}</text>
          ${activePulse}
        </g>`;
    })
    .join('');

  const boundaryStrip = ALL_BOUNDARIES.map((b) => {
    const hit = activeStep?.boundary === b.id;
    return `
      <div class="boundary-pill ${hit ? 'is-active' : ''}" style="--pill-color:${b.colorVar}">
        <span class="boundary-dot"></span>
        <span>${b.label}</span>
      </div>`;
  }).join('');

  const totalWireBytes = guide.wireSegments.reduce((acc, s) => acc + s.bytes, 0);
  const overheadPct = computeWireOverheadPct(guide.wireSegments);
  const wireBarSegments = guide.wireSegments
    .map((seg) => {
      const pct = totalWireBytes > 0 ? Math.max(8, (seg.bytes / totalWireBytes) * 100) : 25;
      return `
        <div class="wire-seg" style="width:${pct.toFixed(1)}%;background:${wireKindColor(seg.kind)}" title="${escapeHtml(seg.label)} (${seg.bytes} B): ${escapeHtml(seg.detail)}">
          <span class="wire-seg-label">${escapeHtml(seg.label)} ${seg.bytes}B</span>
        </div>`;
    })
    .join('');

  return `
    <div class="proto-player-body">
      <div class="proto-player-svg-wrap">
        <svg class="proto-seq-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="${escapeHtml(guide.title)} シーケンス図解" data-testid="protocol-seq-svg" data-step-index="${safeIdx}" data-playing="${isPlaying ? 'true' : 'false'}">
          ${actorHeaders}
          ${stepArrows}
        </svg>
      </div>

      <div class="boundary-strip" aria-label="6 境界ハイライト">${boundaryStrip}</div>

      ${
        activeStep
          ? `
        <div class="proto-step-callout status-${activeStep.status}" data-testid="protocol-step-callout">
          <div class="proto-step-callout-head">
            <span class="chip mono">${escapeHtml(activeStep.packetTag)}</span>
            <span class="chip mono">${activeStep.boundary}</span>
            <span class="chip mono">目安 ~${activeStep.latencyHintUs >= 1000 ? `${(activeStep.latencyHintUs / 1000).toFixed(2)} ms` : `${activeStep.latencyHintUs} µs`}</span>
          </div>
          <p class="proto-step-desc">${escapeHtml(activeStep.explanation)}</p>
        </div>`
          : ''
      }

      <div class="wire-layout-box">
        <div class="cell-title-row">
          <span class="sub-panel-title">ワイヤ構造・ヘッダオーバーヘッド内訳</span>
          <span class="cell-meta mono">合計 ${totalWireBytes} B · ヘッダ/暗号比 ${overheadPct.toFixed(1)}%</span>
        </div>
        <div class="wire-bar">${wireBarSegments}</div>
      </div>
    </div>`;
}
