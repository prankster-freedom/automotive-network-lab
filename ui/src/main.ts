import './styles/main.css';
import anlMarkUrl from './assets/anl-mark.svg';
import { ControlApiClient, isValidTelemetryMessage } from './api/client';
import type {
  ArtifactItem,
  HealthResponse,
  MetricsDiffResult,
  MetricsSnapshot,
  RunListItem,
  RuntimeImpairmentConfig,
  ScenarioDefinition,
} from './api/types';
import {
  renderCompareOverlaySvg,
  renderHopBreakdownHtml,
  renderPercentileChartSvg,
} from './components/Charts';
import { iconCompare, iconDownload, iconMoon, iconPlay, iconStop, iconSun } from './components/Icons';
import { formatSignedDelta, formatSignedPct } from './logic/diff';
import {
  appendTelemetryPoint,
  buildHopBreakdown,
  formatBytes,
  formatLatencyUs,
  HOP_META,
  type TelemetryPoint,
} from './logic/telemetry';
import { buildTopologySummary } from './logic/topology';

interface WorkbenchState {
  connected: boolean;
  errorMessage: string;
  health: HealthResponse | null;
  scenarios: ScenarioDefinition[];
  runs: RunListItem[];
  selectedScenarioId: string;
  selectedProfile: string;
  clockStrategy: 'virtual' | 'realtime';
  seed: number;
  activeRunId: string | null;
  runStatus: 'idle' | 'running' | 'completed' | 'stopped' | 'error';
  impairment: RuntimeImpairmentConfig;
  latestSnapshot: MetricsSnapshot | null;
  history: TelemetryPoint[];
  artifacts: ArtifactItem[];
  baselineRunId: string;
  candidateRunId: string;
  diffResult: MetricsDiffResult | null;
  theme: 'light' | 'dark';
}

function resolveApiBase(): string {
  const params = new URLSearchParams(window.location.search);
  const override = params.get('api');
  if (override) {
    return override;
  }
  return '';
}

function detectInitialTheme(): 'light' | 'dark' {
  const meta = document.querySelector<HTMLMetaElement>('meta[name="color-scheme"]');
  if (meta?.content === 'dark') return 'dark';
  if (meta?.content === 'light') return 'light';
  return window.matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light';
}

function applyTheme(next: 'light' | 'dark'): void {
  const meta = document.querySelector<HTMLMetaElement>('meta[name="color-scheme"]');
  const sysDark = window.matchMedia('(prefers-color-scheme: dark)').matches;
  const sysTheme = sysDark ? 'dark' : 'light';
  try {
    if (next === sysTheme) {
      localStorage.removeItem('anl-color-scheme');
      if (meta) meta.content = 'light dark';
    } else {
      localStorage.setItem('anl-color-scheme', next);
      if (meta) meta.content = next;
    }
  } catch {
    if (meta) meta.content = next;
  }
}

function escapeHtml(text: string): string {
  return text
    .replaceAll('&', '&amp;')
    .replaceAll('<', '&lt;')
    .replaceAll('>', '&gt;')
    .replaceAll('"', '&quot;');
}

class WorkbenchApp {
  private readonly api: ControlApiClient;
  private ws: WebSocket | null = null;
  private state: WorkbenchState;

  constructor(private readonly root: HTMLElement) {
    this.api = new ControlApiClient(resolveApiBase());
    this.state = {
      connected: false,
      errorMessage: '',
      health: null,
      scenarios: [],
      runs: [],
      selectedScenarioId: '',
      selectedProfile: 'NativeBaseline',
      clockStrategy: 'virtual',
      seed: 42,
      activeRunId: null,
      runStatus: 'idle',
      impairment: {
        extra_delay_us: 0,
        jitter_us: 0,
        loss_rate: 0,
        stage_enabled: [true, true, true, true],
      },
      latestSnapshot: null,
      history: [],
      artifacts: [],
      baselineRunId: '',
      candidateRunId: '',
      diffResult: null,
      theme: detectInitialTheme(),
    };
  }

  async init(): Promise<void> {
    this.render();
    await this.bootstrap();
  }

