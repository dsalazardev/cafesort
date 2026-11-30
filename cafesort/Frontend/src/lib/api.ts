export type ClassName = "maduro" | "pinton" | "verde" | "negro";
export type ResultName = "maduro" | "rechazo" | "paso";
export type GateName = "mg90s" | "sg90" | "none";

export interface LatencyMs {
  decode: number;
  infer: number;
  post: number;
  total: number;
}

export interface EventItem {
  schema_version: number;
  event_id: string;
  boot_id: string;
  seq: number;
  frame_id: number;
  ts_ms: number;
  ts_mono_ns: number;
  class_id: number;
  class_name: ClassName;
  score: number;
  bbox: number[];
  weight_g: number | null;
  latency_ms: LatencyMs;
  decision_ms: number;
  result: ResultName;
  gate: GateName;
  belt_state: string;
  fault: string | null;
  firmware: string;
  config_hash: string;
  synthetic: boolean;
  received_at: number;
  frame_path: string | null;
}

export interface EventsResponse {
  items: EventItem[];
  total: number;
  limit: number;
  offset: number;
}

export interface Stats {
  window: "1h" | "24h" | "all";
  total: number;
  synthetic: number;
  by_class: Record<ClassName, number>;
  by_result: Record<ResultName, number>;
  faults: Record<string, number>;
  throughput_per_hour: number;
  latest_received_at: number | null;
  latest_ts_ms: number | null;
}

export interface Telemetry {
  schema_version: number;
  boot_id: string;
  ts_ms: number;
  uptime_s: number;
  firmware: string;
  rss_kb: number;
  temp_c: number | null;
  humidity: number | null;
  queue_depth: number;
  counters: Record<string, number>;
  state: string;
  last_error: string | null;
  synthetic: boolean;
  received_at: number;
}

export interface Health {
  status: string;
  db: string;
  version: string;
  last_event_age_s: number | null;
  last_telemetry_age_s: number | null;
}

export const API_BASE = (import.meta.env.PUBLIC_API_BASE_URL ?? "").replace(/\/$/, "");

export async function fetchJson<T>(path: string, timeoutMs = 5000): Promise<T> {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const response = await fetch(`${API_BASE}${path}`, {
      signal: controller.signal,
      headers: { Accept: "application/json" },
    });
    if (!response.ok) {
      throw new Error(`HTTP ${response.status}`);
    }
    return (await response.json()) as T;
  } finally {
    clearTimeout(timer);
  }
}

export function showBanner(message: string): void {
  const banner = document.getElementById("global-banner");
  const detail = document.getElementById("global-banner-detail");
  if (banner) {
    banner.classList.remove("hidden");
  }
  if (detail) {
    detail.textContent = message;
  }
}

export function hideBanner(): void {
  document.getElementById("global-banner")?.classList.add("hidden");
}

export function setText(id: string, value: string): void {
  const element = document.getElementById(id);
  if (element) {
    element.textContent = value;
  }
}

export function formatTimestamp(ms: number | null): string {
  if (ms === null || !Number.isFinite(ms)) {
    return "—";
  }
  return new Date(ms).toLocaleString("es-CO", {
    dateStyle: "short",
    timeStyle: "medium",
  });
}

export function formatAgeSeconds(seconds: number | null): string {
  if (seconds === null || !Number.isFinite(seconds)) {
    return "—";
  }
  if (seconds < 60) {
    return `hace ${Math.max(0, Math.round(seconds))} s`;
  }
  if (seconds < 3600) {
    return `hace ${Math.round(seconds / 60)} min`;
  }
  return `hace ${(seconds / 3600).toFixed(1)} h`;
}

export function formatDuration(seconds: number): string {
  const total = Math.max(0, Math.floor(seconds));
  const hours = Math.floor(total / 3600);
  const minutes = Math.floor((total % 3600) / 60);
  const secs = total % 60;
  if (hours > 0) {
    return `${hours} h ${minutes} min`;
  }
  if (minutes > 0) {
    return `${minutes} min ${secs} s`;
  }
  return `${secs} s`;
}

export function formatPercent(value: number): string {
  return `${(value * 100).toFixed(1)}%`;
}

export function formatWeight(value: number | null): string {
  return value === null ? "—" : `${value.toFixed(2)} g`;
}

export function formatLatency(value: number): string {
  return `${value.toFixed(1)} ms`;
}

export function formatRss(kb: number): string {
  return `${(kb / 1024).toFixed(1)} MB`;
}

export function classLabel(name: ClassName): string {
  const labels: Record<ClassName, string> = {
    maduro: "Maduro",
    pinton: "Pintón",
    verde: "Verde",
    negro: "Negro",
  };
  return labels[name];
}

export function resultLabel(name: ResultName): string {
  const labels: Record<ResultName, string> = {
    maduro: "Maduro",
    rechazo: "Rechazo",
    paso: "Paso",
  };
  return labels[name];
}

export function gateLabel(name: GateName): string {
  const labels: Record<GateName, string> = {
    mg90s: "MG90S",
    sg90: "SG90",
    none: "—",
  };
  return labels[name];
}

export function csvEscape(value: unknown): string {
  const text = value === null || value === undefined ? "" : String(value);
  if (/[",\n\r]/.test(text)) {
    return `"${text.replaceAll('"', '""')}"`;
  }
  return text;
}

export function downloadCsv(filename: string, rows: string[][]): void {
  const csv = rows.map((row) => row.map(csvEscape).join(",")).join("\r\n");
  const blob = new Blob([csv], { type: "text/csv;charset=utf-8" });
  const url = URL.createObjectURL(blob);
  const link = document.createElement("a");
  link.href = url;
  link.download = filename;
  document.body.appendChild(link);
  link.click();
  link.remove();
  URL.revokeObjectURL(url);
}
