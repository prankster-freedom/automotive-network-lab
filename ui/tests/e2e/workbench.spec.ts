import { expect, test, type Page } from '@playwright/test';

declare const process: { env: Record<string, string | undefined> };

const LIVE_API = process.env.ANL_LIVE_API_URL ?? '';
const CAPTURE_GALLEY = process.env.ANL_CAPTURE_GALLEY === '1';
const GALLEY_DIR = '../work/dtp_review/galley';

function makeSnapshot(runId: string, scenarioId: string, profile: string, mult: number) {
  const seg = (v: number) => ({
    count: 32,
    min_us: v * 0.6,
    p50_us: v * 0.8,
    p95_us: v * 0.95,
    p99_us: v,
    p999_us: v * 1.05,
    max_us: v * 1.15,
    mean_us: v * 0.82,
    stddev_us: v * 0.12,
    iqr_us: v * 0.18,
    rfc3550_jitter_us: v * 0.05,
  });
  const s0 = seg(72 * mult);
  const s1 = seg(28 * mult);
  const s2 = seg(45 * mult);
  const s3 = seg(64 * mult);
  const s4 = seg(110 * mult);
  const totalP99 = s0.p99_us + s1.p99_us + s2.p99_us + s3.p99_us + s4.p99_us;
  return {
    run_id: runId,
    scenario_id: scenarioId,
    profile_name: profile,
    sample_count: 32,
    dropped_count: mult > 1.5 ? 1 : 0,
    ring_dropped_count: 0,
    duration_sec: 1.2,
    messages_per_sec: 960 / mult,
    effective_payload_mbps: 0.368 / mult,
    header_overhead_ratio: 0.42,
    loss_rate: mult > 1.5 ? 0.02 : 0.0,
    cpu_percent: 3.4,
    working_set_bytes: 18_432_000,
    total_latency: seg(totalP99),
    segment_latency: [s0, s1, s2, s3, s4],
    clock_diag: {
      platform_name: 'Windows QPC',
      clock_frequency_hz: 10_000_000,
      median_call_cost_ns: 32,
      p99_call_cost_ns: 75,
      uncertainty_tick_ns: 100,
      likely_tsc_backed: true,
      timer_period_1ms_applied: true,
      power_throttling_disabled: true,
      high_res_waitable_timer_available: true,
      note: 'TSC backed QPC',
    },
  };
}

interface MockOptions {
  delayStartMs?: number;
  delayPatchMs?: number;
  failHealthInitially?: boolean;
}