  private async bootstrap(): Promise<void> {
    try {
      const [health, scenarios, runs] = await Promise.all([
        this.api.fetchHealth(),
        this.api.fetchScenarios(),
        this.api.fetchRuns(),
      ]);
      this.state.connected = true;
      this.state.errorMessage = '';
      this.state.health = health;
      this.state.scenarios = scenarios;
      this.state.runs = runs;
      if (scenarios.length > 0 && !this.state.selectedScenarioId) {
        this.state.selectedScenarioId = scenarios[0].scenario_id;
        this.state.selectedProfile = scenarios[0].profile_name;
        this.state.seed = scenarios[0].traffic.seed;
      }
      this.syncCompareDefaults();
      this.connectWebSocket(health.ws_url);
    } catch (err) {
      this.state.connected = false;
      this.state.errorMessage = `エンジン未接続（anl_engine serve を起動してください）: ${
        err instanceof Error ? err.message : String(err)
      }`;
    }
    this.render();
  }

  private syncCompareDefaults(): void {
    if (this.state.runs.length >= 1 && !this.state.baselineRunId) {
      this.state.baselineRunId = this.state.runs[0].run_id;
    }
    if (this.state.runs.length >= 2 && !this.state.candidateRunId) {
      this.state.candidateRunId = this.state.runs[this.state.runs.length - 1].run_id;
    }
  }

  private connectWebSocket(wsUrl: string): void {
    if (!wsUrl) return;
    if (this.ws && this.ws.readyState <= WebSocket.OPEN) {
      return;
    }
    try {
      const ws = new WebSocket(wsUrl);
      ws.onmessage = (ev) => {
        try {
          const parsed: unknown = JSON.parse(String(ev.data));
          if (!isValidTelemetryMessage(parsed)) {
            return;
          }
          if (this.state.activeRunId && parsed.run_id !== this.state.activeRunId) {
            return;
          }
          this.state.latestSnapshot = parsed.snapshot;
          this.state.runStatus = parsed.status;
          this.state.impairment = parsed.impairment;
          this.state.history = appendTelemetryPoint(
            this.state.history,
            parsed.snapshot,
            parsed.timestamp_ms,
          );
          this.render();
        } catch {
          // ignore malformed frames
        }
      };
      this.ws = ws;
    } catch {
      // ignore WS failure; REST polling/stop response still delivers summary
    }
  }

  private async handleStartRun(): Promise<void> {
    if (!this.state.selectedScenarioId) return;
    this.state.errorMessage = '';
    try {
      const resp = await this.api.startRun({
        scenario_id: this.state.selectedScenarioId,
        profile_name: this.state.selectedProfile,
        clock_strategy: this.state.clockStrategy,
        seed: this.state.seed,
        has_seed: true,
        extra_delay_us: this.state.impairment.extra_delay_us,
        jitter_us: this.state.impairment.jitter_us,
        loss_rate: this.state.impairment.loss_rate,
        stage_enabled: [...this.state.impairment.stage_enabled] as [boolean, boolean, boolean, boolean],
      });
      this.state.activeRunId = resp.run_id;
      this.state.runStatus = 'running';
      this.state.history = [];
      this.state.artifacts = [];
      this.connectWebSocket(resp.ws_url);
      this.state.runs = await this.api.fetchRuns();
      this.syncCompareDefaults();
    } catch (err) {
      this.state.errorMessage = `実行開始エラー: ${err instanceof Error ? err.message : String(err)}`;
    }
    this.render();
  }

  private async handleStopRun(): Promise<void> {
    if (!this.state.activeRunId) return;
    const runId = this.state.activeRunId;
    try {
      const resp = await this.api.stopRun(runId);
      this.state.runStatus = resp.status === 'error' ? 'error' : 'stopped';
      this.state.latestSnapshot = resp.summary;
      this.state.artifacts = resp.artifacts;
      this.state.runs = await this.api.fetchRuns();
      if (!this.state.baselineRunId) {
        this.state.baselineRunId = runId;
      } else if (this.state.baselineRunId !== runId) {
        this.state.candidateRunId = runId;
      }
      this.syncCompareDefaults();
    } catch (err) {
      this.state.errorMessage = `停止エラー: ${err instanceof Error ? err.message : String(err)}`;
    }
    this.render();
  }

  private async handlePatchImpairment(): Promise<void> {
    if (!this.state.activeRunId || this.state.runStatus !== 'running') {
      return;
    }
    try {
      await this.api.patchImpairment(this.state.activeRunId, this.state.impairment);
      this.state.errorMessage = '';
    } catch (err) {
      this.state.errorMessage = `障害注入更新エラー: ${err instanceof Error ? err.message : String(err)}`;
      this.render();
    }
  }

