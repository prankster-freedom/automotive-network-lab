import type { ScenarioDefinition } from '../api/types';

export interface TopologySummary {
  useCase: string;
  description: string;
  nodeLabels: string[];
  linkSummary: string;
  trafficSummary: string;
}

export function buildTopologySummary(scenario: ScenarioDefinition | undefined): TopologySummary | null {
  if (!scenario) {
    return null;
  }
  const nodeLabels = scenario.nodes.map((n) => `${n.id} (${n.protocol_id})`);
  const totalDelayUs = scenario.links.reduce((acc, l) => acc + Math.max(0, l.base_delay_us), 0);
  const linkSummary =
    scenario.links.length > 0
      ? `${scenario.nodes.length} nodes / ${scenario.links.length} links · base ${totalDelayUs.toFixed(0)} µs`
      : `${scenario.nodes.length} nodes`;
  const trafficSummary = `${scenario.traffic.message_count} msgs · ${scenario.traffic.payload_bytes} B · period ${(
    scenario.traffic.period_us / 1000
  ).toFixed(1)} ms`;

  return {
    useCase: scenario.use_case || 'E2E',
    description: scenario.description || scenario.title,
    nodeLabels,
    linkSummary,
    trafficSummary,
  };
}