async function setupContractMock(page: Page, opts: MockOptions = {}) {
  const runs: Array<{
    run_id: string;
    scenario_id: string;
    profile_name: string;
    status: string;
    p99_us: number;
    p50_us: number;
    messages_per_sec: number;
    loss_rate: number;
    snapshot: ReturnType<typeof makeSnapshot>;
  }> = [];
  let seq = 0;
  let healthShouldFail = Boolean(opts.failHealthInitially);

  await page.addInitScript(() => {
    class MockTelemetryWebSocket {
      static CONNECTING = 0;
      static OPEN = 1;
      static CLOSING = 2;
      static CLOSED = 3;
      readyState = 1;
      onmessage: ((ev: { data: string }) => void) | null = null;
      constructor(_url: string) {
        (window as unknown as { __anlMockWs?: MockTelemetryWebSocket }).__anlMockWs = this;
      }
      send() {}
      close() {
        this.readyState = 3;
      }
    }
    (window as unknown as { WebSocket: typeof MockTelemetryWebSocket }).WebSocket =
      MockTelemetryWebSocket;
  });

  await page.route('**/api/v1/health', async (route) => {
    if (healthShouldFail) {
      await route.fulfill({ status: 503, contentType: 'application/json', body: '{"error":"offline"}' });
      return;
    }
    await route.fulfill({
      status: 200,
      contentType: 'application/json',
      body: JSON.stringify({
        status: 'ok',
        version: '0.1.0',
        ws_url: 'ws://127.0.0.1:8081/ws/v1/telemetry',
        clock_diag: makeSnapshot('h', 's', 'NativeBaseline', 1).clock_diag,
        presets: [
          'NativeBaseline',
          'Qnx8IoSockRt',
          'Qnx8AlloyKoreIntegrated',
          'AaosVhalCarService',
          'AaosSdvSomeIpVsock',
          'HypervisorVirtioNet',
          'HypervisorVirtioCan',
        ],
      }),
    });
  });

  await page.route('**/api/v1/scenarios', async (route) => {
    await route.fulfill({
      status: 200,
      contentType: 'application/json',
      body: JSON.stringify([
        {
          scenario_id: 'canfd_zcu_1722_someip',
          title: 'A-1 最小 E2E: CAN FD → ZCU → IEEE 1722 ACF / SOME/IP',
          description: 'CAN FD 仮想バスから ZCU Gateway を経由し IEEE 1722 ACF-CAN / SOME/IP へ中継する標準ベンチマーク',
          use_case: 'A-1',
          topology_kind: 'canfd_zcu_1722_someip',
          profile_name: 'NativeBaseline',
          nodes: [
            { id: 'ecu_ctrl', role: 'client', protocol_id: 'can_fd_xl', transport_mode: 'can_fd', local_ip: '127.0.0.10', local_port: 0 },
            { id: 'zcu_gw', role: 'gateway', protocol_id: 'avtp_1722', transport_mode: 'ntscf', local_ip: '127.0.0.11', local_port: 0 },
            { id: 'central_hpc', role: 'server', protocol_id: 'someip', transport_mode: 'udp_tp', local_ip: '127.0.0.20', local_port: 0 },
          ],
          links: [
            { id: 'l1', source: 'ecu_ctrl', target: 'zcu_gw', protocol_id: 'can_fd_xl', bandwidth_bps: 2000000, base_delay_us: 50, jitter_us: 10, loss_rate: 0, profile_name: 'NativeBaseline' },
            { id: 'l2', source: 'zcu_gw', target: 'central_hpc', protocol_id: 'avtp_1722', bandwidth_bps: 1000000000, base_delay_us: 80, jitter_us: 15, loss_rate: 0, profile_name: 'NativeBaseline' },
          ],
          traffic: {
            period_us: 1000,
            message_count: 32,
            payload_bytes: 48,
            continuous_interval_ms: 150,
            seed: 42,
            clock_strategy: 'virtual',
            enable_vsomeip_hop: true,
          },
          thresholds: { max_p99_us: 250000, max_loss_rate: 0.05 },
        },
        {
          scenario_id: 'b2_canfd_vhal_grpc_aaos',
          title: 'B-2 拡張ベンチマーク: CAN-FD → Remote VHAL (gRPC) → AAOS IVI 対比',
          description: '仮想化 AAOS（Trout Remote VHAL 構成）を想定し、Remote VHAL（gRPC）および IN-PROC AIDL 経路を評価',
          use_case: 'B-2',
          topology_kind: 'b2_canfd_vhal_grpc_aaos',
          profile_name: 'AaosVhalCarService',
          nodes: [
            { id: 'canfd_vehicle_bus', role: 'client', protocol_id: 'can_fd_xl', transport_mode: 'can_fd', local_ip: '127.0.0.10', local_port: 0 },
            { id: 'remote_vhal_host', role: 'gateway', protocol_id: 'vhal', transport_mode: 'remote_grpc', local_ip: '127.0.0.1', local_port: 0 },
            { id: 'aaos_vss_consumer', role: 'server', protocol_id: 'grpc_vss', transport_mode: 'server_stream', local_ip: '127.0.0.1', local_port: 0 },
          ],
          links: [
            { id: 'link_canfd_to_vhal', source: 'canfd_vehicle_bus', target: 'remote_vhal_host', protocol_id: 'vhal', bandwidth_bps: 1000000000, base_delay_us: 60, jitter_us: 15, loss_rate: 0, profile_name: 'AaosVhalCarService' },
            { id: 'link_vhal_to_vss_grpc', source: 'remote_vhal_host', target: 'aaos_vss_consumer', protocol_id: 'grpc_vss', bandwidth_bps: 1000000000, base_delay_us: 80, jitter_us: 20, loss_rate: 0, profile_name: 'AaosVhalCarService' },
          ],
          traffic: {
            period_us: 10000,
            message_count: 20,
            payload_bytes: 128,
            continuous_interval_ms: 180,
            seed: 405,
            clock_strategy: 'virtual',
            enable_vsomeip_hop: false,
          },
          thresholds: { max_p99_us: 500000, max_loss_rate: 0.05 },
        },
        {
          scenario_id: 'c1_h3_vs_tcp_sovd_pqc_diag',
          title: 'C-1 標準ベンチマーク: HTTP/3 vs TCP ＋ SOVD→DoIP→DoCAN/UDS ＋ P-256 vs ML-DSA-44 署名',
          description: 'TLS 1.3 ハイブリッド PQC (X25519MLKEM768) + HTTP/3 + ML-DSA-44 + SOVD→DoIP→DoCAN/UDS 評価',
          use_case: 'C-1',
          topology_kind: 'c1_h3_vs_tcp_sovd_pqc_diag',
          profile_name: 'NativeBaseline',
          nodes: [
            { id: 'ota_cloud_client', role: 'client', protocol_id: 'http3_quic', transport_mode: 'pqc_x25519mlkem768', local_ip: '127.0.0.1', local_port: 0 },
            { id: 'tcu_sovd_gw', role: 'gateway', protocol_id: 'sovd_uds', transport_mode: 'ml_dsa_44', local_ip: '127.0.0.1', local_port: 0 },
            { id: 'target_ecu_docan', role: 'server', protocol_id: 'can_uds_doip', transport_mode: 'docan_isotp', local_ip: '127.0.0.20', local_port: 0 },
          ],
          links: [
            { id: 'l1', source: 'ota_cloud_client', target: 'tcu_sovd_gw', protocol_id: 'http3_quic', bandwidth_bps: 50000000, base_delay_us: 1500, jitter_us: 200, loss_rate: 0, profile_name: 'NativeBaseline' },
            { id: 'l2', source: 'tcu_sovd_gw', target: 'target_ecu_docan', protocol_id: 'sovd_uds', bandwidth_bps: 100000000, base_delay_us: 150, jitter_us: 25, loss_rate: 0, profile_name: 'NativeBaseline' },
          ],
          traffic: {
            period_us: 20000,
            message_count: 8,
            payload_bytes: 2420,
            continuous_interval_ms: 200,
            seed: 505,
            clock_strategy: 'virtual',
            enable_vsomeip_hop: false,
          },
          thresholds: { max_p99_us: 500000, max_loss_rate: 0.05 },
        },
        {
          scenario_id: 'c2_vss_grpc_mqtt_v2c',
          title: 'C-2 拡張ベンチマーク: VSS Databroker (gRPC) vs MQTT 5.0 V2C 比較',
          description: 'COVESA VSS 信号を Kuksa.val v2 互換 gRPC Databroker で集約し MQTT 5.0 V2C 経路と対比',
          use_case: 'C-2',
          topology_kind: 'c2_vss_grpc_mqtt_v2c',
          profile_name: 'NativeBaseline',
          nodes: [
            { id: 'vss_grpc_databroker', role: 'client', protocol_id: 'grpc_vss', transport_mode: 'server_stream', local_ip: '127.0.0.1', local_port: 0 },
            { id: 'tcu_v2c_bridge', role: 'gateway', protocol_id: 'vss_mqtt', transport_mode: 'mqtt5_loopback', local_ip: '127.0.0.1', local_port: 0 },
            { id: 'v2c_cloud_broker', role: 'server', protocol_id: 'vss_mqtt', transport_mode: 'mqtt5_loopback', local_ip: '127.0.0.1', local_port: 0 },
          ],
          links: [
            { id: 'link_vss_grpc', source: 'vss_grpc_databroker', target: 'tcu_v2c_bridge', protocol_id: 'grpc_vss', bandwidth_bps: 1000000000, base_delay_us: 50, jitter_us: 10, loss_rate: 0, profile_name: 'NativeBaseline' },
            { id: 'link_tcu_mqtt5', source: 'tcu_v2c_bridge', target: 'v2c_cloud_broker', protocol_id: 'vss_mqtt', bandwidth_bps: 20000000, base_delay_us: 400, jitter_us: 60, loss_rate: 0, profile_name: 'NativeBaseline' },
          ],
          traffic: {
            period_us: 10000,
            message_count: 16,
            payload_bytes: 128,
            continuous_interval_ms: 180,
            seed: 808,
            clock_strategy: 'virtual',
            enable_vsomeip_hop: false,
          },
          thresholds: { max_p99_us: 500000, max_loss_rate: 0.05 },
        },
      ]),
    });
  });

  await page.route('**/api/v1/runs', async (route) => {
    const method = route.request().method();
    if (method === 'GET') {
      await route.fulfill({
        status: 200,
        contentType: 'application/json',
        body: JSON.stringify(
          runs.map((r) => ({
            run_id: r.run_id,
            scenario_id: r.scenario_id,
            profile_name: r.profile_name,
            status: r.status,
            p99_us: r.p99_us,
            p50_us: r.p50_us,
            messages_per_sec: r.messages_per_sec,
            loss_rate: r.loss_rate,
          })),
        ),
      });
      return;
    }
    if (method === 'POST') {
      if (opts.delayStartMs) {
        await new Promise((r) => setTimeout(r, opts.delayStartMs));
      }
      const body = route.request().postDataJSON() as {
        scenario_id: string;
        profile_name: string;
      };
      seq += 1;
      const runId = `run-${seq}-${body.scenario_id}`;
      const mult = body.scenario_id === 'c1_h3_vs_tcp_sovd_pqc_diag' ? (body.profile_name === 'NativeBaseline' ? 60 : 95) : body.profile_name === 'NativeBaseline' ? 1.0 : 2.35;
      const snap = makeSnapshot(runId, body.scenario_id, body.profile_name, mult);
      runs.push({
        run_id: runId,
        scenario_id: body.scenario_id,
        profile_name: body.profile_name,
        status: 'running',
        p99_us: snap.total_latency.p99_us,
        p50_us: snap.total_latency.p50_us,
        messages_per_sec: snap.messages_per_sec,
        loss_rate: snap.loss_rate,
        snapshot: snap,
      });
      await route.fulfill({
        status: 201,
        contentType: 'application/json',
        body: JSON.stringify({
          run_id: runId,
          scenario_id: body.scenario_id,
          profile_name: body.profile_name,
          status: 'running',
          ws_url: 'ws://127.0.0.1:8081/ws/v1/telemetry',
          clock_diag: snap.clock_diag,
        }),
      });
    }
  });

  await page.route('**/api/v1/runs/*/impairment', async (route) => {
    if (opts.delayPatchMs) {
      await new Promise((r) => setTimeout(r, opts.delayPatchMs));
    }
    const body = route.request().postDataJSON();
    await route.fulfill({
      status: 200,
      contentType: 'application/json',
      body: JSON.stringify(body),
    });
  });

  await page.route('**/api/v1/runs/*/artifacts', async (route) => {
    const url = route.request().url();
    const match = url.match(/\/runs\/([^/]+)\/artifacts/);
    const runId = match ? match[1] : 'run-1';
    await route.fulfill({
      status: 200,
      contentType: 'application/json',
      body: JSON.stringify({
        run_id: runId,
        output_dir: `work/runs/${runId}`,
        artifacts: [
          { name: 'summary.md', path: `work/runs/${runId}/summary.md`, download_url: `/api/v1/runs/${runId}/artifacts/summary.md`, size_bytes: 5420, exists: true },
          { name: 'latency_breakdown.svg', path: `work/runs/${runId}/latency_breakdown.svg`, download_url: `/api/v1/runs/${runId}/artifacts/latency_breakdown.svg`, size_bytes: 9812, exists: true },
          { name: 'latency_ccdf.svg', path: `work/runs/${runId}/latency_ccdf.svg`, download_url: `/api/v1/runs/${runId}/artifacts/latency_ccdf.svg`, size_bytes: 8420, exists: true },
          { name: 'summary.json', path: `work/runs/${runId}/summary.json`, download_url: `/api/v1/runs/${runId}/artifacts/summary.json`, size_bytes: 2148, exists: true },
          { name: 'metrics.csv', path: `work/runs/${runId}/metrics.csv`, download_url: `/api/v1/runs/${runId}/artifacts/metrics.csv`, size_bytes: 842, exists: true },
          { name: 'capture.pcapng', path: `work/runs/${runId}/capture.pcapng`, download_url: `/api/v1/runs/${runId}/artifacts/capture.pcapng`, size_bytes: 4096, exists: true },
          { name: 'trace.pftrace', path: `work/runs/${runId}/trace.pftrace`, download_url: `/api/v1/runs/${runId}/artifacts/trace.pftrace`, size_bytes: 3584, exists: true },
        ],
      }),
    });
  });

  await page.route('**/api/v1/runs/*/stop', async (route) => {
    const url = route.request().url();
    const match = url.match(/\/runs\/([^/]+)\/stop/);
    const runId = match ? match[1] : 'run-1';
    const rec = runs.find((r) => r.run_id === runId) ?? runs[runs.length - 1];
    if (rec) rec.status = 'stopped';
    const snap = rec?.snapshot ?? makeSnapshot(runId, 'canfd_zcu_1722_someip', 'NativeBaseline', 1);
    await route.fulfill({
      status: 200,
      contentType: 'application/json',
      body: JSON.stringify({
        run_id: runId,
        status: 'stopped',
        summary: snap,
        artifacts: [
          { name: 'summary.md', path: `work/runs/${runId}/summary.md`, download_url: `/api/v1/runs/${runId}/artifacts/summary.md`, size_bytes: 5420, exists: true },
          { name: 'latency_breakdown.svg', path: `work/runs/${runId}/latency_breakdown.svg`, download_url: `/api/v1/runs/${runId}/artifacts/latency_breakdown.svg`, size_bytes: 9812, exists: true },
          { name: 'latency_ccdf.svg', path: `work/runs/${runId}/latency_ccdf.svg`, download_url: `/api/v1/runs/${runId}/artifacts/latency_ccdf.svg`, size_bytes: 8420, exists: true },
          { name: 'summary.json', path: `work/runs/${runId}/summary.json`, download_url: `/api/v1/runs/${runId}/artifacts/summary.json`, size_bytes: 2148, exists: true },
          { name: 'metrics.csv', path: `work/runs/${runId}/metrics.csv`, download_url: `/api/v1/runs/${runId}/artifacts/metrics.csv`, size_bytes: 842, exists: true },
          { name: 'capture.pcapng', path: `work/runs/${runId}/capture.pcapng`, download_url: `/api/v1/runs/${runId}/artifacts/capture.pcapng`, size_bytes: 4096, exists: true },
          { name: 'trace.pftrace', path: `work/runs/${runId}/trace.pftrace`, download_url: `/api/v1/runs/${runId}/artifacts/trace.pftrace`, size_bytes: 3584, exists: true },
        ],
      }),
    });
  });

  await page.route('**/api/v1/compare*', async (route) => {
    const u = new URL(route.request().url());
    const bId = u.searchParams.get('baseline') ?? '';
    const cId = u.searchParams.get('candidate') ?? '';
    const base = runs.find((r) => r.run_id === bId)?.snapshot ?? makeSnapshot(bId, 'canfd_zcu_1722_someip', 'NativeBaseline', 1);
    const cand = runs.find((r) => r.run_id === cId)?.snapshot ?? makeSnapshot(cId, 'canfd_zcu_1722_someip', 'AaosVhalCarService', 2.35);
    const diffLat = (b: typeof base.total_latency, c: typeof cand.total_latency) => ({
      p50_delta_us: c.p50_us - b.p50_us,
      p50_delta_pct: b.p50_us > 0 ? ((c.p50_us - b.p50_us) / b.p50_us) * 100 : 0,
      p95_delta_us: c.p95_us - b.p95_us,
      p95_delta_pct: b.p95_us > 0 ? ((c.p95_us - b.p95_us) / b.p95_us) * 100 : 0,
      p99_delta_us: c.p99_us - b.p99_us,
      p99_delta_pct: b.p99_us > 0 ? ((c.p99_us - b.p99_us) / b.p99_us) * 100 : 0,
      max_delta_us: c.max_us - b.max_us,
      max_delta_pct: b.max_us > 0 ? ((c.max_us - b.max_us) / b.max_us) * 100 : 0,
      mean_delta_us: c.mean_us - b.mean_us,
      mean_delta_pct: b.mean_us > 0 ? ((c.mean_us - b.mean_us) / b.mean_us) * 100 : 0,
    });
    await route.fulfill({
      status: 200,
      contentType: 'application/json',
      body: JSON.stringify({
        baseline_run_id: base.run_id,
        candidate_run_id: cand.run_id,
        scenario_id: cand.scenario_id,
        baseline_profile: base.profile_name,
        candidate_profile: cand.profile_name,
        messages_per_sec_delta: cand.messages_per_sec - base.messages_per_sec,
        messages_per_sec_delta_pct: ((cand.messages_per_sec - base.messages_per_sec) / base.messages_per_sec) * 100,
        effective_payload_mbps_delta: cand.effective_payload_mbps - base.effective_payload_mbps,
        effective_payload_mbps_delta_pct: -57.4,
        header_overhead_ratio_delta: 0,
        loss_rate_delta: cand.loss_rate - base.loss_rate,
        total_latency: diffLat(base.total_latency, cand.total_latency),
        segment_latency: base.segment_latency.map((s, idx) => diffLat(s, cand.segment_latency[idx])),
        baseline_snapshot: base,
        candidate_snapshot: cand,
      }),
    });
  });

  return {
    setHealthOnline: () => {
      healthShouldFail = false;
    },
    pushTelemetry: async (
      runId: string,
      scenarioId: string,
      profile: string,
      mult: number,
      extraDelayUs: number,
      stageEnabled: [boolean, boolean, boolean, boolean] = [true, true, true, true],
      status: 'running' | 'completed' | 'stopped' | 'error' = 'running',
    ) => {
      const snap = makeSnapshot(runId, scenarioId, profile, mult);
      await page.evaluate(
        ({ payload }) => {
          const ws = (window as unknown as { __anlMockWs?: { onmessage?: (ev: { data: string }) => void } }).__anlMockWs;
          ws?.onmessage?.({ data: JSON.stringify(payload) });
        },
        {
          payload: {
            type: 'telemetry',
            run_id: runId,
            status,
            timestamp_ms: Date.now(),
            snapshot: snap,
            impairment: {
              extra_delay_us: extraDelayUs,
              jitter_us: 0,
              loss_rate: 0,
              stage_enabled: stageEnabled,
            },
          },
        },
      );
    },
  };
}

