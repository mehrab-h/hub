import { createContext, useCallback, useContext, useEffect, useMemo, useRef, useState, type PropsWithChildren } from "react";
import { invoke } from "@tauri-apps/api/core";
import {
  commandPlayback, commandRgb, commandSeek, commandSet, initialDeviceState,
  type DeviceState, type DeviceSettingName, type PlaybackCommand, type SeekDirection,
} from "../lib/protocol";
import { defaultDesktopSettings, initialLayout, type DesktopSettings, type LayoutElement, type PageKey } from "./types";
import { sanitizeDesktopSettings } from "../lib/settings";
import { normalizeLayout, normalizeProfiles } from "../lib/design";
import { readLegacyQtExport } from "../lib/migration";
import { translator, type Translate } from "../lib/i18n";

interface LogEntry { time: string; direction: "TX" | "RX" | "SYS" | "ERR"; text: string; }
type ConnectionMode = "offline" | "demo" | "serial";
interface SerialEvent {
  type?: string;
  connected?: boolean;
  detail?: string;
  line?: string;
  direction?: "TX" | "RX";
  message?: string;
  state?: Partial<DeviceState>;
  kind?: string;
  data?: Record<string, unknown>;
  error?: string;
}
interface AppContextValue {
  page: PageKey; setPage: (page: PageKey) => void;
  settings: DesktopSettings; updateSetting: <K extends keyof DesktopSettings>(key: K, value: DesktopSettings[K]) => void;
  device: DeviceState; connected: boolean; connectionMode: ConnectionMode; connectionDetail: string;
  ports: string[]; selectedPort: string; setSelectedPort: (port: string) => void;
  scanPorts: () => Promise<void>; connectSerial: (port?: string) => Promise<void>; disconnect: () => Promise<void>; startDemo: () => void;
  sendLine: (line: string) => Promise<void>; sendPlayback: (action: PlaybackCommand) => Promise<void>; sendSeekHold: (direction: SeekDirection, pressed: boolean) => Promise<void>;
  sendSetting: (name: DeviceSettingName, value: string | number) => Promise<void>;
  sendRgb: (enabled: boolean, effect: number, brightness: number, speed: number, hue: number, sensitivity: number) => Promise<void>;
  logs: LogEntry[]; clearLogs: () => void; lastProtocolMessage: string;
  layout: LayoutElement[]; setLayout: (layout: LayoutElement[]) => void;
  layoutProfiles: Record<string, LayoutElement[]>; saveProfile: (name: string, layout?: LayoutElement[]) => void; loadProfile: (name: string) => void; deleteProfile: (name: string) => void;
  artworkUrl: string; artworkStatus: "idle" | "searching" | "found" | "missing"; setArtworkUrl: (url: string) => void; setArtworkStatus: (status: "idle" | "searching" | "found" | "missing") => void;
  resetSettings: () => void; importLegacy: (payload: unknown) => void;
}

const Context = createContext<AppContextValue | null>(null);
/**
 * The part of the app state that does NOT change when the device reports telemetry. The demo link and a real
 * ESP32 update `device` several times a second; pages that host menus, dialogs or drag gestures (Designer,
 * Desktop Settings) read this smaller context so they are not re-rendered under the user's pointer.
 */
type CoreValue = Pick<AppContextValue, "page" | "setPage" | "settings" | "updateSetting" | "layout" | "setLayout" | "layoutProfiles" | "saveProfile" | "loadProfile" | "deleteProfile" | "resetSettings" | "importLegacy">;
const CoreContext = createContext<CoreValue | null>(null);
const STORAGE_SETTINGS = "audiohub.desktop.settings.v1";
const STORAGE_LAYOUT = "audiohub.device.layout.v1";
const STORAGE_PROFILES = "audiohub.device.profiles.v1";
const sampleTracks = [
  { title: "Midnight City", artist: "M83", album: "Hurry Up, We're Dreaming", duration_ms: 243_000 },
  { title: "Instant Crush", artist: "Daft Punk", album: "Random Access Memories", duration_ms: 337_000 },
  { title: "شب‌های روشن", artist: "همایون شجریان", album: "آلبوم نمونه", duration_ms: 214_000 },
  { title: "Nightcall", artist: "Kavinsky", album: "OutRun", duration_ms: 258_000 },
];

