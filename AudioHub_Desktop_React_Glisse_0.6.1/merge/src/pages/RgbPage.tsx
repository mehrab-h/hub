import { useEffect, useState, type CSSProperties } from "react";
import { AlertTriangle, Lightbulb, RadioTower } from "lucide-react";
import { Button, Switch } from "glisse";
import { useApp } from "../app/AppContext";
import { useT } from "../lib/i18n";
import { AppSlider, PageHeader, PickField, SettingLine, Surface } from "../components/ui";

export function RgbPage() {
  const t = useT();
  const effectNames = [t("Static", "ثابت"), t("Breathing", "تنفسی"), t("Rainbow", "رنگین‌کمان"), t("Color Cycle", "چرخش رنگ"), t("Audio Pulse", "ضربان صوتی"), t("Audio Meter", "نشانگر صوتی")];
  const { device, connected, sendRgb } = useApp();
  const [enabled, setEnabled] = useState(device.rgb_on);
  const [effect, setEffect] = useState(device.rgb_effect);
  const [brightness, setBrightness] = useState(device.rgb_brightness);
  const [speed, setSpeed] = useState(device.rgb_speed);
  const [hue, setHue] = useState(device.rgb_hue);
  const [sensitivity, setSensitivity] = useState(device.rgb_sensitivity);
  const [saving, setSaving] = useState(false);
  useEffect(() => {
    setEnabled(device.rgb_on); setEffect(device.rgb_effect); setBrightness(device.rgb_brightness);
    setSpeed(device.rgb_speed); setHue(device.rgb_hue); setSensitivity(device.rgb_sensitivity);
  }, [device.rgb_on, device.rgb_effect, device.rgb_brightness, device.rgb_speed, device.rgb_hue, device.rgb_sensitivity]);
  const apply = async () => { setSaving(true); try { await sendRgb(enabled, effect, brightness, speed, hue, sensitivity); } finally { window.setTimeout(() => setSaving(false), 350); } };
  return <div className="page-stack">
    <PageHeader title={t("RGB Studio", "استودیو RGB")} description={t("A lighting profile that can be sent with the RGB command in AHPC v1.", "پروفایل نورپردازی قابل ارسال با فرمان RGB در AHPC v1.")} actions={<Button variant="filled" disabled={!connected || saving} loading={saving} onClick={() => void apply()}>{t("Apply profile", "اعمال پروفایل")}</Button>} />
    {!device.rgb_hw && <div className="warning-banner"><AlertTriangle size={17}/> {t("The current Firmware reports that RGB hardware is not ready. The profile can be saved, but this does not mean the real LED strip will light up.", "Firmware فعلی گزارش می‌دهد RGB سخت‌افزاری آماده نیست. می‌توان پروفایل را ذخیره کرد، اما این وضعیت به معنی روشن‌شدن نوار LED واقعی نیست.")}</div>}
    <div className="rgb-layout">
      <Surface interactive className="rgb-preview-card"><div className="rgb-preview-orb" style={{ "--hue": hue } as CSSProperties}><span><Lightbulb size={30}/></span></div><div className="rgb-preview-title">{enabled ? effectNames[effect] : t("Lighting disabled", "نورپردازی غیرفعال است")}</div><p>{enabled ? t(`Hue ${hue}° · ${brightness}% brightness`, `رنگ ${hue}° · روشنایی ${brightness}%`) : t("Enable lighting to see a preview.", "برای پیش‌نمایش، نورپردازی را فعال کن.")}</p><div className="rgb-hardware-line"><RadioTower size={16}/><span>{device.rgb_hw ? t(`Hardware ready · ${device.rgb_leds} LEDs`, `سخت‌افزار آماده · ${device.rgb_leds} LED`) : t("Hardware not detected", "سخت‌افزار شناسایی نشد")}</span></div></Surface>
      <Surface><SettingLine label={t("RGB lighting", "نورپردازی RGB")}><Switch aria-label="RGB lighting" checked={enabled} onCheckedChange={setEnabled}/></SettingLine>
        <SettingLine label={t("Effect", "افکت")}><PickField aria-label="RGB effect" value={String(effect)} onValueChange={(v) => setEffect(Number(v))} items={effectNames.map((name, i) => ({ value: String(i), label: name }))}/></SettingLine>
        <SettingLine label={t("Brightness", "روشنایی")}><AppSlider aria-label="RGB brightness" min={0} max={100} value={brightness} onValueChange={setBrightness}/><b className="value-label">{brightness}%</b></SettingLine>
        <SettingLine label={t("Speed", "سرعت")}><AppSlider aria-label="RGB speed" min={1} max={10} value={speed} onValueChange={setSpeed}/><b className="value-label">{speed}/10</b></SettingLine>
        <SettingLine label={t("Hue", "رنگ‌مایه")}><AppSlider aria-label="RGB hue" min={0} max={359} value={hue} onValueChange={setHue}/><b className="value-label">{hue}°</b></SettingLine>
        <SettingLine label={t("Audio sensitivity", "حساسیت صوتی")}><AppSlider aria-label="Audio sensitivity" min={1} max={10} value={sensitivity} onValueChange={setSensitivity}/><b className="value-label">{sensitivity}/10</b></SettingLine>
      </Surface>
    </div>
    <p className="subtle-note">{t("Audio Pulse and Audio Meter react to sound on the LED strip only if the Firmware and a real audio path support it. This page does not generate or send audio data.", "افکت‌های Audio Pulse و Audio Meter فقط در صورت پشتیبانی Firmware/مسیر صوتی واقعی روی نوار LED رفتار صوتی خواهند داشت. این صفحه دادهٔ صوتی تولید یا ارسال نمی‌کند.")}</p>
  </div>;
}
