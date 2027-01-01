import type { MetricsSnapshot, RuntimeImpairmentConfig, ScenarioDefinition } from '../api/types';

export interface TopologyFlowOptions {
  scenario: ScenarioDefinition | undefined;
  runStatus: 'idle' | 'running' | 'completed' | 'stopped' | 'error';
  demoPlaying: boolean;
  impairment: RuntimeImpairmentConfig;
  snapshot: MetricsSnapshot | null;
}

function escapeXml(text: string): string {
  return text
    .replaceAll('&', '&amp;')
    .replaceAll('<', '&lt;')
    .replaceAll('>', '&gt;')
    .replaceAll('"', '&quot;')
    .replaceAll("'", '&#39;');
}

function protocolBadgeColor(protocolId: string): string {
  if (protocolId.includes('grpc')) return 'var(--primary)';
  if (protocolId.includes('vhal')) return 'var(--hop-4)';
  if (protocolId.includes('someip') || protocolId.includes('avtp')) return 'var(--secondary)';
  if (protocolId.includes('secoc') || protocolId.includes('http3')) return 'var(--hop-5)';
  return 'var(--hop-3)';
}

export function renderTopologyFlowSvg(opts: TopologyFlowOptions): string {
  const { scenario, runStatus, demoPlaying, impairment, snapshot } = opts;
  const width = 760;
  const height = 168;

  if (!scenario || scenario.nodes.length === 0) {
    return `
      <svg class="flow-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="トポロジフロー図（シナリオ未選択）">
        <rect x="10" y="10" width="${width - 20}" height="${height - 20}" rx="12" fill="none" stroke="var(--border-hairline)" stroke-dasharray="5 4"/>
        <text x="${width / 2}" y="${height / 2}" text-anchor="middle" fill="var(--ink-secondary)" font-size="12">シナリオを選択するとノード間パケットフローを表示します</text>
      </svg>`;
  }

  const isAnimating = runStatus === 'running' || demoPlaying;
  const p99Us = snapshot?.total_latency.p99_us ?? 0;
  const effectiveDelayUs = p99Us + impairment.extra_delay_us;
  const effectiveLossPct = Math.max((snapshot?.loss_rate ?? 0) * 100, impairment.loss_rate * 100);
  const thresholdUs = scenario.thresholds.max_p99_us || 5000;
  const congestionRatio = Math.min(1, effectiveDelayUs / Math.max(200, thresholdUs));

  // 遅延が大きいほどパケットアニメーション周期を遅くし、色相を警告色へ寄せる
  const animDurationSec = (1.1 + congestionRatio * 2.2).toFixed(2);
  const flowColor =
    effectiveLossPct >= 5 || congestionRatio >= 0.85
      ? 'var(--danger)'
      : effectiveLossPct > 0 || congestionRatio >= 0.45
        ? 'var(--alert)'
        : 'var(--primary)';

  const nodes = scenario.nodes;
  const nodeW = nodes.length >= 4 ? 148 : 178;
  const nodeH = 66;
  const padX = 24;
  const usableW = width - padX * 2 - nodeW;
  const nodeY = 30;

  const nodePos = new Map<string, { x: number; y: number; cx: number; cy: number }>();
  nodes.forEach((n, idx) => {
    const x = nodes.length === 1 ? (width - nodeW) / 2 : padX + (usableW * idx) / (nodes.length - 1);
    nodePos.set(n.id, { x, y: nodeY, cx: x + nodeW / 2, cy: nodeY + nodeH / 2 });
  });

  const linksMarkup = scenario.links
    .map((link, idx) => {
      const src = nodePos.get(link.source);
      const dst = nodePos.get(link.target);
      if (!src || !dst) return '';

      const forward = src.cx <= dst.cx;
      const x1 = forward ? src.x + nodeW : src.x;
      const x2 = forward ? dst.x : dst.x + nodeW;
      const yBase = nodeY + nodeH / 2 + (idx % 2 === 0 ? -4 : 8);
      const midX = (x1 + x2) / 2;
      const pathD = `M ${x1.toFixed(1)} ${yBase.toFixed(1)} L ${x2.toFixed(1)} ${yBase.toFixed(1)}`;
      const pathId = `anl-flow-path-${idx}`;

      const lossTag =
        effectiveLossPct > 0
          ? `<g class="flow-drop-badge">
               <rect x="${(midX - 28).toFixed(1)}" y="${(yBase + 8).toFixed(1)}" width="56" height="16" rx="8" fill="var(--alert-soft)" stroke="var(--danger)" stroke-width="1"/>
               <text x="${midX.toFixed(1)}" y="${(yBase + 19).toFixed(1)}" text-anchor="middle" fill="var(--danger)" font-size="9.5" class="mono">-${effectiveLossPct.toFixed(1)}%</text>
             </g>`
          : '';

      const animatedDots = isAnimating
        ? `
          <circle r="4.2" fill="${flowColor}" class="flow-packet-dot">
            <animateMotion dur="${animDurationSec}s" repeatCount="indefinite" begin="${(idx * 0.25).toFixed(2)}s">
              <mpath href="#${pathId}" />
            </animateMotion>
          </circle>
          <circle r="3.2" fill="var(--secondary)" opacity="0.85" class="flow-packet-dot">
            <animateMotion dur="${animDurationSec}s" repeatCount="indefinite" begin="${(idx * 0.25 + Number(animDurationSec) * 0.5).toFixed(2)}s">
              <mpath href="#${pathId}" />
            </animateMotion>
          </circle>`
        : '';

      return `
        <g class="flow-link-group">
          <path id="${pathId}" d="${pathD}" fill="none" stroke="var(--border-hairline)" stroke-width="2.5" stroke-linecap="round"/>
          <path d="${pathD}" fill="none" stroke="${flowColor}" stroke-width="2.2" stroke-dasharray="6 6" class="${isAnimating ? 'flow-link-active' : 'flow-link-idle'}" style="--flow-dur:${animDurationSec}s"/>
          <text x="${midX.toFixed(1)}" y="${(yBase - 9).toFixed(1)}" text-anchor="middle" fill="var(--ink-secondary)" font-size="9.5" class="mono">${escapeXml(link.protocol_id)}</text>
          ${animatedDots}
          ${lossTag}
        </g>`;
    })
    .join('');

  const nodesMarkup = nodes
    .map((n) => {
      const pos = nodePos.get(n.id);
      if (!pos) return '';
      const accent = protocolBadgeColor(n.protocol_id);
      return `
        <g class="flow-node ${isAnimating ? 'flow-node-live' : ''}">
          <rect x="${pos.x.toFixed(1)}" y="${pos.y.toFixed(1)}" width="${nodeW}" height="${nodeH}" rx="12" fill="var(--surface)" stroke="${accent}" stroke-width="1.8"/>
          <rect x="${pos.x.toFixed(1)}" y="${pos.y.toFixed(1)}" width="${nodeW}" height="6" rx="3" fill="${accent}"/>
          <text x="${(pos.x + 10).toFixed(1)}" y="${(pos.y + 26).toFixed(1)}" fill="var(--ink-primary)" font-size="11" font-weight="700" class="mono">${escapeXml(n.id.slice(0, 19))}</text>
          <text x="${(pos.x + 10).toFixed(1)}" y="${(pos.y + 42).toFixed(1)}" fill="${accent}" font-size="10" font-weight="600" class="mono">${escapeXml(n.protocol_id)}</text>
          <text x="${(pos.x + 10).toFixed(1)}" y="${(pos.y + 56).toFixed(1)}" fill="var(--ink-secondary)" font-size="9.5">${escapeXml(n.role)} · ${escapeXml(n.transport_mode)}</text>
        </g>`;
    })
    .join('');

  const stageNames = ['Stage A: Ingress', 'Stage B: Rate/VUR', 'Stage C: IPC/SHM', 'Stage D: Sched/GC'];
  const stageW = 166;
  const stageGap = 14;
  const stageStartX = (width - (stageW * 4 + stageGap * 3)) / 2;
  const stageY = 122;

  const stagesMarkup = stageNames
    .map((name, idx) => {
      const enabled = impairment.stage_enabled[idx] ?? true;
      const sx = stageStartX + idx * (stageW + stageGap);
      const segUs = snapshot?.segment_latency[idx + 1]?.p99_us ?? 0;
      return `
        <g>
          <rect x="${sx.toFixed(1)}" y="${stageY}" width="${stageW}" height="30" rx="8" fill="${enabled ? 'var(--surface-subtle)' : 'none'}" stroke="${enabled ? 'var(--primary)' : 'var(--border-hairline)'}" stroke-dasharray="${enabled ? 'none' : '4 3'}" stroke-width="1.2"/>
          <circle cx="${(sx + 13).toFixed(1)}" cy="${stageY + 15}" r="4" fill="${enabled ? 'var(--good)' : 'var(--ink-secondary)'}"/>
          <text x="${(sx + 23).toFixed(1)}" y="${stageY + 14}" fill="${enabled ? 'var(--ink-primary)' : 'var(--ink-secondary)'}" font-size="9.8" font-weight="600">${name}</text>
          <text x="${(sx + 23).toFixed(1)}" y="${stageY + 25}" fill="var(--ink-secondary)" font-size="9" class="mono">${enabled ? `ON · ${segUs.toFixed(1)} µs` : 'BYPASS (OFF)'}</text>
        </g>`;
    })
    .join('');

  return `
    <svg class="flow-svg" viewBox="0 0 ${width} ${height}" role="img" aria-label="選択シナリオ ${escapeXml(scenario.scenario_id)} のリアルタイムパケットフロー図" data-testid="topology-flow-svg" data-animating="${isAnimating ? 'true' : 'false'}">
      ${linksMarkup}
      ${nodesMarkup}
      ${stagesMarkup}
    </svg>`;
}