function loadSettings(): DesktopSettings {
  try { return sanitizeDesktopSettings(JSON.parse(localStorage.getItem(STORAGE_SETTINGS) || "{}")); }
  catch { return defaultDesktopSettings; }
}
function demoInitial(): DeviceState {
  return { ...initialDeviceState, connected: true, firmware: "6.9.11 · Demo", a2dp: true, avrc: true,
    playback: 1, volume: 92, position_ms: 73_000, duration_ms: sampleTracks[0].duration_ms,
    source: 1, title: sampleTracks[0].title, artist: sampleTracks[0].artist, album: sampleTracks[0].album };
}
function hexUtf8(value: string): string {
  return Array.from(new TextEncoder().encode(value), (byte) => byte.toString(16).padStart(2, "0")).join("").toUpperCase();
}

export function AppProvider({ children }: PropsWithChildren) {
  const [page, setPage] = useState<PageKey>("home");
  const [settings, setSettings] = useState<DesktopSettings>(loadSettings);
  const [device, setDevice] = useState<DeviceState>(initialDeviceState);
  const [connected, setConnected] = useState(false);
  const [connectionMode, setConnectionMode] = useState<ConnectionMode>("offline");
  // stored as [en, fa?] so the text follows the UI language even after a language switch
  const [detailPair, setDetailPair] = useState<[string, string?]>(["Disconnected", "قطع شده"]);
  const setConnectionDetail = useCallback((en: string, fa?: string) => setDetailPair([en, fa]), []);
  const [ports, setPorts] = useState<string[]>([]);
  const [selectedPort, setSelectedPort] = useState("");
  const [logs, setLogs] = useState<LogEntry[]>([]);
  const [protocolPair, setProtocolPair] = useState<[string, string?]>(["No protocol message yet", "هنوز پیام پروتکلی دریافت نشده"]);
  const setLastProtocolMessage = useCallback((en: string) => setProtocolPair([en]), []);
  const langRef = useRef(settings.language);
  langRef.current = settings.language;
  const tt: Translate = useCallback((en, fa) => translator(langRef.current)(en, fa), []);
  const connectionDetail = translator(settings.language)(...detailPair);
  const lastProtocolMessage = translator(settings.language)(...protocolPair);
  const [layout, setLayoutState] = useState<LayoutElement[]>(() => {
    try { const raw = JSON.parse(localStorage.getItem(STORAGE_LAYOUT) || "null"); return normalizeLayout(raw); }
    catch { return initialLayout; }
  });
  const [layoutProfiles, setLayoutProfiles] = useState<Record<string, LayoutElement[]>>(() => {
    try { const raw = JSON.parse(localStorage.getItem(STORAGE_PROFILES) || "null"); return normalizeProfiles(raw); }
    catch { return { Default: initialLayout }; }
  });
  const [artworkUrl, setArtworkUrl] = useState("");
  const [artworkStatus, setArtworkStatus] = useState<AppContextValue["artworkStatus"]>("idle");
  const demoTrackIndex = useRef(0);
  const demoSeekDirection = useRef<SeekDirection | 0>(0);
  const latestDevice = useRef(device);
  const connectionModeRef = useRef(connectionMode);
  latestDevice.current = device;
  connectionModeRef.current = connectionMode;

  const addLog = useCallback((direction: LogEntry["direction"], text: string) => {
    const time = new Date().toLocaleTimeString([], { hour12: false });
    setLogs((current) => [...current.slice(-499), { time, direction, text }]);
  }, []);

  useEffect(() => { try { localStorage.setItem(STORAGE_SETTINGS, JSON.stringify(settings)); } catch { /* storage may be disabled */ } }, [settings]);
  useEffect(() => { try { localStorage.setItem(STORAGE_LAYOUT, JSON.stringify(layout)); } catch { /* storage may be disabled */ } }, [layout]);
  useEffect(() => { try { localStorage.setItem(STORAGE_PROFILES, JSON.stringify(layoutProfiles)); } catch { /* storage may be disabled */ } }, [layoutProfiles]);

  useEffect(() => {
    if (!("__TAURI_INTERNALS__" in window)) return;
    let unlisten: (() => void) | undefined;
    let disposed = false;
    void import("@tauri-apps/api/event").then(async ({ listen }) => {
      const stop = await listen<SerialEvent>("serial-event", (event) => {
        const payload = event.payload;
        if (payload.type === "connection") {
          if (payload.connected === false && connectionModeRef.current === "demo") return;
          setConnected(Boolean(payload.connected));
          if (payload.detail) setConnectionDetail(payload.detail); else if (payload.connected) setConnectionDetail("Connected", "متصل"); else setConnectionDetail("Disconnected", "قطع شده");
          if (!payload.connected) setDevice((s) => ({ ...s, connected: false }));
        } else if (payload.type === "state" && payload.state) {
          setConnected(true);
          setDevice((s) => { const next = { ...s, ...payload.state, connected: true }; return (Object.keys(next) as Array<keyof typeof next>).every((k) => next[k] === s[k]) ? s : next; });
        } else if (payload.type === "traffic") {
          addLog(payload.direction || "RX", payload.line || "");
        } else if (payload.type === "protocol") {
          setLastProtocolMessage(`${payload.kind || "Message"} · ${JSON.stringify(payload.data || {})}`);
          if ((payload.kind === "HELLO" || payload.kind === "PONG") && typeof payload.data?.firmware === "string") {
            setDevice((current) => ({ ...current, firmware: payload.data!.firmware as string }));
          }
        } else if (payload.type === "log") {
          addLog("SYS", payload.message || "");
        } else if (payload.type === "error") {
          addLog("ERR", payload.error || tt("Serial error", "خطای پورت سریال"));
        }
      });
      if (disposed) stop(); else unlisten = stop;
    }).catch((error: unknown) => addLog("ERR", tt(`Tauri event listener: ${String(error)}`, `شنونده رویداد Tauri: ${String(error)}`)));
    return () => { disposed = true; unlisten?.(); };
  }, [addLog, tt, setConnectionDetail, setLastProtocolMessage]);

  useEffect(() => {
    if (connectionMode !== "demo") return;
    const timer = window.setInterval(() => {
      setDevice((state) => {
        let position = state.position_ms + (state.playback === 1 ? 850 : 0);
        if (demoSeekDirection.current) position += demoSeekDirection.current * 5200;
        position = Math.max(0, Math.min(state.duration_ms, position));
        let next = { ...state, uptime_ms: state.uptime_ms + 850 };
        if (state.playback === 1 && position >= state.duration_ms) {
          demoTrackIndex.current = (demoTrackIndex.current + 1) % sampleTracks.length;
          const track = sampleTracks[demoTrackIndex.current];
          next = { ...next, title: track.title, artist: track.artist, album: track.album, duration_ms: track.duration_ms, position_ms: 0 };
        } else next.position_ms = position;
        return next;
      });
    }, 850);
    return () => window.clearInterval(timer);
  }, [connectionMode]);

  const updateSetting = useCallback(<K extends keyof DesktopSettings>(key: K, value: DesktopSettings[K]) => {
    setSettings((current) => ({ ...current, [key]: value }));
  }, []);

  const scanPorts = useCallback(async () => {
    if (!("__TAURI_INTERNALS__" in window)) {
      setPorts([]); addLog("SYS", tt("COM port scanning is available in the Windows desktop build.", "اسکن پورت COM فقط در نسخهٔ دسکتاپ Windows در دسترس است.")); return;
    }
    try {
      const found = await invoke<string[]>("serial_list_ports");
      setPorts(found);
      if (!selectedPort && found.length) setSelectedPort(settings.last_port || found[0]);
      addLog("SYS", tt(`Detected ${found.length} serial port(s).`, `${found.length} پورت سریال شناسایی شد.`));
    } catch (error) { addLog("ERR", tt(`Port scan failed: ${String(error)}`, `اسکن پورت ناموفق بود: ${String(error)}`)); }
  }, [addLog, tt, selectedPort, settings.last_port]);

  const disconnect = useCallback(async () => {
    connectionModeRef.current = "offline";
    if (connectionMode === "serial" && "__TAURI_INTERNALS__" in window) {
      try { await invoke("serial_close"); } catch (error) { addLog("ERR", String(error)); }
    }
    setConnected(false); setDevice((s) => ({ ...s, connected: false }));
    setConnectionMode("offline"); setConnectionDetail("Disconnected", "قطع شده");
    addLog("SYS", tt("Connection closed.", "اتصال بسته شد."));
  }, [addLog, tt, setConnectionDetail, connectionMode]);

  const connectSerial = useCallback(async (port = selectedPort) => {
    if (!port) { addLog("ERR", tt("Select a COM port first.", "ابتدا یک پورت COM انتخاب کن.")); return; }
    if (!("__TAURI_INTERNALS__" in window)) { addLog("ERR", tt("USB serial requires the Windows desktop app. Use Demo mode in the browser preview.", "اتصال سریال USB به برنامهٔ دسکتاپ Windows نیاز دارد. در پیش‌نمایش مرورگر از حالت Demo استفاده کن.")); return; }
    await disconnect();
    connectionModeRef.current = "serial";
    try {
      await invoke("serial_open", { portName: port });
      setSelectedPort(port); updateSetting("last_port", port);
      setConnectionMode("serial"); setConnectionDetail(`Opening ${port} · awaiting AHPC/1 handshake`, `در حال باز کردن ${port} · منتظر handshake پروتکل AHPC/1`);
      addLog("SYS", tt(`Opening ${port} at 115200 baud.`, `در حال باز کردن ${port} با سرعت 115200 baud.`));
    } catch (error) { connectionModeRef.current = "offline"; setConnectionMode("offline"); setConnectionDetail("Connection failed", "اتصال ناموفق بود"); addLog("ERR", String(error)); }
  }, [addLog, setConnectionDetail, disconnect, selectedPort, updateSetting]);

  const startDemo = useCallback(() => {
    connectionModeRef.current = "demo";
    if (connectionMode === "serial" && "__TAURI_INTERNALS__" in window) void invoke("serial_close").catch((error) => addLog("ERR", String(error)));
    demoTrackIndex.current = 0;
    demoSeekDirection.current = 0;
    setDevice(demoInitial()); setConnected(true); setConnectionMode("demo");
    setConnectionDetail("Demo · simulated AHPC v1 device", "Demo · دستگاه شبیه‌سازی‌شدهٔ AHPC v1");
    addLog("SYS", tt("Demo link started. Commands are handled by the local AHPC simulator.", "اتصال Demo آغاز شد. فرمان‌ها را شبیه‌ساز محلی AHPC پردازش می‌کند."));
    addLog("RX", "AHPC/1|HELLO|6.9.11|1");
  }, [addLog, tt, setConnectionDetail, connectionMode]);

  const handleDemoLine = useCallback((line: string) => {
    const parsedLine = line.trim().toLowerCase();
    if (parsedLine === "ahpc/1|get") {
      const s = latestDevice.current;
      const reply = `AHPC/1|STATE|uptime=${s.uptime_ms}|a2dp=${Number(s.a2dp)}|avrc=${Number(s.avrc)}|play=${s.playback}|vol=${s.volume}|pos=${s.position_ms}|dur=${s.duration_ms}|source=${s.source}|backlight=${s.backlight}|theme=${s.theme}|english_font=${s.english_font}|persian_font=${s.persian_font}|english_size=${s.english_size}|menu_size=${s.menu_size}|rgb_on=${Number(s.rgb_on)}|rgb_effect=${s.rgb_effect}|rgb_brightness=${s.rgb_brightness}|rgb_speed=${s.rgb_speed}|rgb_hue=${s.rgb_hue}|rgb_sensitivity=${s.rgb_sensitivity}|rgb_hw=${Number(s.rgb_hw)}|rgb_leds=${s.rgb_leds}|title_hex=${hexUtf8(s.title)}|artist_hex=${hexUtf8(s.artist)}|album_hex=${hexUtf8(s.album)}`;
      addLog("RX", reply); return;
    }
    if (parsedLine === "ahpc/1|ping") { addLog("RX", "AHPC/1|PONG|6.9.11"); return; }
    const p = parsedLine.split("|");
    if (p[1] === "seek") {
      const direction = Number(p[2]);
      const pressed = p[3] === "1";
      if ((direction !== -1 && direction !== 1) || !["0", "1"].includes(p[3] || "") || !latestDevice.current.a2dp || !latestDevice.current.avrc) {
        addLog("RX", "AHPC/1|NACK|SEEK|invalid_state_or_connection"); return;
      }
      demoSeekDirection.current = pressed ? direction as SeekDirection : 0;
      addLog("RX", `AHPC/1|ACK|SEEK|${pressed ? "pressed" : "released"}`); return;
    }
    if (p[1] === "cmd") {
      const action = p[2] as PlaybackCommand;
      const legal: PlaybackCommand[] = ["play", "pause", "toggle", "stop", "next", "previous", "seek_forward", "seek_backward"];
      if (!legal.includes(action) || !latestDevice.current.a2dp || !latestDevice.current.avrc) { addLog("RX", `AHPC/1|NACK|CMD|${action || "unknown_action"}`); return; }
      setDevice((s) => {
        const next = { ...s };
        if (action === "play") next.playback = 1;
        if (action === "pause") next.playback = 2;
        if (action === "toggle") next.playback = s.playback === 1 ? 2 : 1;
        if (action === "stop") { next.playback = 0; next.position_ms = 0; }
        if (action === "seek_forward") next.position_ms = Math.min(s.duration_ms - 1, s.position_ms + 10_000);
        if (action === "seek_backward") next.position_ms = Math.max(0, s.position_ms - 10_000);
        if (action === "next" || action === "previous") {
          if (action === "previous" && s.position_ms > 3000) next.position_ms = 0;
          else {
            demoTrackIndex.current = (demoTrackIndex.current + (action === "next" ? 1 : sampleTracks.length - 1)) % sampleTracks.length;
            const track = sampleTracks[demoTrackIndex.current];
            next.title = track.title; next.artist = track.artist; next.album = track.album;
            next.duration_ms = track.duration_ms; next.position_ms = 0;
          }
        }
        return next;
      });
      addLog("RX", `AHPC/1|ACK|CMD|${action}`); return;
    }
    if (p[1] === "set") {
      const name = p[2]; const value = p[3];
      const ranges: Record<string, [number, number]> = { volume: [0, 150], backlight: [0, 255], english_font: [0, 1], persian_font: [0, 2], english_size: [0, 2], menu_size: [0, 1] };
      if (name === "theme" && ["dark", "light"].includes(value)) {
        setDevice((s) => ({ ...s, theme: value === "dark" ? 1 : 0 }));
      } else if (ranges[name]) {
        const number = Number(value); const [min, max] = ranges[name];
        if (!Number.isInteger(number) || number < min || number > max) { addLog("RX", `AHPC/1|NACK|SET|${name}_range`); return; }
        const keyMap: Record<string, keyof DeviceState> = { volume: "volume", backlight: "backlight", english_font: "english_font", persian_font: "persian_font", english_size: "english_size", menu_size: "menu_size" };
        setDevice((s) => ({ ...s, [keyMap[name]]: number }));
      } else { addLog("RX", "AHPC/1|NACK|SET|unknown_setting"); return; }
      addLog("RX", `AHPC/1|ACK|SET|${name}`); return;
    }
    if (p[1] === "rgb" && p.length === 8) {
      const n = p.slice(2).map(Number);
      if (n.some((v) => !Number.isInteger(v)) || n[0] < 0 || n[0] > 1 || n[1] < 0 || n[1] > 5 || n[2] < 0 || n[2] > 100 || n[3] < 1 || n[3] > 10 || n[4] < 0 || n[4] > 359 || n[5] < 1 || n[5] > 10) { addLog("RX", "AHPC/1|NACK|RGB|value_out_of_range"); return; }
      setDevice((s) => ({ ...s, rgb_on: Boolean(n[0]), rgb_effect: n[1], rgb_brightness: n[2], rgb_speed: n[3], rgb_hue: n[4], rgb_sensitivity: n[5] }));
      addLog("RX", "AHPC/1|ACK|RGB|profile"); return;
    }
    addLog("ERR", tt(`Unsupported demo command: ${line.trim()}`, `فرمان Demo پشتیبانی نمی‌شود: ${line.trim()}`));
  }, [addLog, tt]);

  const sendLine = useCallback(async (line: string) => {
    const safeLine = line.endsWith("\n") ? line : `${line}\n`;
    if (!safeLine.startsWith("AHPC/1|") || safeLine.includes("\r")) throw new Error("Invalid AHPC command frame");
    addLog("TX", safeLine.trim());
    if (connectionMode === "demo") { handleDemoLine(safeLine); return; }
    if (connectionMode !== "serial") { addLog("ERR", tt("No device connection. Connect a COM port or start Demo mode.", "اتصالی به دستگاه وجود ندارد. یک پورت COM وصل کن یا حالت Demo را شروع کن.")); return; }
    try { await invoke("serial_write", { line: safeLine }); }
    catch (error) { addLog("ERR", tt(`USB write failed: ${String(error)}`, `نوشتن روی USB ناموفق بود: ${String(error)}`)); }
  }, [addLog, tt, connectionMode, handleDemoLine]);

  const sendPlayback = useCallback((action: PlaybackCommand) => sendLine(commandPlayback(action)), [sendLine]);
  const sendSeekHold = useCallback((direction: SeekDirection, pressed: boolean) => sendLine(commandSeek(direction, pressed)), [sendLine]);
  const sendSetting = useCallback((name: DeviceSettingName, value: string | number) => sendLine(commandSet(name, value)), [sendLine]);
  const sendRgb = useCallback((enabled: boolean, effect: number, brightness: number, speed: number, hue: number, sensitivity: number) => sendLine(commandRgb(enabled, effect, brightness, speed, hue, sensitivity)), [sendLine]);
  const setLayout = useCallback((value: LayoutElement[]) => setLayoutState(normalizeLayout(value)), []);
  const saveProfile = useCallback((name: string, value = layout) => {
    const clean = name.trim().slice(0, 40);
    if (!clean) return;
    setLayoutProfiles((current) => ({ ...current, [clean]: normalizeLayout(value) }));
  }, [layout]);
  const loadProfile = useCallback((name: string) => { if (layoutProfiles[name]) setLayout(layoutProfiles[name].map((item) => ({ ...item }))); }, [layoutProfiles, setLayout]);
  const deleteProfile = useCallback((name: string) => setLayoutProfiles((current) => {
    if (name === "Default") return current;
    const next = { ...current }; delete next[name]; return next;
  }), []);
  const clearLogs = useCallback(() => setLogs([]), []);
  const resetSettings = useCallback(() => { setSettings((current) => ({ ...defaultDesktopSettings, last_port: current.last_port })); addLog("SYS", tt("Desktop preferences restored to defaults.", "تنظیمات دسکتاپ به حالت پیش‌فرض بازگشت.")); }, [addLog, tt]);
  const importLegacy = useCallback((payload: unknown) => {
    const data = readLegacyQtExport(payload);
    setSettings(data.desktopSettings);
    setLayoutProfiles(data.profiles);
    setLayout(data.profiles[data.activeProfile] || Object.values(data.profiles)[0] || initialLayout);
    try {
      localStorage.setItem("audiohub.custom.widgets.v1", JSON.stringify(data.customWidgets));
      localStorage.setItem("audiohub.widgets.board.v1", JSON.stringify(data.widgetBoard));
    } catch (error) { addLog("ERR", tt(`Could not persist imported widget data: ${String(error)}`, `ذخیرهٔ دادهٔ ویجت واردشده ممکن نشد: ${String(error)}`)); }
    window.dispatchEvent(new CustomEvent("audiohub:legacy-imported", { detail: { customWidgets: data.customWidgets, widgetBoard: data.widgetBoard } }));
    const pages = ["home", "player", "designer", "widgets", "rgb", "desktop", "device", "diagnostics"];
    if (pages.includes(data.lastPage)) setPage(data.lastPage as PageKey);
    addLog("SYS", tt(`Imported legacy Qt preferences, ${Object.keys(data.profiles).length} layout profile(s), ${data.customWidgets.length} custom widget(s) and ${data.widgetBoard.length} board item(s).`, `تنظیمات قدیمی Qt، ${Object.keys(data.profiles).length} پروفایل چیدمان، ${data.customWidgets.length} ویجت سفارشی و ${data.widgetBoard.length} آیتم بورد وارد شد.`));
  }, [addLog, tt, setLayout]);
  const setArtworkUrlStable = useCallback((url: string) => { setArtworkUrl(url); setArtworkStatus(url ? "found" : "idle"); }, []);

  const value = useMemo<AppContextValue>(() => ({
    page, setPage, settings, updateSetting, device, connected, connectionMode, connectionDetail,
    ports, selectedPort, setSelectedPort, scanPorts, connectSerial, disconnect, startDemo,
    sendLine, sendPlayback, sendSeekHold, sendSetting, sendRgb, logs, clearLogs, lastProtocolMessage,
    layout, setLayout, layoutProfiles, saveProfile, loadProfile, deleteProfile,
    artworkUrl, artworkStatus, setArtworkUrl: setArtworkUrlStable, setArtworkStatus, resetSettings, importLegacy,
  }), [page, settings, updateSetting, device, connected, connectionMode, connectionDetail, ports, selectedPort,
    scanPorts, connectSerial, disconnect, startDemo, sendLine, sendPlayback, sendSeekHold, sendSetting, sendRgb, logs,
    clearLogs, lastProtocolMessage, layout, setLayout, layoutProfiles, saveProfile, loadProfile, deleteProfile,
    artworkUrl, artworkStatus, setArtworkUrlStable, setArtworkStatus, resetSettings, importLegacy]);
  const core = useMemo<CoreValue>(() => ({
    page, setPage, settings, updateSetting, layout, setLayout, layoutProfiles, saveProfile, loadProfile, deleteProfile, resetSettings, importLegacy,
  }), [page, settings, updateSetting, layout, setLayout, layoutProfiles, saveProfile, loadProfile, deleteProfile, resetSettings, importLegacy]);
  return <Context.Provider value={value}><CoreContext.Provider value={core}>{children}</CoreContext.Provider></Context.Provider>;
}

export function useAppCore(): CoreValue {
  const value = useContext(CoreContext);
  if (!value) throw new Error("useAppCore must be used inside AppProvider");
  return value;
}

export function useApp(): AppContextValue {
  const value = useContext(Context);
  if (!value) throw new Error("useApp must be used inside AppProvider");
  return value;
}