  private async handleCompare(): Promise<void> {
    if (!this.state.baselineRunId || !this.state.candidateRunId) {
      return;
    }
    try {
      this.state.diffResult = await this.api.compareRuns(
        this.state.baselineRunId,
        this.state.candidateRunId,
      );
      this.state.errorMessage = '';
    } catch (err) {
      this.state.errorMessage = `差分比較エラー: ${err instanceof Error ? err.message : String(err)}`;
    }
    this.render();
  }

  private renderCompareTable(diff: MetricsDiffResult | null): string {
    if (!diff) {
      return `<p class="cell-meta">完了ランが 2 件以上あると、同一シナリオ・構成差し替えの絶対値差と変化率を表形式で比較できます。</p>`;
    }
    const formatDeltaCell = (deltaUs: number, pct: number): string => {
      const cls = deltaUs > 0.05 ? 'delta-worse' : deltaUs < -0.05 ? 'delta-better' : '';
      return `<td class="mono ${cls}">${formatSignedDelta(deltaUs, 'µs')} (${formatSignedPct(pct)})</td>`;
    };

    const segRows = HOP_META.map((m, idx) => {
      const b = diff.baseline_snapshot.segment_latency[idx];
      const c = diff.candidate_snapshot.segment_latency[idx];
      const d = diff.segment_latency[idx];
      return `
        <tr>
          <th scope="row">${m.label}</th>
          <td class="mono">${b.p50_us.toFixed(1)} µs</td>
          <td class="mono">${c.p50_us.toFixed(1)} µs</td>
          ${formatDeltaCell(d.p50_delta_us, d.p50_delta_pct)}
          <td class="mono">${b.p99_us.toFixed(1)} µs</td>
          <td class="mono">${c.p99_us.toFixed(1)} µs</td>
          ${formatDeltaCell(d.p99_delta_us, d.p99_delta_pct)}
        </tr>`;
    }).join('');

    return `
      <div tabindex="0" role="region" aria-labelledby="compare-table-caption" class="table-wrapper">
        <table class="data-table">
          <caption id="compare-table-caption" style="position:absolute;width:1px;height:1px;overflow:hidden;">構成差し替え差分比較表</caption>
          <thead>
            <tr>
              <th>区間</th>
              <th>Base p50</th>
              <th>Cand p50</th>
              <th>Δ p50</th>
              <th>Base p99</th>
              <th>Cand p99</th>
              <th>Δ p99</th>
            </tr>
          </thead>
          <tbody>
            <tr>
              <th scope="row">全体 (T5-T0)</th>
              <td class="mono">${diff.baseline_snapshot.total_latency.p50_us.toFixed(1)} µs</td>
              <td class="mono">${diff.candidate_snapshot.total_latency.p50_us.toFixed(1)} µs</td>
              ${formatDeltaCell(diff.total_latency.p50_delta_us, diff.total_latency.p50_delta_pct)}
              <td class="mono">${diff.baseline_snapshot.total_latency.p99_us.toFixed(1)} µs</td>
              <td class="mono">${diff.candidate_snapshot.total_latency.p99_us.toFixed(1)} µs</td>
              ${formatDeltaCell(diff.total_latency.p99_delta_us, diff.total_latency.p99_delta_pct)}
            </tr>
            ${segRows}
          </tbody>
        </table>
      </div>`;
  }

