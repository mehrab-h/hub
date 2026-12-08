import { AlertTriangle, MonitorCog } from "lucide-react";
import { useApp } from "../app/AppContext";
import { useEffect, useRef, useState } from "react";
import { useT } from "../lib/i18n";
import { AppSlider, ChoiceRow, PickField, PageHeader, SettingLine, Surface } from "../components/ui";

export function DeviceSettingsPage() {
  const t = useT();
  const { device, connected, sendSetting } = useApp();
  const [backlight, setBacklight] = useState(device.backlight);
  const dirty = useRef(false);
  const enabled = connected;
  useEffect(() => { if (!dirty.current) setBacklight(device.backlight); }, [device.backlight]);
  useEffect(() => {
    if (!dirty.current) return;
    const timer = window.setTimeout(() => { dirty.current = false; void sendSetting("backlight", backlight); }, 160);
    return () => window.clearTimeout(timer);
  }, [backlight, sendSetting]);
  return <div className="page-stack">
    <PageHeader title={t("Audio Hub Settings", "تنظیمات Audio Hub")} description={t("These settings are sent directly to the ESP32-S3 over AHPC v1.", "این تنظیمات مستقیماً از طریق AHPC v1 به ESP32-S3 ارسال می‌شوند.")} />
    {!enabled && <div className="warning-banner"><AlertTriangle size={17}/> {t("To change hardware settings, connect to the device first or choose Demo mode to try things out.", "برای تغییر تنظیمات سخت‌افزار، ابتدا به دستگاه وصل شو یا Demo mode را برای آزمایش انتخاب کن.")}</div>}
    <div className="two-column-grid">
      <Surface><div className="side-card-icon"><MonitorCog size={20}/></div><h2>{t("Display settings", "تنظیمات نمایشگر")}</h2><p className="subtle-note">{t("Backlight and theme of the ST7789 display", "Backlight و تم نمایشگر ST7789")}</p>
        <SettingLine label={t("Backlight brightness", "روشنایی Backlight")}><AppSlider aria-label="Backlight brightness" min={0} max={255} value={Math.max(0, backlight)} disabled={!enabled} onValueChange={(value) => { dirty.current = true; setBacklight(value); }} /><b className="value-label">{backlight}/255</b></SettingLine>
        <SettingLine label={t("Display theme", "تم نمایشگر")}><ChoiceRow label="Display theme" value={device.theme ? "dark" : "light"} disabled={!enabled} onValueChange={(value) => void sendSetting("theme", value)} items={[{ value: "dark", label: t("Dark", "تیره") }, { value: "light", label: t("Light", "روشن") }]} /></SettingLine>
      </Surface>
      <Surface><div className="side-card-icon"><MonitorCog size={20}/></div><h2>{t("Fonts & menu", "فونت‌ها و منو")}</h2><p className="subtle-note">{t("Exact values matching the current Firmware list", "مقادیر دقیق مطابق فهرست Firmware فعلی")}</p>
        <SettingLine label={t("English font", "فونت انگلیسی")}><PickField aria-label="English font" disabled={!enabled} value={String(device.english_font)} onValueChange={(v) => void sendSetting("english_font", Number(v))} items={[{ value: "0", label: t("Original", "اصلی") }, { value: "1", label: "DM Sans" }]} /></SettingLine>
        <SettingLine label={t("Persian font", "فونت فارسی")}><PickField aria-label="Persian font" disabled={!enabled} value={String(device.persian_font)} onValueChange={(v) => void sendSetting("persian_font", Number(v))} items={[{ value: "0", label: "Noto Sans Arabic" }, { value: "1", label: "Vazirmatn" }, { value: "2", label: "Amiri" }]} /></SettingLine>
        <SettingLine label={t("English menu size", "اندازهٔ منوی انگلیسی")}><PickField aria-label="English menu size" disabled={!enabled} value={String(device.english_size)} onValueChange={(v) => void sendSetting("english_size", Number(v))} items={[{ value: "0", label: "Font 2" }, { value: "1", label: "Font 4" }, { value: "2", label: "Font 6" }]} /></SettingLine>
        <SettingLine label={t("Menu size", "اندازهٔ منو")}><PickField aria-label="Menu size" disabled={!enabled} value={String(device.menu_size)} onValueChange={(v) => void sendSetting("menu_size", Number(v))} items={[{ value: "0", label: t("Compact", "فشرده") }, { value: "1", label: t("Standard", "استاندارد") }]} /></SettingLine>
      </Surface>
    </div>
    <Surface interactive><h3>{t("Device report", "گزارش دستگاه")}</h3><div className="device-facts"><div><span>Firmware</span><strong>{device.firmware}</strong></div><div><span>{t("Uptime", "مدت روشن‌بودن")}</span><strong>{Math.floor(device.uptime_ms / 1000).toLocaleString()} {t("s", "ثانیه")}</strong></div><div><span>Backlight</span><strong>{device.backlight}</strong></div><div><span>Bluetooth AVRCP</span><strong>{device.avrc ? t("Available", "در دسترس") : t("Unavailable", "در دسترس نیست")}</strong></div></div><p className="subtle-note">{t("Desktop settings in the previous section are completely independent of this page, and no command to change them is sent from here.", "تنظیمات دسکتاپ در بخش قبل کاملاً مستقل از این صفحه‌اند و از اینجا فرمانی برای تغییر آن‌ها ارسال نمی‌شود.")}</p></Surface>
  </div>;
}