test('E2E ワークベンチ: 実行・フォーカス維持・単位統一・成果物導線・レスポンシブ確認', async ({ page }) => {
  const mock = LIVE_API ? null : await setupContractMock(page);
  const targetUrl = LIVE_API ? `/?api=${encodeURIComponent(LIVE_API)}` : '/';

  await page.goto(targetUrl);
  await expect(page.getByTestId('engine-status')).toContainText('Engine Connected');
  await expect(page.getByTestId('app-version')).toBeVisible();
  await expect(page.getByTestId('scenario-summary')).toContainText('A-1');
  await expect(page.getByTestId('scenario-summary')).toContainText('ecu_ctrl (can_fd_xl)');

  if (mock) {
    await page.getByTestId('scenario-select').selectOption('b2_canfd_vhal_grpc_aaos');
    await expect(page.getByTestId('scenario-summary')).toContainText('remote_vhal_host (vhal)');
    await page.getByTestId('scenario-select').selectOption('c2_vss_grpc_mqtt_v2c');
    await expect(page.getByTestId('scenario-summary')).toContainText('vss_grpc_databroker (grpc_vss)');
    await page.getByTestId('scenario-select').selectOption('canfd_zcu_1722_someip');
  }

  // 1本目開始 → 実行中は開始条件フォームがロックされること（Issue #11）
  await page.getByTestId('start-run-btn').click();
  await expect(page.getByTestId('run-status')).toContainText('running');
  await expect(page.getByTestId('scenario-select')).toBeDisabled();
  await expect(page.getByTestId('profile-select')).toBeDisabled();
  await expect(page.getByTestId('clock-select')).toBeDisabled();
  await expect(page.getByTestId('seed-input')).toBeDisabled();

  // 1点目受信で SVG マーカーが描画されること（Issue #10）
  if (mock) {
    await mock.pushTelemetry('run-1-canfd_zcu_1722_someip', 'canfd_zcu_1722_someip', 'NativeBaseline', 1.0, 0);
    await expect(page.getByTestId('chart-marker-p99')).toBeVisible();
    if (CAPTURE_GALLEY) {
      await page.screenshot({ path: `${GALLEY_DIR}/workbench-1point-light-1440.png`, fullPage: true });
    }

    // フォーカス維持 & input 即時ラベル更新 & トグル巻き戻り防止（Issue #9）
    const delaySlider = page.getByTestId('delay-slider');
    await delaySlider.focus();
    await delaySlider.evaluate((el) => {
      const inp = el as HTMLInputElement;
      inp.value = '1250';
      inp.dispatchEvent(new Event('input', { bubbles: true }));
    });
    await expect(page.locator('#lbl-delay-val')).toHaveText('1.25 ms');
    await mock.pushTelemetry('run-1-canfd_zcu_1722_someip', 'canfd_zcu_1722_someip', 'NativeBaseline', 1.15, 0);
    const activeIdAfterWs = await page.evaluate(() => document.activeElement?.id ?? '');
    expect(activeIdAfterWs).toBe('rng-delay');

    const stageBToggle = page.locator('input[data-stage-idx="1"]');
    await stageBToggle.uncheck();
    await expect(stageBToggle).not.toBeChecked();
    await delaySlider.dispatchEvent('change');
  } else {
    await page.waitForTimeout(450);
  }

  await page.getByTestId('stop-run-btn').click();
  await expect(page.getByTestId('scenario-select')).toBeEnabled();
  await expect(page.getByTestId('artifact-list')).toContainText('summary.md');
  await expect(page.getByTestId('artifact-list')).toContainText('capture.pcapng');
  await expect(page.getByTestId('copy-path-btn').first()).toBeVisible();

  // 2本目（AaosVhalCarService）で比較 → 同一ラン比較不可・過去ラン成果物再参照確認（Issue #11, #12）
  await page.getByTestId('profile-select').selectOption('AaosVhalCarService');
  await page.getByTestId('start-run-btn').click();
  if (mock) {
    await mock.pushTelemetry('run-2-canfd_zcu_1722_someip', 'canfd_zcu_1722_someip', 'AaosVhalCarService', 2.0, 500);
    await mock.pushTelemetry('run-2-canfd_zcu_1722_someip', 'canfd_zcu_1722_someip', 'AaosVhalCarService', 2.35, 500);
    await mock.pushTelemetry('run-2-canfd_zcu_1722_someip', 'canfd_zcu_1722_someip', 'AaosVhalCarService', 2.6, 500);
  } else {
    await page.waitForTimeout(450);
  }
  await page.getByTestId('stop-run-btn').click();
  await expect(page.getByTestId('run-status')).toContainText('stopped');
  await expect(page.getByTestId('scenario-select')).toBeEnabled();
  await expect(page.getByTestId('candidate-select').locator('option')).toHaveCount(3);

  await page.getByTestId('baseline-select').selectOption('run-1-canfd_zcu_1722_someip');
  await page.getByTestId('candidate-select').selectOption('run-1-canfd_zcu_1722_someip');
  await expect(page.getByTestId('compare-btn')).toBeDisabled();

  await page.getByTestId('candidate-select').selectOption('run-2-canfd_zcu_1722_someip');
  await expect(page.getByTestId('compare-btn')).toBeEnabled();
  await page.getByTestId('compare-btn').click();
  await expect(page.locator('table.data-table')).toBeVisible();
  await expect(page.locator('table.data-table')).toContainText('全体 (T5-T0)');

  // 過去ラン (run-1) のアーティファクトを再取得できること（Issue #12）
  if (mock) {
    await page.getByTestId('artifact-run-select').selectOption('run-1-canfd_zcu_1722_someip');
    await expect(page.getByTestId('artifact-list')).toContainText('run-1-canfd_zcu_1722_someip/capture.pcapng');
  }

  // 水平はみ出しゼロ確認（1440px）
  const overflowDesktop = await page.evaluate(
    () => document.documentElement.scrollWidth - document.documentElement.clientWidth,
  );
  expect(overflowDesktop).toBeLessThanOrEqual(1);

  if (CAPTURE_GALLEY) {
    await page.screenshot({ path: `${GALLEY_DIR}/workbench-light-1440.png`, fullPage: true });
  }

  // Dark テーマ切替確認
  await page.getByTestId('theme-toggle').click();
  const metaContent = await page.locator('meta[name="color-scheme"]').getAttribute('content');
  expect(['dark', 'light', 'light dark']).toContain(metaContent);

  if (CAPTURE_GALLEY) {
    await page.screenshot({ path: `${GALLEY_DIR}/workbench-dark-1440.png`, fullPage: true });
  }

  // 中幅 1024px 2 列レイアウト確認（Issue #13）
  await page.setViewportSize({ width: 1024, height: 900 });
  const overflow1024 = await page.evaluate(
    () => document.documentElement.scrollWidth - document.documentElement.clientWidth,
  );
  expect(overflow1024).toBeLessThanOrEqual(1);
  if (CAPTURE_GALLEY) {
    await page.screenshot({ path: `${GALLEY_DIR}/workbench-dark-1024.png`, fullPage: true });
  }

  // 狭幅 900px 2 列レスポンシブ確認
  await page.setViewportSize({ width: 900, height: 900 });
  const overflow900 = await page.evaluate(
    () => document.documentElement.scrollWidth - document.documentElement.clientWidth,
  );
  expect(overflow900).toBeLessThanOrEqual(1);
  if (CAPTURE_GALLEY) {
    await page.screenshot({ path: `${GALLEY_DIR}/workbench-dark-900.png`, fullPage: true });
  }

  // モバイル狭幅 420px 1 列レスポンシブ確認
  await page.setViewportSize({ width: 420, height: 900 });
  const overflow420 = await page.evaluate(
    () => document.documentElement.scrollWidth - document.documentElement.clientWidth,
  );
  expect(overflow420).toBeLessThanOrEqual(1);
  if (CAPTURE_GALLEY) {
    await page.screenshot({ path: `${GALLEY_DIR}/workbench-dark-420.png`, fullPage: true });
  }
});

