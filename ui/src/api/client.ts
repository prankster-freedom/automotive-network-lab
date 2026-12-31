import type {
  ArtifactItem,
  HealthResponse,
  MetricsDiffResult,
  RunListItem,
  RuntimeImpairmentConfig,
  ScenarioDefinition,
  StartRunRequest,
  StartRunResponse,
  StopRunResponse,
  TelemetryMessage,
} from './types';

export function isValidTelemetryMessage(raw: unknown): raw is TelemetryMessage {
  if (typeof raw !== 'object' || raw === null) {
    return false;
  }
  const obj = raw as Record<string, unknown>;
  if (obj.type !== 'telemetry' || typeof obj.run_id !== 'string' || typeof obj.status !== 'string') {
    return false;
  }
  if (typeof obj.timestamp_ms !== 'number' || typeof obj.snapshot !== 'object' || obj.snapshot === null) {
    return false;
  }
  const snap = obj.snapshot as Record<string, unknown>;
  if (typeof snap.total_latency !== 'object' || !Array.isArray(snap.segment_latency)) {
    return false;
  }
  if (snap.segment_latency.length !== 5) {
    return false;
  }
  const imp = obj.impairment as Record<string, unknown> | undefined;
  return Boolean(imp && Array.isArray(imp.stage_enabled) && imp.stage_enabled.length === 4);
}

export class ControlApiClient {
  constructor(private readonly baseUrl: string) {}

  get apiBase(): string {
    return this.baseUrl.replace(/\/+$/, '');
  }

  private async requestJson<T>(path: string, init?: RequestInit): Promise<T> {
    const res = await fetch(`${this.apiBase}${path}`, {
      ...init,
      headers: {
        'Content-Type': 'application/json',
        ...(init?.headers ?? {}),
      },
    });
    if (!res.ok) {
      let detail = `${res.status} ${res.statusText}`;
      try {
        const body = (await res.json()) as { error?: string };
        if (body.error) {
          detail = body.error;
        }
      } catch {
        // ignore JSON parse failure on error body
      }
      throw new Error(detail);
    }
    return (await res.json()) as T;
  }

  fetchHealth(): Promise<HealthResponse> {
    return this.requestJson<HealthResponse>('/api/v1/health');
  }

  fetchScenarios(): Promise<ScenarioDefinition[]> {
    return this.requestJson<ScenarioDefinition[]>('/api/v1/scenarios');
  }

  fetchRuns(): Promise<RunListItem[]> {
    return this.requestJson<RunListItem[]>('/api/v1/runs');
  }

  startRun(req: StartRunRequest): Promise<StartRunResponse> {
    return this.requestJson<StartRunResponse>('/api/v1/runs', {
      method: 'POST',
      body: JSON.stringify(req),
    });
  }

  stopRun(runId: string): Promise<StopRunResponse> {
    return this.requestJson<StopRunResponse>(`/api/v1/runs/${encodeURIComponent(runId)}/stop`, {
      method: 'POST',
      body: '{}',
    });
  }

  patchImpairment(runId: string, cfg: RuntimeImpairmentConfig): Promise<RuntimeImpairmentConfig> {
    return this.requestJson<RuntimeImpairmentConfig>(
      `/api/v1/runs/${encodeURIComponent(runId)}/impairment`,
      {
        method: 'PATCH',
        body: JSON.stringify(cfg),
      },
    );
  }

  async fetchArtifacts(runId: string): Promise<{ run_id: string; output_dir: string; artifacts: ArtifactItem[] }> {
    return this.requestJson(`/api/v1/runs/${encodeURIComponent(runId)}/artifacts`);
  }

  compareRuns(baselineId: string, candidateId: string): Promise<MetricsDiffResult> {
    const q = new URLSearchParams({ baseline: baselineId, candidate: candidateId });
    return this.requestJson<MetricsDiffResult>(`/api/v1/compare?${q.toString()}`);
  }

  artifactDownloadUrl(downloadUrl: string): string {
    if (/^https?:\/\//.test(downloadUrl)) {
      return downloadUrl;
    }
    return `${this.apiBase}${downloadUrl}`;
  }
}
