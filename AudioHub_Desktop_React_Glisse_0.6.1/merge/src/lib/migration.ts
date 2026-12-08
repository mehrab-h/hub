import type { DesktopSettings, LayoutElement } from "../app/types";
import { normalizeLayout, normalizeProfiles } from "./design";
import { sanitizeDesktopSettings } from "./settings";

export interface LegacyCustomWidget {
  id: string;
  name: string;
  target: "desktop" | "device" | "universal";
  components: Array<{ type: "text" | "shape" | "image" | "visualizer" | "track" | "volume"; text: string; color: string }>;
}
export interface LegacyMigration {
  desktopSettings: DesktopSettings;
  profiles: Record<string, LayoutElement[]>;
  activeProfile: string;
  customWidgets: LegacyCustomWidget[];
  widgetBoard: Array<{ type: string; name: string }>;
  lastPage: string;
}
const allowedTypes = new Set(["text", "shape", "image", "visualizer", "track", "volume"]);
const allowedTargets = new Set(["desktop", "device", "universal"]);
function parseJson(value: unknown): unknown {
  if (typeof value !== "string") return value;
  try { return JSON.parse(value); } catch { return null; }
}

export function readLegacyQtExport(input: unknown): LegacyMigration {
  const source = input && typeof input === "object" ? input as Record<string, unknown> : {};
  const settings = sanitizeDesktopSettings(source.desktopSettings);
  const rawProfiles = parseJson(source.designerProfiles);
  const parsedProfiles: Record<string, LayoutElement[]> = {};
  if (rawProfiles && typeof rawProfiles === "object" && !Array.isArray(rawProfiles)) {
    for (const [name, rawLayout] of Object.entries(rawProfiles as Record<string, unknown>)) {
      const layout = parseJson(rawLayout);
      if (Array.isArray(layout)) parsedProfiles[name] = normalizeLayout(layout);
    }
  }
  const profiles = normalizeProfiles(parsedProfiles);
  const activeProfile = typeof source.activeProfile === "string" && profiles[source.activeProfile] ? source.activeProfile : Object.keys(profiles)[0];

  const rawCustomWidgets = parseJson(source.customWidgets);
  const customWidgets: LegacyCustomWidget[] = [];
  if (Array.isArray(rawCustomWidgets)) {
    for (const item of rawCustomWidgets.slice(0, 100)) {
      if (!item || typeof item !== "object") continue;
      const row = item as Record<string, unknown>;
      const name = typeof row.name === "string" ? row.name.trim().slice(0, 48) : "Custom Widget";
      const target = allowedTargets.has(String(row.target)) ? row.target as LegacyCustomWidget["target"] : "desktop";
      const components = Array.isArray(row.components) ? row.components.slice(0, 24).flatMap((component) => {
        if (!component || typeof component !== "object") return [];
        const comp = component as Record<string, unknown>;
        const type = String(comp.type) as LegacyCustomWidget["components"][number]["type"];
        if (!allowedTypes.has(type)) return [];
        const color = typeof comp.color === "string" && /^#(?:[\da-f]{3}|[\da-f]{6}|[\da-f]{8})$/i.test(comp.color) ? comp.color : "#2c8eac";
        return [{ type, text: typeof comp.text === "string" ? comp.text.slice(0, 64) : "", color }];
      }) : [];
      if (name && components.length) customWidgets.push({ id: `qt-${customWidgets.length}-${name}`, name, target, components });
    }
  }

  const rawBoard = parseJson(source.widgetBoard);
  const widgetBoard = Array.isArray(rawBoard) ? rawBoard.slice(0, 24).flatMap((item) => {
    if (!item || typeof item !== "object") return [];
    const row = item as Record<string, unknown>;
    if (typeof row.type !== "string") return [];
    return [{ type: row.type.slice(0, 32), name: typeof row.name === "string" ? row.name.slice(0, 48) : "" }];
  }) : [];
  return {
    desktopSettings: settings,
    profiles,
    activeProfile,
    customWidgets,
    widgetBoard,
    lastPage: typeof source.lastPage === "string" ? source.lastPage : "player",
  };
}