test('E2E ワークベンチ: 未接続時の再接続導線と大遅延 ms 単位統一', async ({ page }) => {
  if (LIVE_API) {
    test.skip();
    return;
  }
  const mock = await setupContractMock(page, { failHealthInitially: true });
  await page.goto('/');

  await expect(page.getByTestId('engine-status')).toContainText('Engine Disconnected');
  await expect(page.getByTestId('reconnect-btn')).toBeVisible();
  if (CAPTURE_GALLEY) {
    await page.screenshot({ path: `${GALLEY_DIR}/workbench-disconnected-light-1440.png`, fullPage: true });
  }

  mock.setHealthOnline();
  await page.getByTestId('reconnect-btn').click();
  await expect(page.getByTestId('engine-status')).toContainText('Engine Connected');

  // 大遅延シナリオ (C-1) を 2 本比較し、ホップ内訳・比較表・重ね合わせがすべて ms 統一されることを確認
  await page.getByTestId('scenario-select').selectOption('c1_h3_vs_tcp_sovd_pqc_diag');
  await page.getByTestId('start-run-btn').click();
  await mock.pushTelemetry('run-1-c1_h3_vs_tcp_sovd_pqc_diag', 'c1_h3_vs_tcp_sovd_pqc_diag', 'NativeBaseline', 60, 0);
  await page.getByTestId('stop-run-btn').click();

  await page.getByTestId('profile-select').selectOption('AaosVhalCarService');
  await page.getByTestId('start-run-btn').click();
  await mock.pushTelemetry('run-2-c1_h3_vs_tcp_sovd_pqc_diag', 'c1_h3_vs_tcp_sovd_pqc_diag', 'AaosVhalCarService', 95, 0);
  await page.getByTestId('stop-run-btn').click();

  await page.getByTestId('compare-btn').click();
  await expect(page.locator('#compare-table-caption')).toContainText('単位: ms');
  await expect(page.locator('#hop-breakdown-slot')).not.toContainText('µs');
  if (CAPTURE_GALLEY) {
    await page.screenshot({ path: `${GALLEY_DIR}/workbench-ms-compare-light-1440.png`, fullPage: true });
  }
});

