import { memo, useEffect, useRef, useState, type ChangeEvent, type CSSProperties } from "react";
import {
  Check, LayoutPanelLeft,
  Palette, RotateCcw, Settings2, Sparkles, Upload, WandSparkles,
} from "lucide-react";
import { Button, Dialog, Glass, Menu, SegmentedControl, Switch } from "glisse";
import { useAppCore } from "../app/AppContext";
import type { DesktopSettings } from "../app/types";
import { AppSlider, Ltr, PageHeader, PickField, SectionTitle, SettingLine, Surface } from "../components/ui";
import { GlisseLabSheet } from "../components/GlisseLabSheet";
import { useT } from "../lib/i18n";

type SettingsTab = "general" | "ambient" | "glass" | "motion";

/** A real picture (canvas) for the preview: Glisse's depth and zoom only act on image/canvas backdrops, not CSS gradients. */
function PreviewPicture() {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const el = ref.current, g = el?.getContext("2d");
    if (!el || !g) return;
    const w = el.width, h = el.height;
    const bg = g.createLinearGradient(0, 0, w, h);
    bg.addColorStop(0, "#1fb5c9"); bg.addColorStop(.5, "#3b3f9e"); bg.addColorStop(1, "#b04fd0");
    g.fillStyle = bg; g.fillRect(0, 0, w, h);
    g.strokeStyle = "rgba(255,255,255,.35)"; g.lineWidth = 2;
    for (let x = 0; x < w; x += 24) { g.beginPath(); g.moveTo(x, 0); g.lineTo(x, h); g.stroke(); }
    for (let y = 0; y < h; y += 24) { g.beginPath(); g.moveTo(0, y); g.lineTo(w, y); g.stroke(); }
    const dots = ["#ffd166", "#ef476f", "#06d6a0", "#ffffff"];
    for (let i = 0; i < 26; i += 1) { g.fillStyle = dots[i % 4]; g.beginPath(); g.arc((i * 97) % w, (i * 53) % h, 6 + (i % 4) * 5, 0, 7); g.fill(); }
    g.fillStyle = "rgba(255,255,255,.85)"; g.font = "800 44px sans-serif";
    for (let y = 52; y < h; y += 58) g.fillText("LIQUID GLASS 0123", 12 - (y % 3) * 30, y);
  }, []);
  return <canvas ref={ref} className="glass-preview-picture" width={640} height={420} data-glisse-backdrop="" aria-hidden="true" />;
}

