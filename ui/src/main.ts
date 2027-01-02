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
  renderHistogramCcdfSvg,
  renderHopBreakdownHtml,
  renderPercentileChartSvg,
} from './components/Charts';
import {
  iconCheck,
  iconCompare,
  iconCopy,
  iconDownload,
  iconMoon,
  iconPlay,
  iconRefresh,
  iconStop,
  iconSun,
} from './components/Icons';
import { renderProtocolDiagramPlayerHtml } from './components/ProtocolDiagramPlayer';
import { renderTopologyFlowSvg } from './components/TopologyFlow';
import { formatSignedDeltaInUnit, formatSignedPct } from './logic/diff';
import {
  findProtocolGuide,
  PROTOCOL_GUIDES,
  suggestProtocolGuideForScenario,
  type ProtocolGuideSpec,
} from './logic/protocolExplorer';
import {
  appendTelemetryPoint,
  buildHopBreakdown,
  chooseLatencyUnit,
  formatBytes,
  formatLatencyInUnit,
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
  isStartingRun: boolean;
  runStatus: 'idle' | 'running' | 'completed' | 'stopped' | 'error';
  impairment: RuntimeImpairmentConfig;
  latestSnapshot: MetricsSnapshot | null;
  history: TelemetryPoint[];
  artifactRunId: string;
  artifacts: ArtifactItem[];
  baselineRunId: string;
  candidateRunId: string;
  diffResult: MetricsDiffResult | null;
  theme: 'light' | 'dark';
  flowDemoPlaying: boolean;
  selectedGuideId: ProtocolGuideSpec['id'];
  selectedGuideModeId: string;
  guideStepIndex: number;
  guideAutoPlaying: boolean;
}

const DEFAULT_PRESETS = [
  'NativeBaseline',
  'Qnx8IoSockRt',
  'Qnx8AlloyKoreIntegrated',
  'AaosVhalCarService',
  'AaosSdvSomeIpVsock',
  'HypervisorVirtioNet',
  'HypervisorVirtioCan',
];

const STAGE_LABELS = [
  'Stage A (Ingress)',
  'Stage B (Rate/VUR)',
  'Stage C (IPC)',
  'Stage D (Sched/GC)',
];

function resolveApiBase(): string {
  const params = new URLSearchParams(window.location.search);
  return params.get('api') ?? '';
}

function resolveRenderedTheme(): 'light' | 'dark' {
  const meta = document.querySelector<HTMLMetaElement>('meta[name="color-scheme"]');
  if (meta?.content === 'dark') return 'dark';
  if (meta?.content === 'light') return 'light';
  return window.matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light';
}

function applyThemeOverride(target: 'light' | 'dark'): void {
  const meta = document.querySelector<HTMLMetaElement>('meta[name="color-scheme"]');
  const sysTheme = window.matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light';
  try {
    if (target === sysTheme) {
      localStorage.removeItem('anl-color-scheme');
      if (meta) meta.content = 'light dark';
    } else {
      localStorage.setItem('anl-color-scheme', target);
      if (meta) meta.content = target;
    }
  } catch {
    if (meta) meta.content = target;
  }
}

function formatVersionLabel(raw: string): string {
  const trimmed = raw.trim();
  return trimmed || __ANL_VERSION__;
}

function escapeHtml(text: string): string {
  return text
    .replaceAll('&', '&amp;')
    .replaceAll('<', '&lt;')
    .replaceAll('>', '&gt;')
    .replaceAll('"', '&quot;')
    .replaceAll("'", '&#39;');
}

function syncSliderVisual(el: HTMLInputElement): void {
  const min = Number(el.min || '0');
  const max = Number(el.max || '100');
  const val = Number(el.value || '0');
  const pct = max > min ? Math.min(100, Math.max(0, ((val - min) / (max - min)) * 100)) : 0;
  el.style.setProperty('--attr-min', String(min));
  el.style.setProperty('--attr-max', String(max));
  el.style.setProperty('--control-value', String(val));
  el.style.setProperty('--slider-progress', `${pct.toFixed(2)}%`);
}

async function copyTextToClipboard(text: string): Promise<boolean> {
  try {
    if (navigator.clipboard && typeof navigator.clipboard.writeText === 'function') {
      await navigator.clipboard.writeText(text);
      return true;
    }
  } catch {
    // 非セキュアコンテキストや権限拒否時はフォールバックへ進む
  }
  try {
    const ta = document.createElement('textarea');
    ta.value = text;
    ta.setAttribute('readonly', '');
    ta.style.position = 'fixed';
    ta.style.top = '-9999px';
    document.body.appendChild(ta);
    ta.select();
    const ok = document.execCommand('copy');
    document.body.removeChild(ta);
    return ok;
  } catch {
    return false;
  }
}

