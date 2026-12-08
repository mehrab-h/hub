import { describe, expect, it } from "vitest";
import { initialLayout } from "../app/types";
import { readLegacyQtExport } from "./migration";

describe("legacy Qt preference migration", () => {
  it("imports settings, Designer profiles and custom widgets", () => {
    const result = readLegacyQtExport({
      desktopSettings: { language: "en", blur: 45 },
      designerProfiles: JSON.stringify({ Default: JSON.stringify(initialLayout), Stage: JSON.stringify(initialLayout.slice(0, 1)) }),
      activeProfile: "Stage",
      customWidgets: JSON.stringify([{ name: "My badge", target: "universal", components: [{ type: "text", text: "Hi", color: "#ffffff" }] }]),
      widgetBoard: JSON.stringify([{ type: "clock", name: "" }, { type: "custom", name: "My badge" }]),
    });
    expect(result.desktopSettings.language).toBe("en");
    expect(result.desktopSettings.blur).toBe(45);
    expect(result.activeProfile).toBe("Stage");
    expect(result.profiles.Stage).toHaveLength(1);
    expect(result.customWidgets[0].name).toBe("My badge");
    expect(result.widgetBoard).toHaveLength(2);
  });

  it("recovers with default state from malformed exports", () => {
    const result = readLegacyQtExport({ designerProfiles: "bad json", customWidgets: "bad json" });
    expect(result.profiles.Default).toHaveLength(initialLayout.length);
    expect(result.customWidgets).toHaveLength(0);
  });
});
