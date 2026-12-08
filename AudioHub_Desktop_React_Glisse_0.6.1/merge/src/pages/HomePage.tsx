import { Activity, Bluetooth, Cable, Check, ChevronRight, MonitorCog, Palette, RadioTower, RefreshCw, Sparkles } from "lucide-react";
import { Button, Combobox, Glass, Progress } from "glisse";
import { useApp } from "../app/AppContext";
import { ConnectionBadge, Ltr, Metric, PageHeader, TINT, pressable, SectionTitle, Surface } from "../components/ui";
import { useT } from "../lib/i18n";
import { formatTime } from "../lib/protocol";
import { CoverImage } from "../components/Artwork";

export function HomePage() {
  const t = useT();
  const { device, artworkUrl, connected, connectionMode, connectionDetail, ports, selectedPort, setSelectedPort, scanPorts, connectSerial, startDemo, disconnect, setPage } = useApp();
  const trackName = device.title || t("Nothing is playing", "چیزی در حال پخش نیست");
  return <div className="page-stack">
    <PageHeader title="Audio Hub" description={t("Desktop controller, music player and device management tools", "کنترلر دسکتاپ، پلیر موسیقی و ابزارهای مدیریت دستگاه")} actions={<ConnectionBadge />} />
    <Surface className="welcome-panel">
      <div className="welcome-copy"><span className="eyebrow">AUDIO HUB DESKTOP · 0.6.1</span><h2>{t("Everything in one unified space", "همه‌چیز در یک فضای یکپارچه")}</h2><p>{t("Manage music playback, device settings and display design from right here.", "پخش موسیقی، تنظیمات دستگاه و طراحی نمایشگر را از همین‌جا مدیریت کن.")}</p>
        <div className="welcome-actions"><Button variant="filled" onClick={() => setPage("player")}>{t("Open player", "باز کردن پلیر")}</Button><Button onClick={() => setPage("designer")}>{t("Design display", "طراحی نمایشگر")}</Button></div>
      </div>
      <div className="welcome-orbit"><div className="orbit-ring orbit-ring-one"/><div className="orbit-ring orbit-ring-two"/><div className="orbit-core"><Sparkles size={32}/></div></div>
    </Surface>
    <div className="metric-grid">
      <Metric label={t("Connection status", "وضعیت اتصال")} value={connected ? t("Connected", "متصل") : t("Disconnected", "قطع")} note={connectionDetail} icon={<Cable/>} />
      <Metric label="Bluetooth" value={device.a2dp && device.avrc ? t("Ready", "آماده") : t("Inactive", "غیرفعال")} note={`A2DP ${device.a2dp ? "ON" : "OFF"} · AVRCP ${device.avrc ? "ON" : "OFF"}`} icon={<Bluetooth/>} />
      <Metric label={t("Playback", "پخش")} value={device.playback === 1 ? t("Playing", "در حال پخش") : device.playback === 2 ? t("Paused", "متوقف موقت") : t("Stopped", "متوقف")} note={`${formatTime(device.position_ms)} / ${formatTime(device.duration_ms)}`} icon={<Activity/>} />
      <Metric label="Firmware" value={device.firmware} note={connectionMode === "demo" ? t("Local simulator", "شبیه‌ساز محلی") : t("AHPC v1 protocol", "پروتکل AHPC v1")} icon={<RadioTower/>} />
    </div>
    <div className="two-column-grid">
      <Surface>
        <SectionTitle title={t("Connect to device", "اتصال به دستگاه")} hint="USB CDC · 115200 baud" action={<Button size="sm" tint={TINT.info} icon={<RefreshCw/>} onClick={() => void scanPorts()}>{t("Scan ports", "اسکن پورت‌ها")}</Button>} />
        <div className="connection-form">
          <Combobox aria-label="Serial port" placeholder={t("Search COM port…", "جستجوی پورت COM…")} value={selectedPort || null} onValueChange={(value) => setSelectedPort(value || "")} items={ports.map((port) => ({ value: port, label: port }))} empty={t("No serial ports found", "پورت سریالی پیدا نشد")} />
          <Button variant="filled" disabled={!selectedPort || connected} onClick={() => void connectSerial()}>{t("Connect", "اتصال")}</Button>
          <Button destructive disabled={!connected} onClick={() => void disconnect()}>{t("Disconnect", "قطع اتصال")}</Button>
          <Button tint={TINT.demo} onClick={startDemo}>{t("Demo mode", "حالت Demo")}</Button>
        </div>
        <p className="subtle-note">{t("To connect over USB, run the Windows desktop app. The browser preview supports Demo mode only.", "برای اتصال USB، برنامهٔ دسکتاپ Windows را اجرا کن. پیش‌نمایش مرورگر فقط حالت Demo را پشتیبانی می‌کند.")}</p>
        <div className="connection-foot"><span className={connected ? "status-dot on" : "status-dot"}/>{connectionDetail}</div>
      </Surface>
      <Surface>
        <SectionTitle title={t("Now playing", "در حال پخش")} hint={t("State received from AHPC v1", "وضعیت دریافتی از AHPC v1")} action={<Button size="sm" onClick={() => setPage("player")}>{t("Player", "پلیر")} <ChevronRight size={14}/></Button>} />
        <div className="now-playing-row"><div className="mini-art">{artworkUrl ? <CoverImage url={artworkUrl} alt="Cover" /> : <span>♪</span>}</div><div className="now-playing-meta"><strong>{trackName}</strong><span>{device.artist || t("No information received yet", "هنوز اطلاعاتی دریافت نشده")}</span><small>{device.album || ""}</small></div><span className="now-playing-time">{formatTime(device.position_ms)}</span></div>
        <Ltr className="now-playing-progress"><Progress aria-label="Playback position" value={device.duration_ms ? Math.min(100, device.position_ms / device.duration_ms * 100) : 0} max={100}/></Ltr>
      </Surface>
    </div>
    <Surface>
      <SectionTitle title={t("Workspaces", "فضاهای کاری")} hint={t("Each section is independent and customizable", "هر بخش مستقل و قابل شخصی‌سازی است")} />
      <div className="quick-grid">
        {[
          { title: t("Music Player", "پخش موسیقی"), description: t("Playback control and music experience", "کنترل پخش و تجربهٔ موسیقی"), icon: <Activity/>, page: "player" as const },
          { title: t("Display Designer", "طراحی نمایشگر"), description: t("Design the 320×240 display preview", "طراحی Preview نمایشگر 320×240"), icon: <MonitorCog/>, page: "designer" as const },
          { title: t("Widget Studio", "استودیو ویجت"), description: t("Build desktop and device widgets", "ساخت ویجت‌های دسکتاپ و دستگاه"), icon: <Sparkles/>, page: "widgets" as const },
          { title: t("RGB Studio", "استودیو RGB"), description: t("Configure the device RGB effects", "پیکربندی افکت‌های RGB دستگاه"), icon: <Palette/>, page: "rgb" as const },
        ].map((item) => <Glass interactive className="quick-card" key={item.page} {...pressable(() => setPage(item.page))}><span className="quick-card-icon">{item.icon}</span><strong>{item.title}</strong><small>{item.description}</small><ChevronRight size={16}/></Glass>)}
      </div>
    </Surface>
    {!connected && <div className="info-banner"><Check size={16}/> {t("You can explore the interface and tools with Demo before connecting hardware. Demo data is never applied to a real device.", "می‌توانی قبل از اتصال سخت‌افزار، رابط و ابزارها را با Demo بررسی کنی. داده‌های Demo روی دستگاه واقعی اعمال نمی‌شوند.")}</div>}
  </div>;
}
