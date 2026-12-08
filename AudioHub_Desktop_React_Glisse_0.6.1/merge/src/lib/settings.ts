import { defaultDesktopSettings, type DesktopSettings } from "../app/types";

const choices: Partial<Record<keyof DesktopSettings, readonly string[]>> = {
  language: ["fa", "en"], sidebar_mode: ["expanded", "compact", "auto"],
  player_layout: ["center", "split", "floating"], backdrop_mode: ["album", "signature", "hybrid"],
  transition_style: ["fade", "slide", "scale"], visualizer_source: ["auto", "simulated", "loopback"],
  glass_variant: ["regular", "clear"], glass_corner_shape: ["round", "squircle"], glass_press_stretch: ["normal", "none"],
};
const ranges: Partial<Record<keyof DesktopSettings, [number, number]>> = {
  blur: [0, 100], darkness: [0, 100], saturation: [0, 100], glow: [0, 100], transition_ms: [100, 1200],
  glass_transparency: [0, 100], edge_highlight: [0, 100], refraction_strength: [0, 100], glass_dispersion: [0, 100],
  glass_depth: [5, 50], glass_zoom: [80, 140], glass_rim_shine: [0, 150], glass_blur: [0, 100],
};

export function sanitizeDesktopSettings(input: unknown): DesktopSettings {
  const source = input && typeof input === "object" ? input as Record<string, unknown> : {};
  const result = { ...defaultDesktopSettings } as DesktopSettings;
  for (const key of Object.keys(defaultDesktopSettings) as Array<keyof DesktopSettings>) {
    const value = source[key];
    const defaultValue = defaultDesktopSettings[key];
    if (key === "visualizer_source" && value === "simulated") {
      // The former "auto" and "simulated" modes both rendered the same preview.
      // Consolidate them so the UI exposes one truthful, working preview mode.
      (result as unknown as Record<string, unknown>)[key] = "auto";
    } else if (choices[key]) {
      (result as unknown as Record<string, unknown>)[key] = choices[key]!.includes(String(value)) ? value : defaultValue;
    } else if (ranges[key]) {
      const [min, max] = ranges[key]!;
      const number = Number(value);
      (result as unknown as Record<string, unknown>)[key] = Number.isFinite(number) ? Math.min(max, Math.max(min, Math.round(number))) : defaultValue;
    } else if (key === "glass_tint_color" || key === "glass_accent_color" || key === "glass_switch_on_color" || key === "glass_switch_off_color") {
      const color = typeof value === "string" && /^#[0-9a-f]{6}$/i.test(value) ? value.toUpperCase() : defaultValue;
      (result as unknown as Record<string, unknown>)[key] = color;
    } else if (typeof defaultValue === "boolean") {
      (result as unknown as Record<string, unknown>)[key] = typeof value === "boolean" ? value : typeof value === "number" ? value !== 0 : typeof value === "string" ? ["true", "1", "yes", "on"].includes(value.toLowerCase()) : defaultValue;
    } else {
      (result as unknown as Record<string, unknown>)[key] = typeof value === "string" ? value.slice(0, 256) : defaultValue;
    }
  }
  return result;
}