test('E2E ワークベンチ: トポロジフローアニメーション・プロトコル図解ステップ再生・CCDF 表示', async ({ page }) => {
  if (LIVE_API) {
    test.skip();
    return;
  }
  await setupContractMock(page);
  await page.goto('/');

  // 1. トポロジフロー SVG アニメーションのデモ再生/停止トグル
  const flowSvg = page.getByTestId('topology-flow-svg');
  await expect(flowSvg).toBeVisible();
  await expect(flowSvg).toHaveAttribute('data-animating', 'true');
  await page.getByTestId('flow-demo-toggle').click();
  await expect(flowSvg).toHaveAttribute('data-animating', 'false');
  await page.getByTestId('flow-demo-toggle').click();
  await expect(flowSvg).toHaveAttribute('data-animating', 'true');

  // 2. プロトコル図解・6 境界ステップ再生（gRPC / vHAL / SOME/IP 重点切替）
  await expect(page.getByTestId('protocol-explorer')).toBeVisible();
  await page.getByTestId('proto-tab-vhal').click();
  await expect(page.getByTestId('protocol-step-callout')).toContainText('CAN-FD');
  await page.getByTestId('guide-next-btn').click();
  await expect(page.getByTestId('protocol-seq-svg')).toHaveAttribute('data-step-index', '1');
  await expect(page.getByTestId('protocol-step-callout')).toContainText('VUR FILTER');

  await page.getByTestId('proto-mode-large_parcelable').click();
  await expect(page.getByTestId('protocol-step-callout')).toContainText('8KB PROP');

  await page.getByTestId('proto-tab-someip_avtp').click();
  await expect(page.getByTestId('protocol-step-callout')).toContainText('SD OFFER');
  await page.getByTestId('proto-mode-tcp_hol').click();
  await expect(page.getByTestId('protocol-step-callout')).toContainText('TCP PUSH');

  // 3. CCDF ヒストグラム領域の存在確認
  await expect(page.getByTestId('chart-ccdf-svg')).toBeVisible();
});

