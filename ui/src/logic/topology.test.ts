import { describe, expect, it } from 'vitest';
import type { ScenarioDefinition } from '../api/types';
import { buildTopologySummary } from './topology';

describe('topology summary', () => {
  it('returns null when scenario is undefined', () => {
    expect(buildTopologySummary(undefined)).toBeNull();
  });

  it('builds node chain, base link delay sum, and traffic summary', () => {
    const scenario: ScenarioDefinition = {
      scenario_id: 'c1_h3_vs_tcp_sovd_pqc_diag',
      title: 'C-1 標準ベンチマーク',
      description: 'HTTP/3 + PQC + SOVD + DoIP/DoCAN',
      use_case: 'C-1',
      topology_kind: 'c1_h3_vs_tcp_sovd_pqc_diag',
      profile_name: 'NativeBaseline',
      nodes: [
        { id: 'ota_cloud_client', role: 'client', protocol_id: 'http3_quic', transport_mode: 'pqc', local_ip: '127.0.0.1', local_port: 0 },
        { id: 'tcu_sovd_gw', role: 'gateway', protocol_id: 'sovd_uds', transport_mode: 'ml_dsa_44', local_ip: '127.0.0.1', local_port: 0 },
        { id: 'target_ecu_docan', role: 'server', protocol_id: 'can_uds_doip', transport_mode: 'docan_isotp', local_ip: '127.0.0.20', local_port: 0 },
      ],
      links: [
        { id: 'l1', source: 'ota_cloud_client', target: 'tcu_sovd_gw', protocol_id: 'http3_quic', bandwidth_bps: 50_000_000, base_delay_us: 1500, jitter_us: 200, loss_rate: 0, profile_name: 'NativeBaseline' },
        { id: 'l2', source: 'tcu_sovd_gw', target: 'target_ecu_docan', protocol_id: 'sovd_uds', bandwidth_bps: 100_000_000, base_delay_us: 150, jitter_us: 25, loss_rate: 0, profile_name: 'NativeBaseline' },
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
    };

    const summary = buildTopologySummary(scenario);
    expect(summary).not.toBeNull();
    expect(summary?.useCase).toBe('C-1');
    expect(summary?.nodeLabels).toEqual([
      'ota_cloud_client (http3_quic)',
      'tcu_sovd_gw (sovd_uds)',
      'target_ecu_docan (can_uds_doip)',
    ]);
    expect(summary?.linkSummary).toContain('3 nodes / 2 links');
    expect(summary?.linkSummary).toContain('1650 µs');
    expect(summary?.trafficSummary).toContain('2420 B');
  });

  it('summarizes grpc_vss and vhal node chains cleanly', () => {
    const scenario: ScenarioDefinition = {
      scenario_id: 'b2_canfd_vhal_grpc_aaos',
      title: 'B-2 拡張: CAN FD → Remote VHAL (gRPC) → AAOS VHAL',
      description: 'Remote VHAL over gRPC Streaming',
      use_case: 'B-2',
      topology_kind: 'b2_canfd_vhal_grpc_aaos',
      profile_name: 'AaosVhalCarService',
      nodes: [
        { id: 'can_ecu', role: 'client', protocol_id: 'can_fd_xl', transport_mode: 'can_fd', local_ip: '127.0.0.10', local_port: 0 },
        { id: 'zcu_vhal_host', role: 'gateway', protocol_id: 'vhal', transport_mode: 'remote_grpc', local_ip: '127.0.0.1', local_port: 0 },
        { id: 'aaos_car_service', role: 'server', protocol_id: 'grpc_vss', transport_mode: 'server_stream', local_ip: '127.0.0.1', local_port: 0 },
      ],
      links: [
        { id: 'l1', source: 'can_ecu', target: 'zcu_vhal_host', protocol_id: 'can_fd_xl', bandwidth_bps: 2_000_000, base_delay_us: 40, jitter_us: 8, loss_rate: 0, profile_name: 'NativeBaseline' },
        { id: 'l2', source: 'zcu_vhal_host', target: 'aaos_car_service', protocol_id: 'vhal', bandwidth_bps: 1_000_000_000, base_delay_us: 120, jitter_us: 20, loss_rate: 0, profile_name: 'AaosVhalCarService' },
      ],
      traffic: {
        period_us: 10000,
        message_count: 16,
        payload_bytes: 64,
        continuous_interval_ms: 150,
        seed: 707,
        clock_strategy: 'virtual',
        enable_vsomeip_hop: false,
      },
      thresholds: { max_p99_us: 500000, max_loss_rate: 0.05 },
    };

    const summary = buildTopologySummary(scenario);
    expect(summary?.nodeLabels).toEqual([
      'can_ecu (can_fd_xl)',
      'zcu_vhal_host (vhal)',
      'aaos_car_service (grpc_vss)',
    ]);
    expect(summary?.linkSummary).toContain('160 µs');
  });
});