  private render(): void {
    const s = this.state;
    const snap = s.latestSnapshot;
    const p50 = formatLatencyUs(snap?.total_latency.p50_us ?? 0);
    const p95 = formatLatencyUs(snap?.total_latency.p95_us ?? 0);
    const p99 = formatLatencyUs(snap?.total_latency.p99_us ?? 0);
    const maxLat = formatLatencyUs(snap?.total_latency.max_us ?? 0);
    const clockDiag = s.health?.clock_diag;
    const presets = s.health?.presets ?? [
      'NativeBaseline',
      'Qnx8IoSockRt',
      'Qnx8AlloyKoreIntegrated',
      'AaosVhalCarService',
      'AaosSdvSomeIpVsock',
      'HypervisorVirtioNet',
      'HypervisorVirtioCan',
    ];
    const stageLabels = ['Stage A (Ingress)', 'Stage B (Rate/VUR)', 'Stage C (IPC)', 'Stage D (Sched/GC)'];

    const statusBadgeClass =
      s.runStatus === 'running'
        ? 'chip-primary'
        : s.runStatus === 'error'
          ? 'chip-alert'
          : s.runStatus === 'stopped' || s.runStatus === 'completed'
            ? 'chip-good'
            : '';

    const hopHtml = snap
      ? renderHopBreakdownHtml(buildHopBreakdown(snap))
      : `<p class="cell-meta">実行開始後に T1-T0〜T5-T4 のホップ別遅延内訳が表示されます。</p>`;

    const artifactsHtml =
      s.artifacts.length > 0
        ? s.artifacts
            .map(
              (a) => `
            <div class="artifact-row">
              <div class="artifact-info">
                <span class="artifact-name">${escapeHtml(a.name)}</span>
                <span class="artifact-path">${escapeHtml(a.path)} (${formatBytes(a.size_bytes)})</span>
              </div>
              <a class="btn btn-sm" href="${escapeHtml(this.api.artifactDownloadUrl(a.download_url))}" download="${escapeHtml(a.name)}">
                ${iconDownload} DL
              </a>
            </div>`,
            )
            .join('')
        : `<p class="cell-meta">ランを停止すると summary.json / metrics.csv / capture.pcapng / trace.pftrace がここへ確定表示されます。</p>`;

    const selectedScenario = s.scenarios.find((sc) => sc.scenario_id === s.selectedScenarioId);
    const topoSummary = buildTopologySummary(selectedScenario);
    const scenarioCardHtml = topoSummary
      ? `
        <article class="scenario-card" data-testid="scenario-summary">
          <header class="scenario-card-header">
            <span class="chip chip-primary mono">${escapeHtml(topoSummary.useCase)}</span>
            <span class="cell-meta mono">${escapeHtml(topoSummary.linkSummary)}</span>
          </header>
          <p class="scenario-card-desc">${escapeHtml(topoSummary.description)}</p>
          ${
            topoSummary.nodeLabels.length > 0
              ? `<ul class="topology-chain" aria-label="トポロジ構成ノード">${topoSummary.nodeLabels
                  .map((lbl) => `<li class="mono">${escapeHtml(lbl)}</li>`)
                  .join('')}</ul>`
              : ''
          }
          <p class="cell-meta mono">${escapeHtml(topoSummary.trafficSummary)}</p>
        </article>`
      : '';

    this.root.innerHTML = `
      <main class="bento-board">
        <header class="bento-cell cell-header-brand">
          <div class="brand-group">
            <img class="brand-mark" src="${anlMarkUrl}" alt="automotive-network-lab" />
            <div>
              <h1 class="brand-title">automotive-network-lab</h1>
              <p class="brand-subtitle">車載 NW プロトコル単体・E2E 6 境界計測ワークベンチ（Tier 1〜3 / v0.1.0）</p>
            </div>
          </div>
          <div class="diag-chips">
            <span class="chip ${s.connected ? 'chip-good' : 'chip-alert'}" data-testid="engine-status">
              <span class="status-dot"></span>${s.connected ? 'Engine Connected' : 'Engine Disconnected'}
            </span>
            <span class="chip mono" data-testid="clock-diag">
              Clock: ${clockDiag ? `${escapeHtml(clockDiag.platform_name)} · ${clockDiag.median_call_cost_ns} ns` : '未取得'}
            </span>
          </div>
        </header>

        <section class="bento-cell cell-header-status" aria-label="実行状態とテーマ切替">
          <span class="chip ${statusBadgeClass}" data-testid="run-status">
            <span class="status-dot"></span>状態: ${escapeHtml(s.runStatus)}
          </span>
          <button type="button" class="btn btn-sm" id="btn-theme-toggle" data-testid="theme-toggle" aria-label="テーマ切替">
            ${s.theme === 'dark' ? iconSun : iconMoon}
            <span>${s.theme === 'dark' ? 'Light' : 'Dark'}</span>
          </button>
        </section>

        <section class="bento-cell cell-control" aria-label="トポロジ実行制御と障害注入">
          <div class="cell-title-row">
            <h2 class="cell-title">トポロジ実行制御</h2>
            <span class="cell-meta mono">${s.activeRunId ? escapeHtml(s.activeRunId) : 'READY'}</span>
          </div>
          ${s.errorMessage ? `<div class="error-banner" role="alert">${escapeHtml(s.errorMessage)}</div>` : ''}
          <div class="form-stack">
            <div class="field">
              <label for="sel-scenario">E2E トポロジシナリオ</label>
              <select id="sel-scenario" data-testid="scenario-select">
                ${s.scenarios
                  .map(
                    (sc) =>
                      `<option value="${escapeHtml(sc.scenario_id)}" ${
                        sc.scenario_id === s.selectedScenarioId ? 'selected' : ''
                      }>${escapeHtml(sc.title)}</option>`,
                  )
                  .join('')}
              </select>
            </div>

            ${scenarioCardHtml}

            <div class="field">
              <label for="sel-profile">Platform Profile（OS / HV 模擬）</label>
              <select id="sel-profile" data-testid="profile-select">
                ${presets
                  .map(
                    (p) =>
                      `<option value="${escapeHtml(p)}" ${
                        p === s.selectedProfile ? 'selected' : ''
                      }>${escapeHtml(p)}</option>`,
                  )
                  .join('')}
              </select>
            </div>

            <div class="form-grid-2">
              <div class="field">
                <label for="sel-clock">Clock 戦略</label>
                <select id="sel-clock" data-testid="clock-select">
                  <option value="virtual" ${s.clockStrategy === 'virtual' ? 'selected' : ''}>Virtual（高速比較）</option>
                  <option value="realtime" ${s.clockStrategy === 'realtime' ? 'selected' : ''}>RealTime（閉ループ）</option>
                </select>
              </div>
              <div class="field">
                <label for="inp-seed">乱数シード</label>
                <input id="inp-seed" type="number" min="0" value="${s.seed}" class="mono" data-testid="seed-input" />
              </div>
            </div>

            <div class="btn-row">
              <button type="button" class="btn btn-primary" id="btn-start" data-testid="start-run-btn" ${
                !s.connected || s.runStatus === 'running' ? 'disabled' : ''
              }>${iconPlay} 実行開始</button>
              <button type="button" class="btn btn-danger" id="btn-stop" data-testid="stop-run-btn" ${
                s.runStatus !== 'running' ? 'disabled' : ''
              }>${iconStop} 停止・確定</button>
            </div>

            <hr class="divider" />

            <div class="cell-title-row">
              <h3 class="cell-title">動的障害注入 &amp; アブレーション</h3>
              <span class="cell-meta">PATCH 即時反映</span>
            </div>

            <div class="field">
              <label for="rng-delay">追加遅延 <span class="mono">${(s.impairment.extra_delay_us / 1000).toFixed(2)} ms</span></label>
              <input id="rng-delay" class="anl-slider" type="range" min="0" max="5000" step="50" value="${s.impairment.extra_delay_us}" data-testid="delay-slider" />
            </div>

            <div class="field">
              <label for="rng-loss">パケットロス率 <span class="mono">${(s.impairment.loss_rate * 100).toFixed(1)} %</span></label>
              <input id="rng-loss" class="anl-slider" type="range" min="0" max="30" step="0.5" value="${(s.impairment.loss_rate * 100).toFixed(1)}" data-testid="loss-slider" />
            </div>

            <div class="stage-grid">
              ${stageLabels
                .map(
                  (lbl, i) => `
                  <label class="stage-toggle">
                    <span>${lbl}</span>
                    <input type="checkbox" role="switch" data-stage-idx="${i}" ${
                      s.impairment.stage_enabled[i] ? 'checked' : ''
                    } />
                  </label>`,
                )
                .join('')}
            </div>
          </div>
        </section>

        <section class="bento-cell cell-telemetry" aria-label="リアルタイム分位点と 6 境界ホップ内訳">
          <div class="cell-title-row">
            <h2 class="cell-title">リアルタイム 6 境界テレメトリ</h2>
            <span class="cell-meta mono">
              ${snap ? `${escapeHtml(snap.scenario_id)} · ${escapeHtml(snap.profile_name)} · N=${snap.sample_count}` : '待機中'}
            </span>
          </div>

          <div class="kpi-strip">
            <div class="kpi-card">
              <span class="kpi-label">p50 中央値</span>
              <div class="kpi-value-row"><span class="kpi-value" data-testid="kpi-p50">${p50.value}</span><span class="kpi-unit">${p50.unit}</span></div>
            </div>
            <div class="kpi-card">
              <span class="kpi-label">p95</span>
              <div class="kpi-value-row"><span class="kpi-value" data-testid="kpi-p95">${p95.value}</span><span class="kpi-unit">${p95.unit}</span></div>
            </div>
            <div class="kpi-card kpi-card-hero">
              <span class="kpi-label">p99 テール（主指標）</span>
              <div class="kpi-value-row"><span class="kpi-value" data-testid="kpi-p99">${p99.value}</span><span class="kpi-unit">${p99.unit}</span></div>
            </div>
            <div class="kpi-card">
              <span class="kpi-label">max 最大値</span>
              <div class="kpi-value-row"><span class="kpi-value" data-testid="kpi-max">${maxLat.value}</span><span class="kpi-unit">${maxLat.unit}</span></div>
            </div>
          </div>

          <div class="sub-kpi-bar">
            <span class="sub-kpi-item">スループット:<strong>${(snap?.messages_per_sec ?? 0).toFixed(1)} msg/s</strong></span>
            <span class="sub-kpi-item">有効帯域:<strong>${(snap?.effective_payload_mbps ?? 0).toFixed(3)} Mbps</strong></span>
            <span class="sub-kpi-item">ロス率:<strong>${((snap?.loss_rate ?? 0) * 100).toFixed(2)} %</strong></span>
            <span class="sub-kpi-item">CPU:<strong>${(snap?.cpu_percent ?? 0).toFixed(1)} %</strong></span>
            <span class="sub-kpi-item">Working Set:<strong>${formatBytes(snap?.working_set_bytes ?? 0)}</strong></span>
          </div>

          <div class="charts-split">
            <div class="sub-panel">
              <div class="cell-title-row">
                <h3 class="sub-panel-title">レイテンシ分位点の時系列推移（p50 / p95 / p99）</h3>
                <div class="legend-row">
                  <span class="legend-item"><span class="legend-swatch" style="background:var(--secondary)"></span>p50</span>
                  <span class="legend-item"><span class="legend-swatch" style="background:var(--hop-4)"></span>p95</span>
                  <span class="legend-item"><span class="legend-swatch" style="background:var(--primary)"></span>p99</span>
                </div>
              </div>
              ${renderPercentileChartSvg(s.history)}
            </div>

            <div class="sub-panel">
              <h3 class="sub-panel-title">6 境界（T0〜T5）ホップ別遅延内訳（p99）</h3>
              ${hopHtml}
            </div>
          </div>
        </section>

        <section class="bento-cell cell-compare" aria-label="構成差し替え差分比較">
          <div class="cell-title-row">
            <h2 class="cell-title">構成差し替え差分比較（Baseline vs Candidate）</h2>
            <span class="cell-meta">FR-013 / ARC-E2E-002</span>
          </div>

          <div class="compare-controls">
            <div class="field">
              <label for="sel-baseline">Baseline ラン</label>
              <select id="sel-baseline" data-testid="baseline-select">
                <option value="">-- 選択 --</option>
                ${s.runs
                  .map(
                    (r) =>
                      `<option value="${escapeHtml(r.run_id)}" ${
                        r.run_id === s.baselineRunId ? 'selected' : ''
                      }>${escapeHtml(r.run_id)} (${escapeHtml(r.profile_name)})</option>`,
                  )
                  .join('')}
              </select>
            </div>
            <div class="field">
              <label for="sel-candidate">Candidate ラン</label>
              <select id="sel-candidate" data-testid="candidate-select">
                <option value="">-- 選択 --</option>
                ${s.runs
                  .map(
                    (r) =>
                      `<option value="${escapeHtml(r.run_id)}" ${
                        r.run_id === s.candidateRunId ? 'selected' : ''
                      }>${escapeHtml(r.run_id)} (${escapeHtml(r.profile_name)})</option>`,
                  )
                  .join('')}
              </select>
            </div>
            <button type="button" class="btn" id="btn-compare" data-testid="compare-btn" ${
              !s.baselineRunId || !s.candidateRunId ? 'disabled' : ''
            }>${iconCompare} 差分比較</button>
          </div>

          <div class="sub-panel">
            <div class="cell-title-row">
              <h3 class="sub-panel-title">分位点分布重ね合わせ（Baseline vs Candidate）</h3>
              <div class="legend-row">
                <span class="legend-item"><span class="legend-swatch" style="background:var(--secondary)"></span>Baseline</span>
                <span class="legend-item"><span class="legend-swatch" style="background:var(--alert)"></span>Candidate</span>
              </div>
            </div>
            ${renderCompareOverlaySvg(s.diffResult)}
          </div>

          ${this.renderCompareTable(s.diffResult)}
        </section>

        <section class="bento-cell cell-artifacts" aria-label="解析アーティファクト参照導線">
          <div class="cell-title-row">
            <h2 class="cell-title">計測アーティファクト導線</h2>
            <span class="cell-meta">Wireshark / Perfetto / JSON</span>
          </div>
          <div class="artifact-list" data-testid="artifact-list">
            ${artifactsHtml}
          </div>
          <div class="tool-hint">
            <strong>外部ツール連携:</strong>
            <code>capture.pcapng</code> は Wireshark（SocketCAN / DoIP / SOME/IP / IEEE 1722 ディセクタ）、
            <code>trace.pftrace</code> は <a href="https://ui.perfetto.dev/" target="_blank" rel="noreferrer">Perfetto UI</a> でそのまま開けます。
          </div>
        </section>
      </main>
    `;

    this.bindEvents();
  }

