import { initialLayout, type LayoutElement } from "../app/types";

export const DEVICE_WIDTH = 320;
export const DEVICE_HEIGHT = 240;
export const MAX_LAYOUT_ELEMENTS = 48;
const kinds = ["cover", "title", "artist", "progress", "clock", "volume", "visualizer", "status", "rgb", "custom", "shape"] as const;
const isRecord = (value: unknown): value is Record<string, unknown> => Boolean(value && typeof value === "object" && !Array.isArray(value));
const numberOr = (value: unknown, fallback: number) => Number.isFinite(Number(value)) ? Number(value) : fallback;
const validColor = (value: unknown, fallback: string) => typeof value === "string" && /^#(?:[\da-f]{3}|[\da-f]{6}|[\da-f]{8})$/i.test(value) ? value : fallback;

export function normalizeLayoutElement(raw: unknown, index = 0): LayoutElement | null {
  if (!isRecord(raw)) return null;
  const kind = kinds.includes(raw.kind as typeof kinds[number]) ? raw.kind as LayoutElement["kind"] : "custom";
  const width = Math.min(DEVICE_WIDTH, Math.max(12, numberOr(raw.width, 80)));
  const height = Math.min(DEVICE_HEIGHT, Math.max(8, numberOr(raw.height, 24)));
  const align = raw.align === "left" || raw.align === "right" ? raw.align : "center";
  return {
    id: typeof raw.id === "string" && raw.id.length <= 96 ? raw.id : `layout-${index}`,
    kind,
    title: typeof raw.title === "string" ? raw.title.slice(0, 48) : "Widget",
    x: Math.max(0, Math.min(DEVICE_WIDTH - width, numberOr(raw.x, 0))),
    y: Math.max(0, Math.min(DEVICE_HEIGHT - height, numberOr(raw.y, 0))),
    width, height,
    color: validColor(raw.color, "#2c8eac"),
    visible: typeof raw.visible === "boolean" ? raw.visible : true,
    z: Math.max(-1000, Math.min(1000, numberOr(raw.z, index))),
    opacity: Math.max(0, Math.min(100, numberOr(raw.opacity, 100))),
    font_size: Math.max(5, Math.min(48, numberOr(raw.font_size, 9))),
    rotation: Math.max(-180, Math.min(180, numberOr(raw.rotation, 0))),
    border_radius: Math.max(0, Math.min(40, numberOr(raw.border_radius, 5))),
    text_color: validColor(raw.text_color, "#f0fbff"),
    align,
    text: typeof raw.text === "string" ? raw.text.slice(0, 64) : "",
  };
}

export function normalizeLayout(input: unknown): LayoutElement[] {
  if (!Array.isArray(input)) return initialLayout.map((item) => ({ ...item }));
  return input.slice(0, MAX_LAYOUT_ELEMENTS).map((value, index) => normalizeLayoutElement(value, index)).filter((item): item is LayoutElement => item !== null);
}

export function serializeLayout(input: unknown): string {
  return JSON.stringify(normalizeLayout(input));
}

export function parseLayout(input: string | null | undefined): LayoutElement[] {
  if (!input) return initialLayout.map((item) => ({ ...item }));
  try { return normalizeLayout(JSON.parse(input)); }
  catch { return initialLayout.map((item) => ({ ...item })); }
}

export function normalizeProfiles(input: unknown): Record<string, LayoutElement[]> {
  const result: Record<string, LayoutElement[]> = {};
  if (isRecord(input)) {
    for (const [name, rawLayout] of Object.entries(input)) {
      if (name.trim() && Array.isArray(rawLayout)) result[name.trim().slice(0, 40)] = normalizeLayout(rawLayout);
    }
  }
  if (!Object.keys(result).length) result.Default = initialLayout.map((item) => ({ ...item }));
  return result;
}
