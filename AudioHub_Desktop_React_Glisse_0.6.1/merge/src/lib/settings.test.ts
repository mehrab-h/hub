import { describe, expect, it } from "vitest";
import { defaultDesktopSettings } from "../app/types";
import { sanitizeDesktopSettings } from "./settings";

describe("desktop preferences sanitization", () => {
  it("clamps numeric settings and restores invalid choices", () => {
    const result = sanitizeDesktopSettings({ language: "xx", blur: 999, transition_ms: 10, glass_depth: -40 });
    expect(result.language).toBe(defaultDesktopSettings.language);
    expect(result.blur).toBe(100);
    expect(result.transition_ms).toBe(100);
    expect(result.glass_depth).toBe(5);
  });

  it("keeps valid Glisse theme colors and replaces invalid ones", () => {
    const result = sanitizeDesktopSettings({
      glass_tint_color: "#112233",
      glass_accent_color: "not-a-color",
      glass_switch_on_color: "#00FF00",
      glass_switch_off_color: "invalid",
    });
    expect(result.glass_tint_color).toBe("#112233");
    expect(result.glass_accent_color).toBe(defaultDesktopSettings.glass_accent_color);
    expect(result.glass_switch_on_color).toBe("#00FF00");
    expect(result.glass_switch_off_color).toBe(defaultDesktopSettings.glass_switch_off_color);
  });

  it("migrates the duplicate simulated visualizer mode to the preview mode", () => {
    const result = sanitizeDesktopSettings({ visualizer_source: "simulated" });
    expect(result.visualizer_source).toBe("auto");
  });

  it("normalizes persisted boolean values", () => {
    const result = sanitizeDesktopSettings({ animations: "false", performance_mode: "yes" });
    expect(result.animations).toBe(false);
    expect(result.performance_mode).toBe(true);
  });
});