  private bindEvents(): void {
    this.root.querySelector<HTMLButtonElement>('#btn-theme-toggle')?.addEventListener('click', () => {
      this.state.theme = this.state.theme === 'dark' ? 'light' : 'dark';
      applyTheme(this.state.theme);
      this.render();
    });

    this.root.querySelector<HTMLSelectElement>('#sel-scenario')?.addEventListener('change', (e) => {
      const id = (e.currentTarget as HTMLSelectElement).value;
      this.state.selectedScenarioId = id;
      const found = this.state.scenarios.find((sc) => sc.scenario_id === id);
      if (found) {
        this.state.selectedProfile = found.profile_name;
        this.state.seed = found.traffic.seed;
      }
      this.render();
    });

    this.root.querySelector<HTMLSelectElement>('#sel-profile')?.addEventListener('change', (e) => {
      this.state.selectedProfile = (e.currentTarget as HTMLSelectElement).value;
    });

    this.root.querySelector<HTMLSelectElement>('#sel-clock')?.addEventListener('change', (e) => {
      this.state.clockStrategy =
        (e.currentTarget as HTMLSelectElement).value === 'realtime' ? 'realtime' : 'virtual';
    });

    this.root.querySelector<HTMLInputElement>('#inp-seed')?.addEventListener('change', (e) => {
      const val = Number((e.currentTarget as HTMLInputElement).value);
      this.state.seed = Number.isFinite(val) && val >= 0 ? Math.floor(val) : 42;
    });

    this.root.querySelector<HTMLButtonElement>('#btn-start')?.addEventListener('click', () => {
      void this.handleStartRun();
    });

    this.root.querySelector<HTMLButtonElement>('#btn-stop')?.addEventListener('click', () => {
      void this.handleStopRun();
    });

    this.root.querySelector<HTMLInputElement>('#rng-delay')?.addEventListener('change', (e) => {
      this.state.impairment.extra_delay_us = Number((e.currentTarget as HTMLInputElement).value);
      this.render();
      void this.handlePatchImpairment();
    });

    this.root.querySelector<HTMLInputElement>('#rng-loss')?.addEventListener('change', (e) => {
      this.state.impairment.loss_rate = Number((e.currentTarget as HTMLInputElement).value) / 100;
      this.render();
      void this.handlePatchImpairment();
    });

    this.root.querySelectorAll<HTMLInputElement>('input[data-stage-idx]').forEach((el) => {
      el.addEventListener('change', (e) => {
        const target = e.currentTarget as HTMLInputElement;
        const idx = Number(target.dataset.stageIdx);
        if (idx >= 0 && idx < 4) {
          this.state.impairment.stage_enabled[idx] = target.checked;
          void this.handlePatchImpairment();
        }
      });
    });

    this.root.querySelector<HTMLSelectElement>('#sel-baseline')?.addEventListener('change', (e) => {
      this.state.baselineRunId = (e.currentTarget as HTMLSelectElement).value;
      this.render();
    });

    this.root.querySelector<HTMLSelectElement>('#sel-candidate')?.addEventListener('change', (e) => {
      this.state.candidateRunId = (e.currentTarget as HTMLSelectElement).value;
      this.render();
    });

    this.root.querySelector<HTMLButtonElement>('#btn-compare')?.addEventListener('click', () => {
      void this.handleCompare();
    });
  }
}

const rootEl = document.getElementById('app');
if (rootEl) {
  const app = new WorkbenchApp(rootEl);
  void app.init();
}
