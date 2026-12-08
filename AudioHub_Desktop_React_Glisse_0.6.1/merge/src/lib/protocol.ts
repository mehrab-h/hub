export const AHPC_PREFIX = "AHPC/1" as const;

export type PlaybackState = 0 | 1 | 2 | 255;
export type SeekDirection = -1 | 1;
export type PlaybackCommand = "play" | "pause" | "toggle" | "stop" | "next" | "previous" | "seek_forward" | "seek_backward";
export type DeviceSettingName = "volume" | "backlight" | "theme" | "english_font" | "persian_font" | "english_size" | "menu_size";

export interface DeviceState {
  connected: boolean;
  firmware: string;
  uptime_ms: number;
  a2dp: boolean;
  avrc: boolean;
  playback: PlaybackState;
  volume: number;
  position_ms: number;
  duration_ms: number;
  source: number;
  backlight: number;
  theme: number;
  english_font: number;
  persian_font: number;
  english_size: number;
  menu_size: number;
  rgb_on: boolean;
  rgb_effect: number;
  rgb_brightness: number;
  rgb_speed: number;
  rgb_hue: number;
  rgb_sensitivity: number;
  rgb_hw: boolean;
  rgb_leds: number;
  title: string;
  artist: string;
  album: string;
  extra: Record<string, string>;
}

export const initialDeviceState: DeviceState = {
  connected: false, firmware: "Unknown", uptime_ms: 0, a2dp: false, avrc: false,
  playback: 255, volume: -1, position_ms: 0, duration_ms: 0, source: 0,
  backlight: 200, theme: 1, english_font: 0, persian_font: 0, english_size: 0, menu_size: 0,
  rgb_on: false, rgb_effect: 0, rgb_brightness: 35, rgb_speed: 5, rgb_hue: 198,
  rgb_sensitivity: 5, rgb_hw: false, rgb_leds: 0, title: "", artist: "", album: "", extra: {},
};

export function commandGet(): string { return `${AHPC_PREFIX}|GET\n`; }
export function commandPing(): string { return `${AHPC_PREFIX}|PING\n`; }

export function commandPlayback(action: PlaybackCommand): string {
  return `${AHPC_PREFIX}|CMD|${action}\n`;
}

export function commandSeek(direction: SeekDirection, pressed: boolean): string {
  if (direction !== -1 && direction !== 1) throw new RangeError("Seek direction must be -1 or 1");
  return `${AHPC_PREFIX}|SEEK|${direction}|${Number(pressed)}\n`;
}

export function commandSet(name: DeviceSettingName, value: string | number): string {
  if (typeof value === "string" && /[|\r\n]/.test(value)) throw new Error("Invalid AHPC setting value");
  const normalized = name === "theme" ? String(value).toLowerCase() : String(value);
  return `${AHPC_PREFIX}|SET|${name}|${normalized}\n`;
}

export function commandRgb(enabled: boolean, effect: number, brightness: number, speed: number, hue: number, sensitivity: number): string {
  const values = [Number(enabled), effect, brightness, speed, hue, sensitivity];
  const ranges: Array<[number, number]> = [[0, 1], [0, 5], [0, 100], [1, 10], [0, 359], [1, 10]];
  values.forEach((value, index) => {
    const [min, max] = ranges[index];
    if (!Number.isInteger(value) || value < min || value > max) throw new RangeError(`RGB value ${value} outside ${min}..${max}`);
  });
  return `${AHPC_PREFIX}|RGB|${values.join("|")}\n`;
}

function decodeHex(value: string | undefined): string {
  if (!value) return "";
  try {
    const pairs = value.match(/[\da-f]{2}/gi) ?? [];
    const bytes = new Uint8Array(pairs.map((pair) => Number.parseInt(pair, 16)));
    return new TextDecoder("utf-8", { fatal: false }).decode(bytes);
  } catch { return ""; }
}

export type ParsedAhpc =
  | { kind: "HELLO" | "PONG"; data: { firmware: string; protocol?: string } }
  | { kind: "ACK" | "NACK"; data: { operation: string; detail: string } }
  | { kind: "STATE"; data: Partial<DeviceState> }
  | { kind: string; data: Record<string, unknown> };

export function parseAhpcLine(line: string): ParsedAhpc | null {
  const raw = line.trim();
  if (!raw.startsWith(`${AHPC_PREFIX}|`)) return null;
  const parts = raw.split("|");
  const kind = (parts[1] ?? "").toUpperCase();
  if (kind === "HELLO") return { kind, data: { firmware: parts[2] || "Unknown", protocol: parts[3] || "1" } };
  if (kind === "PONG") return { kind, data: { firmware: parts[2] || "Unknown" } };
  if (kind === "ACK" || kind === "NACK") return { kind, data: { operation: parts[2] || "", detail: parts[3] || "" } };
  if (kind !== "STATE") return { kind, data: { raw } };

  const fields: Record<string, string> = {};
  for (const item of parts.slice(2)) {
    const separator = item.indexOf("=");
    if (separator > 0) fields[item.slice(0, separator)] = item.slice(separator + 1);
  }
  const integer = (key: string, fallback = 0): number => {
    const parsed = Number.parseInt(fields[key] ?? String(fallback), 10);
    return Number.isFinite(parsed) ? parsed : fallback;
  };
  const state: Partial<DeviceState> = {
    uptime_ms: integer("uptime"), a2dp: Boolean(integer("a2dp")), avrc: Boolean(integer("avrc")),
    playback: integer("play", 255) as PlaybackState, volume: integer("vol", -1),
    position_ms: integer("pos"), duration_ms: integer("dur"), source: integer("source"),
    backlight: integer("backlight", 200), theme: integer("theme", 1), english_font: integer("english_font"),
    persian_font: integer("persian_font"), english_size: integer("english_size"), menu_size: integer("menu_size"),
    rgb_on: Boolean(integer("rgb_on")), rgb_effect: integer("rgb_effect"), rgb_brightness: integer("rgb_brightness", 35),
    rgb_speed: integer("rgb_speed", 5), rgb_hue: integer("rgb_hue", 198), rgb_sensitivity: integer("rgb_sensitivity", 5),
    rgb_hw: Boolean(integer("rgb_hw")), rgb_leds: integer("rgb_leds"),
    title: decodeHex(fields.title_hex), artist: decodeHex(fields.artist_hex), album: decodeHex(fields.album_hex), extra: fields,
  };
  return { kind, data: state };
}

export function formatTime(ms: number): string {
  const total = Math.max(0, Math.floor(ms / 1000));
  return `${Math.floor(total / 60)}:${String(total % 60).padStart(2, "0")}`;
}