export const DesktopSettingsPage = memo(function DesktopSettingsPage() {
  const { settings, updateSetting, resetSettings, importLegacy } = useAppCore();
  const t = useT();
  const settingsTabs = [
    { value: "general", label: t("Layout", "چیدمان") },
    { value: "ambient", label: t("Backdrop", "پس‌زمینه") },
    { value: "glass", label: "Liquid Glass" },
    { value: "motion", label: t("Motion", "حرکت") },
  ];
  const importRef = useRef<HTMLInputElement>(null);
  const [activeTab, setActiveTab] = useState<SettingsTab>("general");
  const [importMessage, setImportMessage] = useState("");
  const [resetOpen, setResetOpen] = useState(false);
  const [labOpen, setLabOpen] = useState(false);
  // Glisse reads blur, depth, zoom and rim shine when a glass mounts, so the preview remounts to show them live.
  const glassKey = [settings.glass_blur, settings.glass_depth, settings.glass_zoom, settings.glass_rim_shine, settings.glass_variant, settings.glass_corner_shape].join("-");
  const set = <K extends keyof DesktopSettings>(key: K, value: DesktopSettings[K]) => updateSetting(key, value);

  const handleImport = async (event: ChangeEvent<HTMLInputElement>) => {
    const file = event.target.files?.[0];
    event.target.value = "";
    if (!file) return;
    try {
      importLegacy(JSON.parse(await file.text()));
      setImportMessage(t(`Imported settings from ${file.name}.`, `تنظیمات ${file.name} وارد شد.`));
    } catch (error) {
      setImportMessage(t(`Import failed: ${String(error)}`, `ورود فایل ناموفق بود: ${String(error)}`));
    }
  };

  const confirmReset = () => {
    resetSettings();
    setResetOpen(false);
    setImportMessage(t("Desktop settings were reset to defaults.", "تنظیمات دسکتاپ به مقادیر پیش‌فرض برگشت."));
  };

  return <div className="page-stack desktop-settings-page">
    <PageHeader
      title={t("Desktop Settings", "تنظیمات دسکتاپ")}
      description={t("Appearance, behaviour and material of the Windows app. Changes are saved automatically.", "تنظیمات ظاهر، رفتار و متریال برنامهٔ ویندوز. تغییرات به‌صورت خودکار ذخیره می‌شوند.")}
      actions={<>
        <input ref={importRef} className="visually-hidden" type="file" accept="application/json,.json" onChange={(event) => void handleImport(event)} />
        <Menu aria-label="Settings actions" icon={<Settings2 />} items={[
          { label: t("Glisse Playground", "آزمایشگاه Glisse"), icon: <Sparkles />, onSelect: () => setLabOpen(true) },
          { label: t("Import Qt settings", "وارد کردن تنظیمات Qt"), icon: <Upload />, onSelect: () => importRef.current?.click() },
          "separator",
          { label: t("Reset desktop settings", "بازنشانی تنظیمات دسکتاپ"), icon: <RotateCcw />, destructive: true, onSelect: () => setResetOpen(true) },
        ]} />
      </>}
    />

    {importMessage && <div className="info-banner"><Check size={16} />{importMessage}</div>}

    <Ltr className="desktop-settings-tabs-wrap">
      <SegmentedControl
        className="desktop-settings-tabs"
        aria-label="Desktop settings sections"
        value={activeTab}
        onValueChange={(value) => setActiveTab(value as SettingsTab)}
        items={settings.language === "fa" ? [...settingsTabs].reverse() : settingsTabs}
      />
    </Ltr>

    {activeTab === "general" && <div className="settings-tab-columns">
      <Surface>
        <SectionTitle title={t("Language & interface", "زبان و ساختار رابط")} hint={t("Page direction follows the language.", "جهت صفحه با زبان فارسی و انگلیسی هماهنگ می‌شود.")} />
        <SettingLine label={t("App language", "زبان برنامه")} description={t("Language and default direction of the desktop interface.", "زبان و جهت پیش‌فرض رابط دسکتاپ.")}>
          <SegmentedControl aria-label="Interface language" value={settings.language} onValueChange={(value) => set("language", value as DesktopSettings["language"])} items={[
            { value: "fa", label: "فارسی" }, { value: "en", label: "English" },
          ]} />
        </SettingLine>
        <SettingLine label={t("Sidebar mode", "حالت سایدبار")} description={t("Full, icons only, or opens when the pointer reaches the edge.", "نمایش کامل، فقط آیکن یا بازشدن هنگام نزدیک‌شدن به لبه.")}>
          <SegmentedControl aria-label="Sidebar mode" value={settings.sidebar_mode} onValueChange={(value) => set("sidebar_mode", value as DesktopSettings["sidebar_mode"])} items={[
            { value: "expanded", label: t("Full", "کامل") }, { value: "compact", label: t("Compact", "فشرده") }, { value: "auto", label: t("Auto", "خودکار") },
          ]} />
        </SettingLine>
        <SettingLine label={t("Player layout", "چیدمان پلیر")} description={t("Structure of the music player page.", "ساختار صفحهٔ پخش موسیقی.")}>
          <SegmentedControl aria-label="Player layout" value={settings.player_layout} onValueChange={(value) => set("player_layout", value as DesktopSettings["player_layout"])} items={[
            { value: "center", label: t("Center", "مرکزی") }, { value: "split", label: t("Split", "دو بخشی") }, { value: "floating", label: t("Floating", "شناور") },
          ]} />
        </SettingLine>
        <SettingLine label={t("Player backdrop style", "سبک پس‌زمینهٔ پلیر")}>
          <PickField aria-label="Backdrop mode" value={settings.backdrop_mode} onValueChange={(value) => set("backdrop_mode", value as DesktopSettings["backdrop_mode"])} items={[
            { value: "album", label: t("Album art blur", "تصویر آلبوم محو") }, { value: "signature", label: t("Signature dark", "تیرهٔ اختصاصی") }, { value: "hybrid", label: t("Adaptive hybrid", "ترکیبی تطبیقی") },
          ]} />
        </SettingLine>
      </Surface>

      <Surface interactive>
        <div className="settings-feature-icon"><LayoutPanelLeft size={22} /></div>
        <h3>{t("Navigation system", "سیستم ناوبری")}</h3>
        <p className="subtle-note">{t("Main navigation is built with Glisse's own Sidebar. Icon collapse, the hover-reveal mode and a ScrollArea for long page lists are all active.", "ناوبری اصلی برنامه با Sidebar خود Glisse ساخته شده است. جمع‌شدن به حالت آیکن، حالت بازشونده و ScrollArea برای فهرست بلند صفحات فعال هستند.")}</p>
        <div className="settings-feature-list">
          <span><Check size={15} /> {t("Glisse Sidebar and SidebarProvider", "Glisse Sidebar و SidebarProvider")}</span>
          <span><Check size={15} /> {t("Global Toolbar with title and actions", "Toolbar سراسری با عنوان و عملیات")}</span>
          <span><Check size={15} /> {t("Page direction follows the language", "کنترل جهت صفحه بر اساس زبان")}</span>
        </div>
      </Surface>
    </div>}

    {activeTab === "ambient" && <div className="settings-tab-columns">
      <Surface>
        <SectionTitle title={t("Ambient backdrop", "پس‌زمینهٔ Ambient")} hint={t("A dynamic backdrop that follows the album art in the Music Player.", "پس‌زمینهٔ پویا و هماهنگ با تصویر آلبوم در Music Player.")} />
        <SettingLine label={t("Show album backdrop", "نمایش پس‌زمینهٔ آلبوم")} description={t("The track cover is used as the blurred player backdrop.", "تصویر جلد آهنگ به‌عنوان زمینهٔ محو پلیر استفاده می‌شود.")}>
          <Switch aria-label="Album artwork backdrop" checked={settings.album_backdrop} onCheckedChange={(value) => set("album_backdrop", value)} />
        </SettingLine>
        <SettingLine label={t("Blur strength", "شدت محوشدگی")}>
          <AppSlider aria-label="Album blur strength" min={0} max={100} value={settings.blur} onValueChange={(value) => set("blur", value)} />
          <b className="value-label">{settings.blur}%</b>
        </SettingLine>
        <SettingLine label={t("Overlay darkness", "تیرگی لایهٔ رویی")}>
          <AppSlider aria-label="Backdrop darkness" min={0} max={100} value={settings.darkness} onValueChange={(value) => set("darkness", value)} />
          <b className="value-label">{settings.darkness}%</b>
        </SettingLine>
        <SettingLine label={t("Color saturation", "اشباع رنگ")}>
          <AppSlider aria-label="Backdrop saturation" min={0} max={100} value={settings.saturation} onValueChange={(value) => set("saturation", value)} />
          <b className="value-label">{settings.saturation}%</b>
        </SettingLine>
        <SettingLine label={t("Ambient glow intensity", "شدت Ambient glow")}>
          <AppSlider aria-label="Ambient glow" min={0} max={100} value={settings.glow} onValueChange={(value) => set("glow", value)} />
          <b className="value-label">{settings.glow}%</b>
        </SettingLine>
      </Surface>

      <Surface interactive className="ambient-preview-card">
        <div className="settings-feature-icon"><Palette size={22} /></div>
        <h3>{t("Artwork-driven atmosphere", "فضای الهام‌گرفته از کاور")}</h3>
        <div className="ambient-preview-art"><div className="ambient-preview-disc">♪</div><div><strong>{t("Album ambience", "حال‌وهوای آلبوم")}</strong><small>{t("Blur · Saturation · Glow", "محوشدگی · اشباع · درخشش")}</small></div></div>
        <p className="subtle-note">{t("When album art is available the player backdrop is fed from it; otherwise a fallback backdrop is used.", "وقتی تصویر آلبوم در دسترس باشد، پس‌زمینهٔ پلیر از همان تصویر تغذیه می‌شود. در غیر این صورت، زمینهٔ جایگزین استفاده می‌شود.")}</p>
      </Surface>
    </div>}

    {activeTab === "glass" && <div className="settings-tab-columns glass-settings-columns">
      <div className="settings-stack">
        <Surface>
          <SectionTitle title="Liquid Glass material" hint={t("Each value drives an official Glisse --lg-* variable. Watch the live preview on the side.", "هر مقدار به یک متغیر رسمی --lg-* در Glisse وصل است. اثرش را در پیش‌نمایش کناری ببین.")} />
          <SettingLine label={t("Material type", "نوع متریال")} description={t("Regular for readability, Clear to show the picture behind.", "Regular برای خوانایی بیشتر، Clear برای نمایش زمینهٔ تصویری.")}>
            <SegmentedControl aria-label="Glass variant" value={settings.glass_variant} onValueChange={(value) => set("glass_variant", value as DesktopSettings["glass_variant"])} items={[
              { value: "regular", label: "Regular" }, { value: "clear", label: "Clear" },
            ]} />
          </SettingLine>
          <SettingLine label={t("Glass transparency", "شفافیت شیشه")}>
            <AppSlider aria-label="Glass transparency" min={0} max={100} value={settings.glass_transparency} onValueChange={(value) => set("glass_transparency", value)} />
            <b className="value-label">{settings.glass_transparency}%</b>
          </SettingLine>
          <SettingLine label={t("Material blur", "میزان Blur متریال")}>
            <AppSlider aria-label="Glass blur" min={0} max={100} value={settings.glass_blur} onValueChange={(value) => set("glass_blur", value)} />
            <b className="value-label">{settings.glass_blur}px</b>
          </SettingLine>
          <SettingLine label="Edge highlight">
            <AppSlider aria-label="Glass edge highlight" min={0} max={100} value={settings.edge_highlight} onValueChange={(value) => set("edge_highlight", value)} />
            <b className="value-label">{settings.edge_highlight}%</b>
          </SettingLine>
          <SettingLine label="Refraction" description={t("Light bending of the picture behind the glass edges.", "شکست نور و خم‌شدن تصویر پشت لبه‌های شیشه.")}>
            <Switch aria-label="Refraction" checked={settings.refraction} onCheckedChange={(value) => set("refraction", value)} />
          </SettingLine>
          <SettingLine label={t("Refraction strength", "قدرت شکست نور")}>
            <AppSlider aria-label="Refraction intensity" disabled={!settings.refraction} min={0} max={100} value={settings.refraction_strength} onValueChange={(value) => set("refraction_strength", value)} />
            <b className="value-label">{settings.refraction_strength}%</b>
          </SettingLine>
          <SettingLine label="Dispersion">
            <AppSlider aria-label="Glass dispersion" min={0} max={100} value={settings.glass_dispersion} onValueChange={(value) => set("glass_dispersion", value)} />
            <b className="value-label">{settings.glass_dispersion}%</b>
          </SettingLine>
          <SettingLine label="Depth">
            <AppSlider aria-label="Glass depth" min={5} max={50} value={settings.glass_depth} onValueChange={(value) => set("glass_depth", value)} />
            <b className="value-label">{settings.glass_depth}</b>
          </SettingLine>
          <SettingLine label="Zoom">
            <AppSlider aria-label="Glass zoom" min={80} max={140} value={settings.glass_zoom} onValueChange={(value) => set("glass_zoom", value)} />
            <b className="value-label">{settings.glass_zoom}%</b>
          </SettingLine>
          <SettingLine label="Rim shine">
            <AppSlider aria-label="Rim shine" min={0} max={150} value={settings.glass_rim_shine} onValueChange={(value) => set("glass_rim_shine", value)} />
            <b className="value-label">{settings.glass_rim_shine}%</b>
          </SettingLine>
        </Surface>

        <Surface>
          <SectionTitle title={t("Shape & behaviour", "شکل و رفتار سطح")} hint={t("Corner shape and colours apply everywhere; press stretch applies to buttons and draggable glass.", "شکل گوشه و رنگ‌ها همه‌جا اعمال می‌شوند؛ کشسانی روی دکمه‌ها و سطح‌های قابل کشیدن اثر دارد.")} />
          <SettingLine label={t("Corner shape", "شکل گوشه‌ها")}>
            <SegmentedControl aria-label="Glass corner shape" value={settings.glass_corner_shape} onValueChange={(value) => set("glass_corner_shape", value as DesktopSettings["glass_corner_shape"])} items={[
              { value: "round", label: "Round" }, { value: "squircle", label: "Squircle" },
            ]} />
          </SettingLine>
          <SettingLine label={t("Elastic press", "کشسانی هنگام فشردن")} description={t("Buttons and glass stretch and follow the pointer while pressed; Off keeps them rigid.", "دکمه‌ها و سطح‌های شیشه‌ای هنگام فشردن کش می‌آیند و با ماوس حرکت می‌کنند؛ در حالت خاموش ثابت می‌مانند.")}>
            <SegmentedControl className="press-stretch-choice" dir="ltr" aria-label="Glass press stretch" value={settings.glass_press_stretch} onValueChange={(value) => set("glass_press_stretch", value as DesktopSettings["glass_press_stretch"])} items={[
              { value: "normal", label: t("On", "فعال") }, { value: "none", label: t("Off", "خاموش") },
            ]} />
          </SettingLine>
          <SettingLine label={t("Glass tint color", "رنگ Tint شیشه")}>
            <input aria-label="Glass tint color" className="settings-color-input" type="color" value={settings.glass_tint_color} onChange={(event) => set("glass_tint_color", event.target.value.toUpperCase())} />
          </SettingLine>
          <SettingLine label={t("Button & slider accent", "رنگ Accent دکمه و Slider")}>
            <input aria-label="Glisse accent color" className="settings-color-input" type="color" value={settings.glass_accent_color} onChange={(event) => set("glass_accent_color", event.target.value.toUpperCase())} />
          </SettingLine>
          <SettingLine label={t("Switch on color", "رنگ Switch روشن")}>
            <input aria-label="Switch on color" className="settings-color-input" type="color" value={settings.glass_switch_on_color} onChange={(event) => set("glass_switch_on_color", event.target.value.toUpperCase())} />
          </SettingLine>
          <SettingLine label={t("Switch off color", "رنگ Switch خاموش")}>
            <input aria-label="Switch off color" className="settings-color-input" type="color" value={settings.glass_switch_off_color} onChange={(event) => set("glass_switch_off_color", event.target.value.toUpperCase())} />
          </SettingLine>
          <p className="subtle-note">{t("Switch colors are independent of the accent. Default is green when on and grey when off.", "رنگ Switch مستقل از Accent است. پیش‌فرض روشن سبز و خاموش خاکستری است؛ هر دو را می‌توانی از این قسمت تغییر بدهی.")}</p>
        </Surface>
      </div>

      <div className="settings-stack">
        <Surface className="glass-preview-surface">
          <SectionTitle title={t("Live Glass preview", "پیش‌نمایش زندهٔ Glass")} hint={t("Drag the glass shapes over the pattern; every slider changes them instantly.", "شکل‌های شیشه‌ای را روی الگو بکش؛ هر اسلایدر فوراً اثرش را همین‌جا نشان می‌دهد.")} />
          <div className="glass-preview-stage">
            <PreviewPicture />
            <Glass key={`orb-${glassKey}`} className="glass-preview-orb" interactive variant={settings.glass_variant} aria-hidden="true"
              style={{ borderRadius: "50%", "--lg-blur": `${settings.glass_blur}px`, "--lg-press-stretch": settings.glass_press_stretch } as CSSProperties} />
            <Glass
              key={`lens-${glassKey}`}
              className="glass-preview-lens"
              interactive={!settings.performance_mode}
              variant={settings.glass_variant}
              style={{ borderRadius: 26, padding: 22, "--lg-blur": `${settings.glass_blur}px`, "--lg-press-stretch": settings.animations ? settings.glass_press_stretch : "none" } as CSSProperties}
            >
              <div className="glass-preview-brand"><Sparkles size={25} /><span>Audio Hub</span></div>
              <strong>Liquid Glass</strong>
              <small>{t("Interactive surface", "سطح تعاملی")} · {settings.glass_variant}</small>
              <div className="glass-preview-mini-line" />
            </Glass>
          </div>
          <p className="subtle-note">{t("Refraction, dispersion, depth and zoom only show over detailed content, so the preview sits on a patterned backdrop. The rest of the app uses the same values.", "شکست نور، Dispersion، Depth و Zoom فقط روی محتوای پرجزئیات دیده می‌شوند، برای همین پیش‌نمایش روی یک الگوی خطی قرار دارد. بقیهٔ برنامه همین مقادیر را به کار می‌برد.")}</p>
        </Surface>

        <Surface>
          <SectionTitle title={t("Control state colors", "وضعیت رنگ کنترل‌ها")} />
          <div className="switch-color-preview">
            <div><span>{t("Off", "خاموش")}</span><Switch aria-label="Off-state example" checked={false} onCheckedChange={() => undefined} /></div>
            <div><span>{t("On", "روشن")}</span><Switch aria-label="On-state example" checked={true} onCheckedChange={() => undefined} /></div>
          </div>
          <p className="subtle-note">{t("Official Glisse variables:", "متغیرهای رسمی Glisse:")} <code>--lg-on</code> و <code>--lg-off</code>.</p>
        </Surface>
      </div>
    </div>}

    {activeTab === "motion" && <div className="settings-tab-columns">
      <Surface>
        <SectionTitle title={t("Motion & performance", "حرکت و کارایی")} hint={t("Reduce animated effects on slower systems.", "برای سیستم‌های ضعیف‌تر می‌توانی جلوه‌های متحرک را کاهش بدهی.")} />
        <SettingLine label={t("Animations", "انیمیشن‌ها")} description={t("Interactive motion and page transitions.", "حرکت‌های تعاملی و انتقال صفحه.")}>
          <Switch aria-label="Animations" checked={settings.animations} onCheckedChange={(value) => set("animations", value)} />
        </SettingLine>
        <SettingLine label={t("Ambient motion", "حرکت محیطی")} description={t("Floating cover, pulsing glow and ambient background effects.", "شناوری کاور، درخشش ضربانی و جلوه‌های محیطی پس‌زمینه.")}>
          <Switch aria-label="Ambient motion" checked={settings.ambient_motion} onCheckedChange={(value) => set("ambient_motion", value)} />
        </SettingLine>
        <SettingLine label={t("Performance mode", "حالت کارایی")} description={t("Limits heavy motion and effects (turns off refraction, halves visualizer frame rate).", "حرکت و افکت‌های سنگین را محدود می‌کند (شکست نور خاموش و نرخ فریم ویژوالایزر نصف می‌شود).")}>
          <Switch aria-label="Performance mode" checked={settings.performance_mode} onCheckedChange={(value) => set("performance_mode", value)} />
        </SettingLine>
        <SettingLine label={t("Page transition", "سبک انتقال صفحه")}>
          <SegmentedControl aria-label="Transition style" value={settings.transition_style} onValueChange={(value) => set("transition_style", value as DesktopSettings["transition_style"])} items={[
            { value: "fade", label: "Fade" }, { value: "slide", label: "Slide" }, { value: "scale", label: "Scale" },
          ]} />
        </SettingLine>
        <SettingLine label={t("Transition duration", "مدت انتقال")}>
          <AppSlider aria-label="Transition duration" min={100} max={1200} step={25} value={settings.transition_ms} onValueChange={(value) => set("transition_ms", value)} />
          <b className="value-label">{settings.transition_ms}ms</b>
        </SettingLine>
      </Surface>

      <Surface>
        <div className="settings-feature-icon"><WandSparkles size={22} /></div>
        <h3>{t("Artwork & visualizer", "کاور و ویژوالایزر")}</h3>
        <SettingLine label={t("Automatic artwork lookup", "جست‌وجوی خودکار کاور")} description={t("Finds the track cover on iTunes automatically.", "جست‌وجوی خودکار جلد آهنگ از iTunes.")}>
          <Switch aria-label="Automatic artwork lookup" checked={settings.auto_artwork_lookup} onCheckedChange={(value) => set("auto_artwork_lookup", value)} />
        </SettingLine>
        <SettingLine label={t("Visualizer source", "منبع ویژوالایزر")}>
          <PickField aria-label="Visualizer source" value={settings.visualizer_source} onValueChange={(value) => set("visualizer_source", value as DesktopSettings["visualizer_source"])} items={[
            { value: "auto", label: t("Follows playback", "هماهنگ با پخش") }, { value: "loopback", label: t("Live input (microphone / Stereo Mix)", "ورودی زنده (میکروفون / Stereo Mix)") },
          ]} />
        </SettingLine>
        <p className="subtle-note">{t("Live input reads a real audio input device. To react to what the PC plays, enable “Stereo Mix” in Windows sound settings and make it the default recording device. The ESP32 plays its own audio, so “Follows playback” animates from play state and the track.", "ورودی زنده یک دستگاه ورودی واقعی صدا را می‌خواند. برای واکنش به صدای پخش‌شده در کامپیوتر، «Stereo Mix» را در تنظیمات صدای ویندوز فعال و پیش‌فرض ضبط کن. ESP32 صدای خودش را پخش می‌کند؛ حالت «هماهنگ با پخش» بر اساس وضعیت پخش و آهنگ انیمیت می‌شود.")}</p>
      </Surface>
    </div>}

    <Dialog
      open={resetOpen}
      onOpenChange={setResetOpen}
      title={t("Reset desktop settings?", "تنظیمات دسکتاپ بازنشانی شود؟")}
      description={t("All desktop appearance settings, including Liquid Glass, return to defaults. The device display layout and firmware are not changed.", "تمام تنظیمات ظاهری دسکتاپ، از جمله Liquid Glass، به مقادیر پیش‌فرض برمی‌گردند. چیدمان نمایشگر دستگاه و Firmware تغییری نمی‌کنند.")}
      actions={<><Button onClick={() => setResetOpen(false)}>{t("Cancel", "انصراف")}</Button><Button destructive variant="filled" onClick={confirmReset}>{t("Reset settings", "بازنشانی تنظیمات")}</Button></>}
    />

    <GlisseLabSheet open={labOpen} onOpenChange={setLabOpen} />
  </div>;
});
