import { describe, expect, it } from 'vitest';

import { renderHistogramCcdfSvg } from '../components/Charts';
import { renderProtocolDiagramPlayerHtml } from '../components/ProtocolDiagramPlayer';
import { renderTopologyFlowSvg } from '../components/TopologyFlow';
import {
  computeWireOverheadPct,
  findProtocolGuide,
  PROTOCOL_GUIDES,
  suggestProtocolGuideForScenario,
} from './protocolExplorer';

describe('protocolExplorer', () => {
  it('gRPC・vHAL・SOME/IP が重点プロトコルとして先頭に定義されている', () => {
    const featuredIds = PROTOCOL_GUIDES.filter((g) => g.featured).map((g) => g.id);
    expect(featuredIds).toEqual(['grpc_vss', 'vhal', 'someip_avtp']);
    for (const guide of PROTOCOL_GUIDES) {
      expect(guide.actors.length).toBeGreaterThanOrEqual(3);
      expect(guide.modes.length).toBeGreaterThanOrEqual(1);
      expect(guide.wireSegments.length).toBeGreaterThanOrEqual(2);
    }
  });

  it('シナリオ ID に応じた最適なプロトコル図解を提案する', () => {
    expect(suggestProtocolGuideForScenario('b2_canfd_vhal_grpc_aaos')).toBe('vhal');
    expect(suggestProtocolGuideForScenario('c2_vss_grpc_mqtt_v2c')).toBe('grpc_vss');
    expect(suggestProtocolGuideForScenario('b1_adasis_someip_dds_zenoh')).toBe('someip_avtp');
    expect(suggestProtocolGuideForScenario('c1_h3_vs_tcp_sovd_pqc_diag')).toBe('secoc_pqc');
    expect(suggestProtocolGuideForScenario('doip_uds_docan')).toBe('can_uds_doip');
  });

  it('ワイヤオーバーヘッド率を正確に算出する', () => {
    const grpc = findProtocolGuide('grpc_vss');
    const pct = computeWireOverheadPct(grpc.wireSegments);
    expect(pct).toBeGreaterThan(20);
    expect(pct).toBeLessThan(40);
  });

  it('プロトコル図解プレイヤーが SVG・6 境界・ワイヤバーを生成する', () => {
    const vhal = findProtocolGuide('vhal');
    const html = renderProtocolDiagramPlayerHtml({
      guide: vhal,
      mode: vhal.modes[0],
      stepIndex: 1,
      isPlaying: true,
    });
    expect(html).toContain('data-testid="protocol-seq-svg"');
    expect(html).toContain('data-step-index="1"');
    expect(html).toContain('VUR FILTER');
    expect(html).toContain('wire-bar');
  });

  it('CCDF ヒストグラムとトポロジフロー SVG を正常描画する', () => {
    const ccdf = renderHistogramCcdfSvg(
      [
        { upper_bound_us: 100, count: 40, cumulative_pct: 40, ccdf_pct: 60 },
        { upper_bound_us: 500, count: 55, cumulative_pct: 95, ccdf_pct: 5 },
        { upper_bound_us: 1200, count: 5, cumulative_pct: 100, ccdf_pct: 0 },
      ],
      800,
    );
    expect(ccdf).toContain('data-testid="chart-ccdf-svg"');
    expect(ccdf).toContain('DL 800.0µs');

    const flow = renderTopologyFlowSvg({
      scenario: {
        scenario_id: 'b2_canfd_vhal_grpc_aaos',
        title: 'B-2 VHAL gRPC',
        description: 'test',
        use_case: 'B-2',
        topology_kind: 'b2_canfd_vhal_grpc_aaos',
        profile_name: 'AaosVhalCarService',
        nodes: [
          { id: 'canfd_bus', role: 'source', protocol_id: 'can_fd_xl', transport_mode: 'virtual_can', local_ip: '127.0.0.10', local_port: 0 },
          { id: 'remote_vhal', role: 'gateway', protocol_id: 'vhal', transport_mode: 'grpc', local_ip: '127.0.0.11', local_port: 0 },
          { id: 'aaos_consumer', role: 'sink', protocol_id: 'grpc_vss', transport_mode: 'grpc', local_ip: '127.0.0.12', local_port: 0 },
        ],
        links: [
          { id: 'l1', source: 'canfd_bus', target: 'remote_vhal', protocol_id: 'can_fd_xl', bandwidth_bps: 2000000, base_delay_us: 100, jitter_us: 10, loss_rate: 0, profile_name: 'AaosVhalCarService' },
          { id: 'l2', source: 'remote_vhal', target: 'aaos_consumer', protocol_id: 'grpc_vss', bandwidth_bps: 100000000, base_delay_us: 150, jitter_us: 20, loss_rate: 0, profile_name: 'AaosVhalCarService' },
        ],
        traffic: { period_us: 10000, message_count: 20, payload_bytes: 64, continuous_interval_ms: 150, seed: 42, clock_strategy: 'virtual', enable_vsomeip_hop: false },
        thresholds: { max_p99_us: 5000, max_loss_rate: 0.05 },
      },
      runStatus: 'running',
      demoPlaying: false,
      impairment: { extra_delay_us: 200, jitter_us: 50, loss_rate: 0.05, stage_enabled: [true, false, true, true] },
      snapshot: null,
    });
    expect(flow).toContain('data-testid="topology-flow-svg"');
    expect(flow).toContain('data-animating="true"');
    expect(flow).toContain('BYPASS (OFF)');
    expect(flow).toContain('-5.0%');
  });
});
