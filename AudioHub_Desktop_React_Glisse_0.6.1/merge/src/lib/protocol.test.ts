import { describe, expect, it } from "vitest";
import { commandGet, commandPing, commandPlayback, commandSeek, commandRgb, commandSet, parseAhpcLine } from "./protocol";

describe("AHPC v1 command frames", () => {
  it("keeps the existing newline-delimited command grammar", () => {
    expect(commandGet()).toBe("AHPC/1|GET\n");
    expect(commandPing()).toBe("AHPC/1|PING\n");
    expect(commandPlayback("next")).toBe("AHPC/1|CMD|next\n");
    expect(commandSeek(1, true)).toBe("AHPC/1|SEEK|1|1\n");
    expect(commandSeek(-1, false)).toBe("AHPC/1|SEEK|-1|0\n");
    expect(commandSet("volume", 92)).toBe("AHPC/1|SET|volume|92\n");
    expect(commandSet("theme", "dark")).toBe("AHPC/1|SET|theme|dark\n");
    expect(commandSet("theme", "light")).toBe("AHPC/1|SET|theme|light\n");
  });

  it("validates all RGB ranges before building a command", () => {
    expect(commandRgb(true, 5, 35, 5, 198, 5)).toBe("AHPC/1|RGB|1|5|35|5|198|5\n");
    expect(() => commandRgb(true, 6, 35, 5, 198, 5)).toThrow(RangeError);
    expect(() => commandRgb(false, 0, 101, 5, 198, 5)).toThrow(RangeError);
  });

  it("parses STATE telemetry and UTF-8 hex metadata", () => {
    const parsed = parseAhpcLine("AHPC/1|STATE|uptime=100|a2dp=1|avrc=1|play=1|vol=88|pos=1234|dur=45000|source=1|title_hex=6E69676874|artist_hex=4D3833|album_hex=647265616D73");
    expect(parsed?.kind).toBe("STATE");
    if (parsed?.kind !== "STATE") throw new Error("Expected STATE frame");
    expect(parsed.data.title).toBe("night");
    expect(parsed.data.artist).toBe("M83");
    expect(parsed.data.album).toBe("dreams");
    expect(parsed.data.volume).toBe(88);
    expect(parsed.data.a2dp).toBe(true);
  });

  it("ignores non-protocol firmware log lines", () => {
    expect(parseAhpcLine("[Display] ST7789 READY")).toBeNull();
  });
});
