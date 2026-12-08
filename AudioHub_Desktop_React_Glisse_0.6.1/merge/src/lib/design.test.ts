import { describe, expect, it } from "vitest";
import { initialLayout } from "../app/types";
import { normalizeLayout, normalizeLayoutElement, normalizeProfiles, parseLayout, serializeLayout } from "./design";

describe("device layout model", () => {
  it("clamps the element to the 320×240 device canvas", () => {
    const element = normalizeLayoutElement({ kind: "title", x: 900, y: -8, width: 110, height: 24, opacity: 120, font_size: 80 });
    expect(element).not.toBeNull();
    expect(element?.x).toBe(210);
    expect(element?.y).toBe(0);
    expect(element?.opacity).toBe(100);
    expect(element?.font_size).toBe(48);
  });

  it("limits layouts to 48 valid elements", () => {
    const many = Array.from({ length: 60 }, (_, index) => ({ kind: "shape", title: `Box ${index}`, x: 0, y: 0, width: 20, height: 20 }));
    expect(normalizeLayout(many)).toHaveLength(48);
  });

  it("round-trips layout JSON and recovers safely from malformed data", () => {
    const serialized = serializeLayout(initialLayout);
    expect(parseLayout(serialized)).toHaveLength(initialLayout.length);
    expect(parseLayout("not-json")).toHaveLength(initialLayout.length);
  });

  it("always provides a Default profile", () => {
    expect(normalizeProfiles(null).Default).toHaveLength(initialLayout.length);
    expect(normalizeProfiles({ Custom: [{ kind: "clock", x: 0, y: 0, width: 20, height: 20 }] }).Custom).toHaveLength(1);
  });
});