class WorkbenchApp {
  private readonly api: ControlApiClient;
  private ws: WebSocket | null = null;
  private state: WorkbenchState;
  private mounted = false;
  private pendingPatchCount = 0;
  private isDraggingSlider = false;
  private guidePlayTimer: number | null = null;
  private previousRunIds = new Set<string>();
  private bufferedStartFrames: Array<{
    runId: string;
    status: 'running' | 'completed' | 'stopped' | 'error';
    timestampMs: number;
    snapshot: MetricsSnapshot;
    impairment: RuntimeImpairmentConfig;
  }> = [];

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
      isStartingRun: false,
      runStatus: 'idle',
      impairment: {
        extra_delay_us: 0,
        jitter_us: 0,
        loss_rate: 0,
        stage_enabled: [true, true, true, true],
      },
      latestSnapshot: null,
      history: [],
      artifactRunId: '',
      artifacts: [],
      baselineRunId: '',
      candidateRunId: '',
      diffResult: null,
      theme: resolveRenderedTheme(),
      flowDemoPlaying: true,
      selectedGuideId: 'grpc_vss',
      selectedGuideModeId: PROTOCOL_GUIDES[0].modes[0].id,
      guideStepIndex: 0,
      guideAutoPlaying: false,
    };
  }

  async init(): Promise<void> {
    this.mountShell();
    this.updateAllSections();
    this.listenSystemAndStorageTheme();
    await this.bootstrap();
  }

  private listenSystemAndStorageTheme(): void {
    window.addEventListener('storage', (ev) => {
      if (ev.key !== 'anl-color-scheme') return;
      const meta = document.querySelector<HTMLMetaElement>('meta[name="color-scheme"]');
      if (ev.newValue === 'light' || ev.newValue === 'dark') {
        if (meta) meta.content = ev.newValue;
      } else {
        if (meta) meta.content = 'light dark';
      }
      this.state.theme = resolveRenderedTheme();
      this.updateHeaderSection();
    });
    const mq = window.matchMedia('(prefers-color-scheme: dark)');
    mq.addEventListener('change', () => {
      const next = resolveRenderedTheme();
      if (next !== this.state.theme) {
        this.state.theme = next;
        this.updateHeaderSection();
      }
    });
  }

  private q<T extends Element>(selector: string): T | null {
    return this.root.querySelector<T>(selector);
  }

  private mountShell(): void {
    if (this.mounted) return;
    this.root.innerHTML = `
      <main class="bento-board">
        <header class="bento-cell cell-header-brand">
          <div class="brand-group">
            <img class="brand-mark" src="${anlMarkUrl}" alt="automotive-network-lab" />
            <div>
              <h1 class="brand-title">automotive-network-lab</h1>
              <p class="brand-subtitle">車載 NW プロトコル単体・E2E 6 境界計測ワークベンチ（<span class="mono" data-testid="app-version">${escapeHtml(formatVersionLabel(__ANL_VERSION__))}</span>）</p>
            </div>
          </div>
          <div class="diag-chips">
            <span class="chip chip-alert" id="chip-engine-status" data-testid="engine-status">
              <span class="status-dot"></span>Engine Disconnected
            </span>
            <span class="chip mono" id="chip-clock-diag" data-testid="clock-diag">
              Clock: 未取得
            </span>
          </div>
        </header>

        <section class="bento-cell cell-header-status" aria-label="実行状態とテーマ切替">
          <span class="chip" id="chip-run-status" data-testid="run-status">
            <span class="status-dot"></span>状態: idle
          </span>
          <button type="button" class="btn btn-sm" id="btn-theme-toggle" data-testid="theme-toggle" aria-label="テーマ切替">
            <span id="theme-toggle-content"></span>
          </button>
        </section>

        <section class="bento-cell cell-control" aria-label="トポロジ実行制御と障害注入">
          <div class="cell-title-row">
            <h2 class="cell-title">トポロジ実行制御</h2>
            <span class="cell-meta mono" id="lbl-active-run-id">READY</span>
          </div>
          <div id="error-banner-slot"></div>
          <div class="form-stack">
            <div class="field">
              <label for="sel-scenario">E2E トポロジシナリオ</label>
              <select id="sel-scenario" data-testid="scenario-select"></select>
            </div>

            <div id="scenario-card-slot"></div>

            <div class="field">
              <label for="sel-profile">Platform Profile（OS / HV 模擬）</label>
              <select id="sel-profile" data-testid="profile-select"></select>
            </div>

            <div class="form-grid-2">
              <div class="field">
                <label for="sel-clock">Clock 戦略</label>
                <select id="sel-clock" data-testid="clock-select">
                  <option value="virtual">Virtual（高速比較）</option>
                  <option value="realtime">RealTime（閉ループ）</option>
                </select>
              </div>
              <div class="field">
                <label for="inp-seed">乱数シード</label>
                <input id="inp-seed" type="number" min="0" value="42" class="mono" data-testid="seed-input" />
              </div>
            </div>

            <div class="btn-row">
              <button type="button" class="btn btn-primary" id="btn-start" data-testid="start-run-btn">${iconPlay} 実行開始</button>
              <button type="button" class="btn btn-danger" id="btn-stop" data-testid="stop-run-btn" disabled>${iconStop} 停止・確定</button>
            </div>

            <hr class="divider" />

            <div class="cell-title-row">
              <h3 class="cell-title">動的障害注入 &amp; アブレーション</h3>
              <span class="cell-meta" id="lbl-patch-state">PATCH 即時反映</span>
            </div>

            <div class="field">
              <label for="rng-delay">追加遅延 <span class="mono" id="lbl-delay-val">0.00 ms</span></label>
              <input id="rng-delay" class="anl-slider" type="range" min="0" max="5000" step="50" value="0" aria-valuetext="0.00 ms" data-testid="delay-slider" />
            </div>

            <div class="field">
              <label for="rng-jitter">追加ジッタ <span class="mono" id="lbl-jitter-val">0 µs</span></label>
              <input id="rng-jitter" class="anl-slider" type="range" min="0" max="2000" step="50" value="0" aria-valuetext="0 µs" data-testid="jitter-slider" />
            </div>

            <div class="field">
              <label for="rng-loss">パケットロス率 <span class="mono" id="lbl-loss-val">0.0 %</span></label>
              <input id="rng-loss" class="anl-slider" type="range" min="0" max="30" step="0.5" value="0" aria-valuetext="0.0 %" data-testid="loss-slider" />
            </div>

            <div class="stage-grid">
              ${STAGE_LABELS.map(
                (lbl, i) => `
                <label class="stage-toggle">
                  <span>${lbl}</span>
                  <input type="checkbox" role="switch" data-stage-idx="${i}" checked />
                </label>`,
              ).join('')}
            </div>
          </div>
        </section>

        <section class="bento-cell cell-telemetry" aria-label="リアルタイム分位点と 6 境界ホップ内訳">
          <div class="cell-title-row">
            <h2 class="cell-title">リアルタイム 6 境界テレメトリ</h2>
            <span class="cell-meta mono" id="lbl-telemetry-meta">待機中</span>
          </div>

          <div class="sub-panel">
            <div class="cell-title-row">
              <h3 class="sub-panel-title">リアルタイム・トポロジ＆パケットフロー</h3>
              <button type="button" class="btn btn-sm" id="btn-flow-demo" data-testid="flow-demo-toggle">フロー停止</button>
            </div>
            <div id="topology-flow-slot"></div>
          </div>

          <div class="kpi-strip">
            <div class="kpi-card">
              <span class="kpi-label">p50 中央値</span>
              <div class="kpi-value-row"><span class="kpi-value" id="kpi-p50" data-testid="kpi-p50">0.0</span><span class="kpi-unit" id="kpi-p50-unit">µs</span></div>
            </div>
            <div class="kpi-card">
              <span class="kpi-label">p95</span>
              <div class="kpi-value-row"><span class="kpi-value" id="kpi-p95" data-testid="kpi-p95">0.0</span><span class="kpi-unit" id="kpi-p95-unit">µs</span></div>
            </div>
            <div class="kpi-card kpi-card-hero">
              <span class="kpi-label">p99 テール（主指標）</span>
              <div class="kpi-value-row"><span class="kpi-value" id="kpi-p99" data-testid="kpi-p99">0.0</span><span class="kpi-unit" id="kpi-p99-unit">µs</span></div>
            </div>
            <div class="kpi-card">
              <span class="kpi-label">max 最大値</span>
              <div class="kpi-value-row"><span class="kpi-value" id="kpi-max" data-testid="kpi-max">0.0</span><span class="kpi-unit" id="kpi-max-unit">µs</span></div>
            </div>
          </div>

          <div class="sub-kpi-bar" id="sub-kpi-bar"></div>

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
              <div id="chart-timeseries-slot"></div>
              <div class="stats-footer" id="stats-footer-slot"></div>
            </div>

            <div class="sub-panel">
              <h3 class="sub-panel-title">6 境界（T0〜T5）ホップ別遅延内訳（p99）</h3>
              <div id="hop-breakdown-slot"></div>
            </div>
          </div>

          <div class="sub-panel">
            <div class="cell-title-row">
              <h3 class="sub-panel-title">遅延分布ヒストグラム &amp; CCDF テール超過確率曲線</h3>
              <div class="legend-row">
                <span class="legend-item"><span class="legend-swatch" style="background:var(--primary)"></span>件数分布</span>
                <span class="legend-item"><span class="legend-swatch" style="background:var(--alert)"></span>CCDF (%)</span>
                <span class="legend-item"><span class="legend-swatch" style="background:var(--danger)"></span>Deadline</span>
              </div>
            </div>
            <div id="chart-ccdf-slot"></div>
          </div>
        </section>

        <section class="bento-cell cell-protocol-explorer" aria-label="プロトコル図解と 6 境界アニメーション再生" data-testid="protocol-explorer">
          <div class="cell-title-row">
            <div>
              <h2 class="cell-title">プロトコル図解 &amp; 6 境界ステップ再生（gRPC / vHAL / SOME/IP 重点）</h2>
              <p class="cell-meta" id="lbl-guide-standard"></p>
            </div>
            <div class="proto-step-controls">
              <button type="button" class="btn btn-sm" id="btn-guide-prev" data-testid="guide-prev-btn">前へ</button>
              <button type="button" class="btn btn-sm btn-primary" id="btn-guide-play" data-testid="guide-play-btn">${iconPlay} 自動再生</button>
              <button type="button" class="btn btn-sm" id="btn-guide-next" data-testid="guide-next-btn">次へ</button>
            </div>
          </div>
          <div class="proto-toolbar">
            <div class="proto-tabs" id="proto-tabs-slot" role="tablist" aria-label="プロトコル選択"></div>
            <div class="proto-modes" id="proto-modes-slot" aria-label="シナリオモード切替"></div>
          </div>
          <p class="cell-meta" id="lbl-guide-mode-summary"></p>
          <div id="proto-player-slot"></div>
        </section>

        <section class="bento-cell cell-compare" aria-label="構成差し替え差分比較">
          <div class="cell-title-row">
            <h2 class="cell-title">構成差し替え差分比較（Baseline vs Candidate）</h2>
            <span class="cell-meta">FR-013 / ARC-E2E-002</span>
          </div>

          <div class="compare-controls">
            <div class="field">
              <label for="sel-baseline">Baseline ラン</label>
              <select id="sel-baseline" data-testid="baseline-select"></select>
            </div>
            <div class="field">
              <label for="sel-candidate">Candidate ラン</label>
              <select id="sel-candidate" data-testid="candidate-select"></select>
            </div>
            <button type="button" class="btn" id="btn-compare" data-testid="compare-btn" disabled>${iconCompare} 差分比較</button>
          </div>
          <p class="cell-meta" id="compare-hint-slot"></p>

          <div class="sub-panel">
            <div class="cell-title-row">
              <h3 class="sub-panel-title">分位点分布重ね合わせ（Baseline vs Candidate）</h3>
              <div class="legend-row">
                <span class="legend-item"><span class="legend-swatch" style="background:var(--secondary)"></span>Baseline</span>
                <span class="legend-item"><span class="legend-swatch" style="background:var(--alert)"></span>Candidate</span>
              </div>
            </div>
            <div id="chart-compare-slot"></div>
          </div>

          <div id="compare-table-slot"></div>
        </section>

        <section class="bento-cell cell-artifacts" aria-label="解析アーティファクト参照導線">
          <div class="cell-title-row">
            <h2 class="cell-title">計測アーティファクト導線</h2>
            <span class="cell-meta">Wireshark / Perfetto / JSON</span>
          </div>
          <div class="field">
            <label for="sel-artifact-run">対象ラン</label>
            <select id="sel-artifact-run" data-testid="artifact-run-select"></select>
          </div>
          <div class="artifact-list" id="artifact-list-slot" data-testid="artifact-list"></div>
          <div class="tool-hint">
            <strong>外部ツール連携:</strong>
            <code>capture.pcapng</code> は Wireshark（SocketCAN / DoIP / SOME/IP / IEEE 1722 + <code>tools/wireshark/anl_secoc_dissector.lua</code>）、
            <code>trace.pftrace</code> は <a href="https://ui.perfetto.dev/" target="_blank" rel="noreferrer">Perfetto UI</a> でそのまま開けます。
          </div>
        </section>
      </main>
    `;

    this.mounted = true;
    this.bindStaticEvents();
  }

  private bindStaticEvents(): void {
    this.q<HTMLButtonElement>('#btn-theme-toggle')?.addEventListener('click', () => {
      const next: 'light' | 'dark' = this.state.theme === 'dark' ? 'light' : 'dark';
      this.state.theme = next;
      applyThemeOverride(next);
      this.updateHeaderSection();
    });

    this.q<HTMLButtonElement>('#btn-flow-demo')?.addEventListener('click', () => {
      this.state.flowDemoPlaying = !this.state.flowDemoPlaying;
      this.updateTelemetrySection();
    });

    this.q<HTMLButtonElement>('#btn-guide-prev')?.addEventListener('click', () => {
      const guide = findProtocolGuide(this.state.selectedGuideId);
      const mode = guide.modes.find((m) => m.id === this.state.selectedGuideModeId) ?? guide.modes[0];
      const len = Math.max(1, mode.steps.length);
      this.state.guideStepIndex = (this.state.guideStepIndex - 1 + len) % len;
      this.updateProtocolExplorerSection();
    });

    this.q<HTMLButtonElement>('#btn-guide-next')?.addEventListener('click', () => {
      const guide = findProtocolGuide(this.state.selectedGuideId);
      const mode = guide.modes.find((m) => m.id === this.state.selectedGuideModeId) ?? guide.modes[0];
      const len = Math.max(1, mode.steps.length);
      this.state.guideStepIndex = (this.state.guideStepIndex + 1) % len;
      this.updateProtocolExplorerSection();
    });

    this.q<HTMLButtonElement>('#btn-guide-play')?.addEventListener('click', () => {
      this.toggleGuideAutoPlay();
    });

    this.q<HTMLSelectElement>('#sel-scenario')?.addEventListener('change', (e) => {
      const id = (e.currentTarget as HTMLSelectElement).value;
      this.state.selectedScenarioId = id;
      const found = this.state.scenarios.find((sc) => sc.scenario_id === id);
      if (found) {
        this.state.selectedProfile = found.profile_name;
        this.state.clockStrategy = found.traffic.clock_strategy === 'realtime' ? 'realtime' : 'virtual';
        this.state.seed = found.traffic.seed;
      }
      const suggested = suggestProtocolGuideForScenario(id);
      if (suggested !== this.state.selectedGuideId) {
        const g = findProtocolGuide(suggested);
        this.state.selectedGuideId = g.id;
        this.state.selectedGuideModeId = g.modes[0].id;
        this.state.guideStepIndex = 0;
      }
      this.updateControlSection();
      this.updateTelemetrySection();
      this.updateProtocolExplorerSection();
    });

    this.q<HTMLSelectElement>('#sel-profile')?.addEventListener('change', (e) => {
      this.state.selectedProfile = (e.currentTarget as HTMLSelectElement).value;
    });

    this.q<HTMLSelectElement>('#sel-clock')?.addEventListener('change', (e) => {
      this.state.clockStrategy =
        (e.currentTarget as HTMLSelectElement).value === 'realtime' ? 'realtime' : 'virtual';
    });

    this.q<HTMLInputElement>('#inp-seed')?.addEventListener('change', (e) => {
      const val = Number((e.currentTarget as HTMLInputElement).value);
      this.state.seed = Number.isFinite(val) && val >= 0 ? Math.floor(val) : 42;
      (e.currentTarget as HTMLInputElement).value = String(this.state.seed);
    });

    this.q<HTMLButtonElement>('#btn-start')?.addEventListener('click', () => {
      void this.handleStartRun();
    });

    this.q<HTMLButtonElement>('#btn-stop')?.addEventListener('click', () => {
      void this.handleStopRun();
    });

    const wireSlider = (
      selector: string,
      applyVal: (v: number) => void,
      formatLabel: (v: number) => string,
      labelSelector: string,
    ): void => {
      const el = this.q<HTMLInputElement>(selector);
      if (!el) return;
      el.addEventListener('pointerdown', () => {
        this.isDraggingSlider = true;
      });
      el.addEventListener('pointerup', () => {
        this.isDraggingSlider = false;
      });
      el.addEventListener('pointercancel', () => {
        this.isDraggingSlider = false;
      });
      el.addEventListener('blur', () => {
        this.isDraggingSlider = false;
      });
      el.addEventListener('input', () => {
        const v = Number(el.value);
        applyVal(v);
        const text = formatLabel(v);
        el.setAttribute('aria-valuetext', text);
        const lbl = this.q<HTMLElement>(labelSelector);
        if (lbl) lbl.textContent = text;
        syncSliderVisual(el);
      });
      el.addEventListener('change', () => {
        this.isDraggingSlider = false;
        const v = Number(el.value);
        applyVal(v);
        const text = formatLabel(v);
        el.setAttribute('aria-valuetext', text);
        const lbl = this.q<HTMLElement>(labelSelector);
        if (lbl) lbl.textContent = text;
        syncSliderVisual(el);
        void this.handlePatchImpairment();
      });
    };

    wireSlider(
      '#rng-delay',
      (v) => {
        this.state.impairment.extra_delay_us = v;
      },
      (v) => `${(v / 1000).toFixed(2)} ms`,
      '#lbl-delay-val',
    );
    wireSlider(
      '#rng-jitter',
      (v) => {
        this.state.impairment.jitter_us = v;
      },
      (v) => `${Math.round(v)} µs`,
      '#lbl-jitter-val',
    );
    wireSlider(
      '#rng-loss',
      (v) => {
        this.state.impairment.loss_rate = v / 100;
      },
      (v) => `${v.toFixed(1)} %`,
      '#lbl-loss-val',
    );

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

    this.q<HTMLSelectElement>('#sel-baseline')?.addEventListener('change', (e) => {
      this.state.baselineRunId = (e.currentTarget as HTMLSelectElement).value;
      this.clearStaleDiffIfMismatch();
      this.updateCompareSection();
    });

    this.q<HTMLSelectElement>('#sel-candidate')?.addEventListener('change', (e) => {
      this.state.candidateRunId = (e.currentTarget as HTMLSelectElement).value;
      this.clearStaleDiffIfMismatch();
      this.updateCompareSection();
    });

    this.q<HTMLButtonElement>('#btn-compare')?.addEventListener('click', () => {
      void this.handleCompare();
    });

    this.q<HTMLSelectElement>('#sel-artifact-run')?.addEventListener('change', (e) => {
      const rid = (e.currentTarget as HTMLSelectElement).value;
      this.state.artifactRunId = rid;
      void this.loadArtifactsForRun(rid);
    });
  }

  private clearStaleDiffIfMismatch(): void {
    const d = this.state.diffResult;
    if (
      d &&
      (d.baseline_run_id !== this.state.baselineRunId ||
        d.candidate_run_id !== this.state.candidateRunId)
    ) {
      this.state.diffResult = null;
    }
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
        this.state.clockStrategy =
          scenarios[0].traffic.clock_strategy === 'realtime' ? 'realtime' : 'virtual';
        this.state.seed = scenarios[0].traffic.seed;
      }
      this.syncCompareDefaults();
      this.connectWebSocket(health.ws_url);
      const completed = this.completedRuns();
      if (completed.length > 0 && !this.state.artifactRunId) {
        const latestDone = completed[completed.length - 1].run_id;
        this.state.artifactRunId = latestDone;
        await this.loadArtifactsForRun(latestDone);
      }
    } catch (err) {
      this.state.connected = false;
      this.state.errorMessage = `エンジン未接続（anl_engine serve を起動してください）: ${
        err instanceof Error ? err.message : String(err)
      }`;
    }
    this.updateAllSections();
  }

  private completedRuns(): RunListItem[] {
    return this.state.runs.filter((r) => r.status !== 'running');
  }

  private syncCompareDefaults(): void {
    const done = this.completedRuns();
    const validIds = new Set(done.map((r) => r.run_id));
    if (this.state.baselineRunId && !validIds.has(this.state.baselineRunId)) {
      this.state.baselineRunId = '';
    }
    if (this.state.candidateRunId && !validIds.has(this.state.candidateRunId)) {
      this.state.candidateRunId = '';
    }
    if (done.length >= 1 && !this.state.baselineRunId) {
      this.state.baselineRunId = done[0].run_id;
    }
    if (done.length >= 2 && !this.state.candidateRunId) {
      const candidate = done[done.length - 1].run_id;
      if (candidate !== this.state.baselineRunId) {
        this.state.candidateRunId = candidate;
      }
    }
    if (this.state.artifactRunId && !validIds.has(this.state.artifactRunId)) {
      this.state.artifactRunId = done.length > 0 ? done[done.length - 1].run_id : '';
    }
  }

  private applyTelemetryFrame(frame: {
    runId: string;
    status: 'running' | 'completed' | 'stopped' | 'error';
    timestampMs: number;
    snapshot: MetricsSnapshot;
    impairment: RuntimeImpairmentConfig;
  }): void {
    const prevStatus = this.state.runStatus;
    this.state.latestSnapshot = frame.snapshot;
    this.state.runStatus = frame.status;
    // PATCH 応答待ち・スライダ操作中は古い配信値でローカル変更を巻き戻さない（Issue #9）
    if (this.pendingPatchCount === 0 && !this.isDraggingSlider) {
      this.state.impairment = {
        extra_delay_us: frame.impairment.extra_delay_us,
        jitter_us: frame.impairment.jitter_us ?? 0,
        loss_rate: frame.impairment.loss_rate,
        stage_enabled: [...frame.impairment.stage_enabled] as [boolean, boolean, boolean, boolean],
      };
      this.syncImpairmentControlsOnly();
    }
    this.state.history = appendTelemetryPoint(
      this.state.history,
      frame.snapshot,
      frame.timestampMs,
    );

    this.updateHeaderSection();
    this.updateControlLockState();
    this.updateTelemetrySection();

    if (prevStatus === 'running' && frame.status !== 'running') {
      void this.handleRunFinishedFromWs(frame.runId);
    }
  }

  private async handleRunFinishedFromWs(runId: string): Promise<void> {
    try {
      this.state.runs = await this.api.fetchRuns();
      this.state.artifactRunId = runId;
      this.syncCompareDefaults();
      await this.loadArtifactsForRun(runId);
    } catch {
      // ignore transient error
    }
    this.updateControlLockState();
    this.updateCompareSection();
    this.updateArtifactsSection();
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
          const frame = {
            runId: parsed.run_id,
            status: parsed.status,
            timestampMs: parsed.timestamp_ms,
            snapshot: parsed.snapshot,
            impairment: parsed.impairment,
          };
          if (this.state.isStartingRun) {
            // POST /api/v1/runs 応答到着前に届いた新ランのフレームを保持する（Issue #10）
            if (!this.previousRunIds.has(frame.runId)) {
              this.bufferedStartFrames.push(frame);
            }
            return;
          }
          if (this.state.activeRunId && frame.runId !== this.state.activeRunId) {
            return;
          }
          this.applyTelemetryFrame(frame);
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
    if (!this.state.selectedScenarioId || this.state.isStartingRun) return;
    this.state.errorMessage = '';
    this.state.isStartingRun = true;
    this.previousRunIds = new Set(this.state.runs.map((r) => r.run_id));
    this.bufferedStartFrames = [];
    this.state.activeRunId = null;
    this.state.history = [];
    this.updateControlLockState();
    this.updateErrorBanner();
    this.updateTelemetrySection();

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
      this.state.isStartingRun = false;
      this.connectWebSocket(resp.ws_url);

      const pendingFrames = this.bufferedStartFrames.filter((f) => f.runId === resp.run_id);
      this.bufferedStartFrames = [];
      for (const frame of pendingFrames) {
        this.applyTelemetryFrame(frame);
      }
      this.state.runs = await this.api.fetchRuns();
      this.syncCompareDefaults();
    } catch (err) {
      this.state.isStartingRun = false;
      this.bufferedStartFrames = [];
      this.state.errorMessage = `実行開始エラー: ${err instanceof Error ? err.message : String(err)}`;
    }
    this.updateAllSections();
  }

  private async handleStopRun(): Promise<void> {
    if (!this.state.activeRunId) return;
    const runId = this.state.activeRunId;
    try {
      const resp = await this.api.stopRun(runId);
      this.state.runStatus = resp.status === 'error' ? 'error' : 'stopped';
      this.state.latestSnapshot = resp.summary;
      // 1 点も受信しないまま停止した場合もグラフと KPI を整合させる（Issue #10）
      if (this.state.history.length === 0) {
        this.state.history = appendTelemetryPoint(this.state.history, resp.summary, Date.now());
      }
      this.state.artifactRunId = runId;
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
    this.updateAllSections();
  }

  private async handlePatchImpairment(): Promise<void> {
    if (!this.state.activeRunId || this.state.runStatus !== 'running') {
      return;
    }
    this.pendingPatchCount += 1;
    const patchBadge = this.q<HTMLElement>('#lbl-patch-state');
    if (patchBadge) patchBadge.textContent = '送信中…';
    try {
      await this.api.patchImpairment(this.state.activeRunId, {
        ...this.state.impairment,
        stage_enabled: [...this.state.impairment.stage_enabled] as [boolean, boolean, boolean, boolean],
      });
      this.state.errorMessage = '';
      if (patchBadge) patchBadge.textContent = 'PATCH 反映済';
    } catch (err) {
      this.state.errorMessage = `障害注入更新エラー: ${err instanceof Error ? err.message : String(err)}`;
      if (patchBadge) patchBadge.textContent = 'PATCH 失敗';
      this.updateErrorBanner();
    } finally {
      this.pendingPatchCount = Math.max(0, this.pendingPatchCount - 1);
    }
  }

  private async loadArtifactsForRun(runId: string): Promise<void> {
    if (!runId) {
      this.state.artifacts = [];
      this.updateArtifactsSection();
      return;
    }
    try {
      const resp = await this.api.fetchArtifacts(runId);
      if (this.state.artifactRunId === runId) {
        this.state.artifacts = resp.artifacts;
      }
    } catch (err) {
      this.state.errorMessage = `アーティファクト取得エラー: ${err instanceof Error ? err.message : String(err)}`;
      this.updateErrorBanner();
    }
    this.updateArtifactsSection();
  }

  private async handleCompare(): Promise<void> {
    if (
      !this.state.baselineRunId ||
      !this.state.candidateRunId ||
      this.state.baselineRunId === this.state.candidateRunId
    ) {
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
      this.updateErrorBanner();
    }
    this.updateCompareSection();
  }

  private updateAllSections(): void {
    this.updateHeaderSection();
    this.updateControlSection();
    this.updateTelemetrySection();
    this.updateProtocolExplorerSection();
    this.updateCompareSection();
    this.updateArtifactsSection();
  }

  private toggleGuideAutoPlay(): void {
    if (this.state.guideAutoPlaying) {
      this.state.guideAutoPlaying = false;
      if (this.guidePlayTimer !== null) {
        window.clearInterval(this.guidePlayTimer);
        this.guidePlayTimer = null;
      }
      this.updateProtocolExplorerSection();
      return;
    }
    this.state.guideAutoPlaying = true;
    this.updateProtocolExplorerSection();
    this.guidePlayTimer = window.setInterval(() => {
      const guide = findProtocolGuide(this.state.selectedGuideId);
      const mode = guide.modes.find((m) => m.id === this.state.selectedGuideModeId) ?? guide.modes[0];
      const len = Math.max(1, mode.steps.length);
      this.state.guideStepIndex = (this.state.guideStepIndex + 1) % len;
      this.updateProtocolExplorerSection();
    }, 1800);
  }

  private updateHeaderSection(): void {
    const s = this.state;
    const versionEl = this.q<HTMLElement>('[data-testid="app-version"]');
    if (versionEl) {
      const rawVer =
        s.health?.version?.includes('canary') || s.health?.version?.includes('build id')
          ? s.health.version
          : __ANL_VERSION__;
      versionEl.textContent = formatVersionLabel(rawVer || s.health?.version || __ANL_VERSION__);
    }

    const engineChip = this.q<HTMLElement>('#chip-engine-status');
    if (engineChip) {
      engineChip.className = `chip ${s.connected ? 'chip-good' : 'chip-alert'}`;
      engineChip.innerHTML = `<span class="status-dot"></span>${s.connected ? 'Engine Connected' : 'Engine Disconnected'}`;
    }

    const clockChip = this.q<HTMLElement>('#chip-clock-diag');
    if (clockChip) {
      const d = s.health?.clock_diag;
      clockChip.textContent = d
        ? `Clock: ${d.platform_name} · ${d.median_call_cost_ns} ns`
        : 'Clock: 未取得';
    }

    const statusChip = this.q<HTMLElement>('#chip-run-status');
    if (statusChip) {
      const badgeCls =
        s.runStatus === 'running'
          ? 'chip-primary'
          : s.runStatus === 'error'
            ? 'chip-alert'
            : s.runStatus === 'stopped' || s.runStatus === 'completed'
              ? 'chip-good'
              : '';
      statusChip.className = `chip ${badgeCls}`;
      statusChip.innerHTML = `<span class="status-dot"></span>状態: ${escapeHtml(s.runStatus)}`;
    }

    const themeContent = this.q<HTMLElement>('#theme-toggle-content');
    if (themeContent) {
      themeContent.innerHTML = `${s.theme === 'dark' ? iconSun : iconMoon}<span>${s.theme === 'dark' ? 'Light' : 'Dark'}</span>`;
    }
  }

  private updateErrorBanner(): void {
    const slot = this.q<HTMLElement>('#error-banner-slot');
    if (!slot) return;
    if (!this.state.errorMessage) {
      slot.innerHTML = '';
      return;
    }
    const reconnectBtn = !this.state.connected
      ? `<button type="button" class="btn btn-sm" id="btn-reconnect" data-testid="reconnect-btn">${iconRefresh} 再接続</button>`
      : '';
    slot.innerHTML = `
      <div class="error-banner" role="alert">
        <span>${escapeHtml(this.state.errorMessage)}</span>
        ${reconnectBtn}
      </div>`;
    this.q<HTMLButtonElement>('#btn-reconnect')?.addEventListener('click', () => {
      void this.bootstrap();
    });
  }

  private updateControlLockState(): void {
    const s = this.state;
    const locked = s.runStatus === 'running' || s.isStartingRun;
    const activeRunLbl = this.q<HTMLElement>('#lbl-active-run-id');
    if (activeRunLbl) {
      activeRunLbl.textContent = s.activeRunId ?? (s.isStartingRun ? 'STARTING…' : 'READY');
    }
    const setDisabled = (sel: string, disabled: boolean): void => {
      const el = this.q<HTMLButtonElement | HTMLSelectElement | HTMLInputElement>(sel);
      if (el) el.disabled = disabled;
    };
    setDisabled('#sel-scenario', locked || s.scenarios.length === 0);
    setDisabled('#sel-profile', locked);
    setDisabled('#sel-clock', locked);
    setDisabled('#inp-seed', locked);
    setDisabled('#btn-start', !s.connected || locked || !s.selectedScenarioId);
    setDisabled('#btn-stop', s.runStatus !== 'running' || !s.activeRunId);
  }

  private syncImpairmentControlsOnly(): void {
    const imp = this.state.impairment;
    const delayEl = this.q<HTMLInputElement>('#rng-delay');
    if (delayEl && document.activeElement !== delayEl) {
      delayEl.value = String(imp.extra_delay_us);
      const txt = `${(imp.extra_delay_us / 1000).toFixed(2)} ms`;
      delayEl.setAttribute('aria-valuetext', txt);
      const lbl = this.q<HTMLElement>('#lbl-delay-val');
      if (lbl) lbl.textContent = txt;
      syncSliderVisual(delayEl);
    }

    const jitterEl = this.q<HTMLInputElement>('#rng-jitter');
    if (jitterEl && document.activeElement !== jitterEl) {
      jitterEl.value = String(imp.jitter_us);
      const txt = `${Math.round(imp.jitter_us)} µs`;
      jitterEl.setAttribute('aria-valuetext', txt);
      const lbl = this.q<HTMLElement>('#lbl-jitter-val');
      if (lbl) lbl.textContent = txt;
      syncSliderVisual(jitterEl);
    }

    const lossEl = this.q<HTMLInputElement>('#rng-loss');
    if (lossEl && document.activeElement !== lossEl) {
      const pctVal = (imp.loss_rate * 100).toFixed(1);
      lossEl.value = pctVal;
      const txt = `${pctVal} %`;
      lossEl.setAttribute('aria-valuetext', txt);
      const lbl = this.q<HTMLElement>('#lbl-loss-val');
      if (lbl) lbl.textContent = txt;
      syncSliderVisual(lossEl);
    }

    this.root.querySelectorAll<HTMLInputElement>('input[data-stage-idx]').forEach((el) => {
      const idx = Number(el.dataset.stageIdx);
      if (idx >= 0 && idx < 4 && document.activeElement !== el) {
        el.checked = Boolean(imp.stage_enabled[idx]);
      }
    });
  }

  private updateControlSection(): void {
    const s = this.state;
    this.updateErrorBanner();

    const scenSel = this.q<HTMLSelectElement>('#sel-scenario');
    if (scenSel) {
      const nextHtml =
        s.scenarios.length > 0
          ? s.scenarios
              .map(
                (sc) =>
                  `<option value="${escapeHtml(sc.scenario_id)}" ${
                    sc.scenario_id === s.selectedScenarioId ? 'selected' : ''
                  }>${escapeHtml(sc.title)}</option>`,
              )
              .join('')
          : `<option value="">シナリオ未読込</option>`;
      if (scenSel.innerHTML !== nextHtml) {
        scenSel.innerHTML = nextHtml;
      }
      if (s.selectedScenarioId) {
        scenSel.value = s.selectedScenarioId;
      }
    }

    const cardSlot = this.q<HTMLElement>('#scenario-card-slot');
    if (cardSlot) {
      const selectedScenario = s.scenarios.find((sc) => sc.scenario_id === s.selectedScenarioId);
      const topoSummary = buildTopologySummary(selectedScenario);
      cardSlot.innerHTML = topoSummary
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
    }

    const profSel = this.q<HTMLSelectElement>('#sel-profile');
    if (profSel) {
      const presets = s.health?.presets ?? DEFAULT_PRESETS;
      const nextHtml = presets
        .map(
          (p) =>
            `<option value="${escapeHtml(p)}" ${
              p === s.selectedProfile ? 'selected' : ''
            }>${escapeHtml(p)}</option>`,
        )
        .join('');
      if (profSel.innerHTML !== nextHtml) {
        profSel.innerHTML = nextHtml;
      }
      profSel.value = s.selectedProfile;
    }

    const clockSel = this.q<HTMLSelectElement>('#sel-clock');
    if (clockSel) clockSel.value = s.clockStrategy;

    const seedInp = this.q<HTMLInputElement>('#inp-seed');
    if (seedInp && document.activeElement !== seedInp) {
      seedInp.value = String(s.seed);
    }

    this.syncImpairmentControlsOnly();
    this.updateControlLockState();
  }

  private updateTelemetrySection(): void {
    const s = this.state;
    const snap = s.latestSnapshot;
    const selectedScenario = s.scenarios.find((sc) => sc.scenario_id === s.selectedScenarioId);

    const metaEl = this.q<HTMLElement>('#lbl-telemetry-meta');
    if (metaEl) {
      metaEl.textContent = snap
        ? `${snap.scenario_id} · ${snap.profile_name} · N=${snap.sample_count}`
        : '待機中';
    }

    const demoBtn = this.q<HTMLButtonElement>('#btn-flow-demo');
    if (demoBtn) {
      const liveRunning = s.runStatus === 'running';
      demoBtn.disabled = liveRunning;
      demoBtn.textContent = liveRunning ? 'LIVE 連動中' : s.flowDemoPlaying ? 'フロー停止' : 'フロー再生';
    }

    const flowSlot = this.q<HTMLElement>('#topology-flow-slot');
    if (flowSlot) {
      flowSlot.innerHTML = renderTopologyFlowSvg({
        scenario: selectedScenario,
        runStatus: s.runStatus,
        demoPlaying: s.flowDemoPlaying,
        impairment: s.impairment,
        snapshot: snap,
      });
    }

    const setKpi = (id: string, us: number): void => {
      const fmt = formatLatencyUs(us);
      const valEl = this.q<HTMLElement>(`#${id}`);
      const unitEl = this.q<HTMLElement>(`#${id}-unit`);
      if (valEl) valEl.textContent = fmt.value;
      if (unitEl) unitEl.textContent = fmt.unit;
    };
    setKpi('kpi-p50', snap?.total_latency.p50_us ?? 0);
    setKpi('kpi-p95', snap?.total_latency.p95_us ?? 0);
    setKpi('kpi-p99', snap?.total_latency.p99_us ?? 0);
    setKpi('kpi-max', snap?.total_latency.max_us ?? 0);

    const subKpi = this.q<HTMLElement>('#sub-kpi-bar');
    if (subKpi) {
      const dlMissPct = ((snap?.deadline_miss_rate ?? 0) * 100).toFixed(2);
      const ringDrop = snap?.ring_dropped_count ?? 0;
      const nonMono = snap?.non_monotonic_count ?? 0;
      subKpi.innerHTML = `
        <span class="sub-kpi-item">スループット:<strong>${(snap?.messages_per_sec ?? 0).toFixed(1)} msg/s</strong></span>
        <span class="sub-kpi-item">有効帯域:<strong>${(snap?.effective_payload_mbps ?? 0).toFixed(3)} Mbps</strong></span>
        <span class="sub-kpi-item">ロス率:<strong>${((snap?.loss_rate ?? 0) * 100).toFixed(2)} %</strong></span>
        <span class="sub-kpi-item">DL逸脱:<strong>${dlMissPct} %</strong></span>
        <span class="sub-kpi-item">Ring Drop:<strong>${ringDrop}</strong></span>
        <span class="sub-kpi-item">非単調:<strong>${nonMono}</strong></span>
        <span class="sub-kpi-item">CPU:<strong>${(snap?.cpu_percent ?? 0).toFixed(1)} %</strong></span>
        <span class="sub-kpi-item">Working Set:<strong>${formatBytes(snap?.working_set_bytes ?? 0)}</strong></span>
      `;
    }

    const tsSlot = this.q<HTMLElement>('#chart-timeseries-slot');
    if (tsSlot) {
      tsSlot.innerHTML = renderPercentileChartSvg(s.history);
    }

    const footerSlot = this.q<HTMLElement>('#stats-footer-slot');
    if (footerSlot) {
      if (snap) {
        const tl = snap.total_latency;
        const unit = chooseLatencyUnit([
          tl.min_us,
          tl.mean_us,
          tl.p90_us ?? 0,
          tl.p999_us,
          tl.iqr_us,
          tl.rfc3550_jitter_us,
        ]);
        const fmt = (v: number): string => {
          const f = formatLatencyInUnit(v, unit);
          return `${f.value} ${f.unit}`;
        };
        footerSlot.innerHTML = `
          <span class="stats-pill">min <strong class="mono">${fmt(tl.min_us)}</strong></span>
          <span class="stats-pill">mean <strong class="mono">${fmt(tl.mean_us)}</strong></span>
          <span class="stats-pill">p90 <strong class="mono">${fmt(tl.p90_us ?? tl.p50_us)}</strong></span>
          <span class="stats-pill">p99.9 <strong class="mono">${fmt(tl.p999_us)}</strong></span>
          <span class="stats-pill">IQR <strong class="mono">${fmt(tl.iqr_us)}</strong></span>
          <span class="stats-pill">ジッタ <strong class="mono">${fmt(tl.rfc3550_jitter_us)}</strong></span>
          <span class="stats-pill">ヘッダ率 <strong class="mono">${(snap.header_overhead_ratio * 100).toFixed(1)} %</strong></span>
        `;
      } else {
        footerSlot.innerHTML = `<span class="cell-meta">min / mean / p90 / p99.9 / IQR / RFC3550 ジッタ / ヘッダ率は計測開始後に表示されます。</span>`;
      }
    }

    const hopSlot = this.q<HTMLElement>('#hop-breakdown-slot');
    if (hopSlot) {
      hopSlot.innerHTML = snap
        ? renderHopBreakdownHtml(buildHopBreakdown(snap))
        : `<p class="cell-meta">実行開始後に T1-T0〜T5-T4 のホップ別遅延内訳が表示されます。</p>`;
    }

    const ccdfSlot = this.q<HTMLElement>('#chart-ccdf-slot');
    if (ccdfSlot) {
      ccdfSlot.innerHTML = renderHistogramCcdfSvg(
        snap?.latency_histogram,
        snap?.deadline_us ?? selectedScenario?.thresholds.max_p99_us ?? 0,
      );
    }
  }

  private updateProtocolExplorerSection(): void {
    const s = this.state;
    const guide = findProtocolGuide(s.selectedGuideId);
    const mode = guide.modes.find((m) => m.id === s.selectedGuideModeId) ?? guide.modes[0];
    if (mode.id !== s.selectedGuideModeId) {
      s.selectedGuideModeId = mode.id;
      s.guideStepIndex = 0;
    }

    const stdEl = this.q<HTMLElement>('#lbl-guide-standard');
    if (stdEl) {
      stdEl.textContent = `${guide.title} · ${guide.standard}`;
    }

    const playBtn = this.q<HTMLButtonElement>('#btn-guide-play');
    if (playBtn) {
      playBtn.innerHTML = s.guideAutoPlaying ? `${iconStop} 一時停止` : `${iconPlay} 自動再生`;
    }

    const tabsSlot = this.q<HTMLElement>('#proto-tabs-slot');
    if (tabsSlot) {
      tabsSlot.innerHTML = PROTOCOL_GUIDES.map(
        (g) => `
          <button type="button" role="tab" aria-selected="${g.id === guide.id ? 'true' : 'false'}" class="proto-tab ${g.id === guide.id ? 'is-active' : ''}" data-guide-id="${g.id}" data-testid="proto-tab-${g.id}">
            ${g.featured ? '<span class="featured-dot" title="重点拡充プロトコル"></span>' : ''}
            <span>${escapeHtml(g.shortTitle)}</span>
          </button>`,
      ).join('');
      tabsSlot.querySelectorAll<HTMLButtonElement>('[data-guide-id]').forEach((btn) => {
        btn.addEventListener('click', () => {
          const nextId = btn.dataset.guideId as ProtocolGuideSpec['id'];
          const nextGuide = findProtocolGuide(nextId);
          this.state.selectedGuideId = nextGuide.id;
          this.state.selectedGuideModeId = nextGuide.modes[0].id;
          this.state.guideStepIndex = 0;
          this.updateProtocolExplorerSection();
        });
      });
    }

    const modesSlot = this.q<HTMLElement>('#proto-modes-slot');
    if (modesSlot) {
      modesSlot.innerHTML = guide.modes
        .map(
          (m) => `
            <button type="button" class="proto-mode-btn ${m.id === mode.id ? 'is-active' : ''}" data-mode-id="${m.id}" data-testid="proto-mode-${m.id}">
              ${escapeHtml(m.label)}
            </button>`,
        )
        .join('');
      modesSlot.querySelectorAll<HTMLButtonElement>('[data-mode-id]').forEach((btn) => {
        btn.addEventListener('click', () => {
          this.state.selectedGuideModeId = btn.dataset.modeId ?? mode.id;
          this.state.guideStepIndex = 0;
          this.updateProtocolExplorerSection();
        });
      });
    }

    const sumEl = this.q<HTMLElement>('#lbl-guide-mode-summary');
    if (sumEl) {
      sumEl.textContent = `[${mode.badge}] ${mode.summary}（ステップ ${s.guideStepIndex + 1} / ${mode.steps.length}）`;
    }

    const playerSlot = this.q<HTMLElement>('#proto-player-slot');
    if (playerSlot) {
      playerSlot.innerHTML = renderProtocolDiagramPlayerHtml({
        guide,
        mode,
        stepIndex: s.guideStepIndex,
        isPlaying: s.guideAutoPlaying,
      });
    }
  }

  private renderCompareTable(diff: MetricsDiffResult | null): string {
    if (!diff) {
      return `<p class="cell-meta">完了ランが 2 件以上あると、同一シナリオ・構成差し替えの絶対値差と変化率を表形式で比較できます。</p>`;
    }
    const allValues: number[] = [
      diff.baseline_snapshot.total_latency.p50_us,
      diff.candidate_snapshot.total_latency.p50_us,
      diff.baseline_snapshot.total_latency.p99_us,
      diff.candidate_snapshot.total_latency.p99_us,
      diff.baseline_snapshot.total_latency.max_us,
      diff.candidate_snapshot.total_latency.max_us,
      ...diff.baseline_snapshot.segment_latency.flatMap((s) => [s.p50_us, s.p99_us]),
      ...diff.candidate_snapshot.segment_latency.flatMap((s) => [s.p50_us, s.p99_us]),
    ];
    const unit = chooseLatencyUnit(allValues);
    const valCell = (us: number): string => {
      const f = formatLatencyInUnit(us, unit);
      return `<td class="mono">${f.value} ${f.unit}</td>`;
    };
    const deltaCell = (deltaUs: number, pct: number): string => {
      const cls = deltaUs > 0.05 ? 'delta-worse' : deltaUs < -0.05 ? 'delta-better' : '';
      return `<td class="mono ${cls}">${formatSignedDeltaInUnit(deltaUs, unit)} (${formatSignedPct(pct)})</td>`;
    };

    const segRows = HOP_META.map((m, idx) => {
      const b = diff.baseline_snapshot.segment_latency[idx];
      const c = diff.candidate_snapshot.segment_latency[idx];
      const d = diff.segment_latency[idx];
      return `
        <tr>
          <th scope="row">${m.label}</th>
          ${valCell(b.p50_us)}
          ${valCell(c.p50_us)}
          ${deltaCell(d.p50_delta_us, d.p50_delta_pct)}
          ${valCell(b.p99_us)}
          ${valCell(c.p99_us)}
          ${deltaCell(d.p99_delta_us, d.p99_delta_pct)}
        </tr>`;
    }).join('');

    return `
      <div class="table-scroll-note" aria-hidden="true">← 横スクロールで全列表示 →</div>
      <div tabindex="0" role="region" aria-labelledby="compare-table-caption" class="table-wrapper">
        <table class="data-table">
          <caption id="compare-table-caption" style="position:absolute;width:1px;height:1px;overflow:hidden;">構成差し替え差分比較表（単位: ${unit}）</caption>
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
              ${valCell(diff.baseline_snapshot.total_latency.p50_us)}
              ${valCell(diff.candidate_snapshot.total_latency.p50_us)}
              ${deltaCell(diff.total_latency.p50_delta_us, diff.total_latency.p50_delta_pct)}
              ${valCell(diff.baseline_snapshot.total_latency.p99_us)}
              ${valCell(diff.candidate_snapshot.total_latency.p99_us)}
              ${deltaCell(diff.total_latency.p99_delta_us, diff.total_latency.p99_delta_pct)}
            </tr>
            ${segRows}
          </tbody>
        </table>
      </div>`;
  }

  private updateCompareSection(): void {
    const s = this.state;
    const done = this.completedRuns();
    const buildOptions = (selectedId: string): string =>
      `<option value="">-- 選択 --</option>` +
      done
        .map(
          (r) =>
            `<option value="${escapeHtml(r.run_id)}" ${
              r.run_id === selectedId ? 'selected' : ''
            }>${escapeHtml(r.run_id)} (${escapeHtml(r.profile_name)})</option>`,
        )
        .join('');

    const baseSel = this.q<HTMLSelectElement>('#sel-baseline');
    if (baseSel) {
      baseSel.innerHTML = buildOptions(s.baselineRunId);
      baseSel.value = s.baselineRunId;
      baseSel.disabled = done.length === 0;
    }

    const candSel = this.q<HTMLSelectElement>('#sel-candidate');
    if (candSel) {
      candSel.innerHTML = buildOptions(s.candidateRunId);
      candSel.value = s.candidateRunId;
      candSel.disabled = done.length === 0;
    }

    const samePair = Boolean(s.baselineRunId && s.candidateRunId && s.baselineRunId === s.candidateRunId);
    const compareBtn = this.q<HTMLButtonElement>('#btn-compare');
    if (compareBtn) {
      compareBtn.disabled = !s.baselineRunId || !s.candidateRunId || samePair;
    }

    const hintSlot = this.q<HTMLElement>('#compare-hint-slot');
    if (hintSlot) {
      if (samePair) {
        hintSlot.textContent = 'Baseline と Candidate には異なる完了済みランを選択してください。';
        hintSlot.className = 'cell-meta text-alert';
      } else if (done.length < 2) {
        hintSlot.textContent = '完了・停止済みのランが 2 件以上そろうと差分比較できます（実行中ランは除外）。';
        hintSlot.className = 'cell-meta';
      } else {
        hintSlot.textContent = '';
        hintSlot.className = 'cell-meta';
      }
    }

    const chartSlot = this.q<HTMLElement>('#chart-compare-slot');
    if (chartSlot) {
      chartSlot.innerHTML = renderCompareOverlaySvg(s.diffResult);
    }

    const tableSlot = this.q<HTMLElement>('#compare-table-slot');
    if (tableSlot) {
      tableSlot.innerHTML = this.renderCompareTable(s.diffResult);
    }
  }

  private updateArtifactsSection(): void {
    const s = this.state;
    const done = this.completedRuns();

    const runSel = this.q<HTMLSelectElement>('#sel-artifact-run');
    if (runSel) {
      const optionsHtml =
        done.length > 0
          ? done
              .map(
                (r) =>
                  `<option value="${escapeHtml(r.run_id)}" ${
                    r.run_id === s.artifactRunId ? 'selected' : ''
                  }>${escapeHtml(r.run_id)} (${escapeHtml(r.profile_name)})</option>`,
              )
              .join('')
          : `<option value="">完了済みランなし</option>`;
      runSel.innerHTML = optionsHtml;
      runSel.disabled = done.length === 0;
      if (s.artifactRunId) {
        runSel.value = s.artifactRunId;
      }
    }

    const listSlot = this.q<HTMLElement>('#artifact-list-slot');
    if (!listSlot) return;

    if (s.artifacts.length === 0) {
      listSlot.innerHTML = `<p class="cell-meta">ランを停止すると summary.md（Lucivo 対応レポート）・SVG グラフ・summary.json / metrics.csv / capture.pcapng / trace.pftrace がここへ確定表示されます。</p>`;
      return;
    }

    listSlot.innerHTML = s.artifacts
      .map(
        (a) => `
          <div class="artifact-row">
            <div class="artifact-head">
              <div class="artifact-info">
                <span class="artifact-name">${escapeHtml(a.name)}</span>
                <span class="artifact-size">${formatBytes(a.size_bytes)}</span>
              </div>
              <div class="artifact-actions">
                <button type="button" class="btn btn-sm btn-copy-path" data-testid="copy-path-btn" data-copy-path="${escapeHtml(a.path)}" aria-label="${escapeHtml(a.name)} のパスをコピー">
                  ${iconCopy}<span>コピー</span>
                </button>
                <a class="btn btn-sm" href="${escapeHtml(this.api.artifactDownloadUrl(a.download_url))}" download="${escapeHtml(a.name)}">
                  ${iconDownload}<span>DL</span>
                </a>
              </div>
            </div>
            <span class="artifact-path">${escapeHtml(a.path)}</span>
          </div>`,
      )
      .join('');

    listSlot.querySelectorAll<HTMLButtonElement>('.btn-copy-path').forEach((btn) => {
      btn.addEventListener('click', () => {
        const path = btn.dataset.copyPath ?? '';
        void copyTextToClipboard(path).then((ok) => {
          btn.innerHTML = ok ? `${iconCheck}<span>コピー済</span>` : `<span>コピー不可</span>`;
          btn.classList.toggle('chip-good', ok);
          window.setTimeout(() => {
            btn.innerHTML = `${iconCopy}<span>コピー</span>`;
            btn.classList.remove('chip-good');
          }, 1800);
        });
      });
    });
  }
}

const rootEl = document.getElementById('app');
if (rootEl) {
  const app = new WorkbenchApp(rootEl);
  void app.init();
}
