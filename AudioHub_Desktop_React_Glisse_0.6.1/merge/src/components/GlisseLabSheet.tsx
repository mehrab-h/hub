import { useEffect, useRef, useState, type CSSProperties } from "react";
import {
  Activity, Check, ChevronDown, CircleHelp, Copy, MoreHorizontal, Palette,
  Play, Search, Settings2, SlidersHorizontal, Sparkles, X,
} from "lucide-react";
import {
  Button, Checkbox, Combobox, ContextMenu, Dialog, Glass, Menu, Modal,
  Progress, RadioGroup, SearchField, SegmentedControl, Select,
  Spinner, Stepper, Switch, TabBar, Toolbar, ToolbarTitle,
} from "glisse";
import { useApp } from "../app/AppContext";
import { useT } from "../lib/i18n";
import { AppSlider } from "./ui";

type LabTab = "controls" | "surfaces" | "overlays";

export function GlisseLabSheet({ open, onOpenChange }: { open: boolean; onOpenChange: (open: boolean) => void }) {
  const { settings } = useApp();
  const t = useT();
  const [tab, setTab] = useState<LabTab>("controls");
  const [switchOn, setSwitchOn] = useState(true);
  const [checkOn, setCheckOn] = useState(true);
  const [sliderValue, setSliderValue] = useState(64);
  const [segment, setSegment] = useState("glass");
  const [tabChoice, setTabChoice] = useState("player");
  const [selectChoice, setSelectChoice] = useState("regular");
  const [comboChoice, setComboChoice] = useState<string | null>("Liquid Glass");
  const [search, setSearch] = useState("");
  const [stepperValue, setStepperValue] = useState(3);
  const [radioChoice, setRadioChoice] = useState("auto");
  const [busy, setBusy] = useState(false);
  const [progress, setProgress] = useState(68);
  const [dialogOpen, setDialogOpen] = useState(false);
  const [modalOpen, setModalOpen] = useState(false);
  const [message, setMessage] = useState(t("Controls are ready to try.", "کنترل‌ها آمادهٔ آزمایش هستند."));
  const actionTimer = useRef<number | null>(null);

  useEffect(() => () => {
    if (actionTimer.current !== null) window.clearTimeout(actionTimer.current);
  }, []);

  const runSampleAction = () => {
    if (actionTimer.current !== null) window.clearTimeout(actionTimer.current);
    setBusy(true);
    setMessage(t("Glisse Button is running the sample action…", "Glisse Button در حال اجرای عملیات نمونه است…"));
    actionTimer.current = window.setTimeout(() => {
      actionTimer.current = null;
      setBusy(false);
      setProgress((value) => value >= 100 ? 16 : Math.min(100, value + 16));
      setMessage(t("The sample action finished successfully.", "عملیات نمونه با موفقیت تمام شد."));
    }, 850);
  };

  const resetDemo = () => {
    if (actionTimer.current !== null) window.clearTimeout(actionTimer.current);
    actionTimer.current = null;
    setSwitchOn(true);
    setCheckOn(true);
    setSliderValue(64);
    setSegment("glass");
    setTabChoice("player");
    setSelectChoice("regular");
    setComboChoice("Liquid Glass");
    setSearch("");
    setStepperValue(3);
    setRadioChoice("auto");
    setProgress(68);
    setBusy(false);
    setMessage(t("Examples were reset to their initial state.", "نمونه‌ها به حالت اولیه برگشتند."));
  };

  return <Modal
    className="glisse-lab-modal"
    title={t("Glisse Playground", "زمین بازی Glisse")}
    open={open}
    onOpenChange={onOpenChange}
    action={<Button size="sm" onClick={resetDemo}>{t("Reset demo", "بازنشانی نمونه")}</Button>}
  >
    <div className="glisse-lab-content" dir="ltr">
      <Toolbar aria-label="Glisse playground toolbar" items={[
        [
          { label: t("Controls", "کنترل‌ها"), icon: <SlidersHorizontal />, onSelect: () => setTab("controls"), pressed: tab === "controls" },
          { label: t("Surfaces", "سطوح"), icon: <Palette />, onSelect: () => setTab("surfaces"), pressed: tab === "surfaces" },
          { label: t("Overlays", "پنجره‌های رویی"), icon: <Copy />, onSelect: () => setTab("overlays"), pressed: tab === "overlays" },
        ],
        "spacer",
        <ToolbarTitle title={t("Component lab", "آزمایشگاه کامپوننت")} subtitle={t("Interactive examples · Glisse 1.0.2", "نمونه‌های تعاملی · Glisse 1.0.2")} />,
        <Menu aria-label="Playground actions" icon={<MoreHorizontal />} items={[
          { label: t("Reset all examples", "بازنشانی همهٔ نمونه‌ها"), icon: <X />, onSelect: resetDemo },
          "separator",
          { label: t("About Glisse components", "دربارهٔ کامپوننت‌های Glisse"), icon: <CircleHelp />, onSelect: () => setModalOpen(true) },
        ]} />,
      ]} />

      <TabBar
        aria-label="Playground sections"
        value={tab}
        onValueChange={(value) => setTab(value as LabTab)}
        items={[
          { value: "controls", label: t("Controls", "کنترل‌ها"), icon: <SlidersHorizontal /> },
          { value: "surfaces", label: t("Glass & menus", "شیشه و منوها"), icon: <Sparkles /> },
          { value: "overlays", label: t("Dialogs & sheets", "دیالوگ‌ها و شیت‌ها"), icon: <Copy /> },
        ]}
      />

      {tab === "controls" && <div className="glisse-lab-grid">
        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>{t("Buttons", "دکمه‌ها")}</strong><small>{t("Primary, glass, destructive and loading states", "حالت‌های اصلی، شیشه‌ای، مخرب و در حال بارگذاری")}</small></div><Activity size={17}/></div>
          <div className="glisse-lab-row">
            <Button variant="filled" icon={<Play />} onClick={runSampleAction} loading={busy}>{t("Run sample", "اجرای نمونه")}</Button>
            <Button icon={<Settings2 />} onClick={() => setMessage(t("Glass button pressed.", "دکمهٔ شیشه‌ای فشرده شد."))}>{t("Glass", "شیشه‌ای")}</Button>
            <Button destructive onClick={() => setMessage(t("The destructive style is for display only.", "حالت destructive فقط نمایشی است."))}>{t("Destructive", "مخرب")}</Button>
          </div>
          <p className="glisse-lab-note">{message}</p>
        </section>

        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>{t("Switch & checkbox", "Switch و Checkbox")}</strong><small>{t("Switch is green when on and gray when off", "Switch روشن سبز و خاموش خاکستری")}</small></div><Check size={17}/></div>
          <label className="glisse-lab-setting"><span><b>{t("Enable feature", "فعال‌سازی ویژگی")}</b><small>Glisse Switch</small></span><Switch aria-label="Enable feature" checked={switchOn} onCheckedChange={setSwitchOn}/></label>
          <label className="glisse-lab-setting"><span><b>{t("Remember choice", "به خاطر سپردن انتخاب")}</b><small>Glisse Checkbox</small></span><Checkbox checked={checkOn} onCheckedChange={setCheckOn}/></label>
        </section>

        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>Slider</strong><small>{t("Drag the thumb left and right", "دستگیره را به چپ و راست بکش")}</small></div><span className="glisse-lab-value">{sliderValue}%</span></div>
          <AppSlider aria-label="Glisse playground slider" min={0} max={100} value={sliderValue} onValueChange={setSliderValue}/>
          <div className="glisse-lab-row glisse-lab-between"><span>0</span><span>100</span></div>
        </section>

        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>{t("Segmented control", "کنترل بخش‌بندی‌شده")}</strong><small>{t("A few choices, one selected", "چند گزینه، یکی انتخاب‌شده")}</small></div><ChevronDown size={17}/></div>
          <SegmentedControl aria-label="Glass style sample" value={segment} onValueChange={setSegment} items={[
            { value: "glass", label: t("Glass", "شیشه‌ای") }, { value: "clear", label: t("Clear", "شفاف") }, { value: "solid", label: t("Solid", "یکدست") },
          ]}/>
          <div className="glisse-lab-row glisse-lab-tab-sample">
            <TabBar aria-label="Mini navigation sample" value={tabChoice} onValueChange={setTabChoice} items={[
              { value: "player", label: t("Player", "پلیر"), icon: <Play/> }, { value: "visual", label: t("Visual", "تصویری"), icon: <Activity/> },
            ]}/>
          </div>
        </section>

        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>{t("Select & Combobox", "Select و Combobox")}</strong><small>{t("Native choice and type-to-filter picker", "انتخاب بومی و انتخابگر با فیلتر تایپی")}</small></div><Search size={17}/></div>
          <Select aria-label="Glass variant sample" value={selectChoice} onValueChange={setSelectChoice} items={[
            { value: "regular", label: t("Regular", "معمولی") }, { value: "clear", label: t("Clear", "شفاف") },
          ]}/>
          <Combobox aria-label="Component picker" placeholder={t("Search a component…", "جست‌وجوی کامپوننت…")} value={comboChoice} onValueChange={setComboChoice} items={[
            { value: "Liquid Glass" }, { value: "Button" }, { value: "Switch" }, { value: "Slider" }, { value: "SearchField" },
            { value: "SegmentedControl" }, { value: "TabBar" }, { value: "Toolbar" }, { value: "Sheet" },
          ]} empty={t("No component found", "کامپوننتی پیدا نشد")}/>
        </section>

        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>SearchField</strong><small>{t("Search control with native clear affordance", "کنترل جست‌وجو با دکمهٔ پاک‌کردن بومی")}</small></div><Search size={17}/></div>
          <SearchField aria-label="Search the component lab" placeholder={t("Search in this playground…", "جست‌وجو در این زمین بازی…")} value={search} onValueChange={setSearch}/>
          <p className="glisse-lab-note">{search ? t(`Search: ${search}`, `جست‌وجو: ${search}`) : t("Enter a search term.", "عبارت جست‌وجو را وارد کن.")}</p>
        </section>

        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>{t("RadioGroup & Stepper", "RadioGroup و Stepper")}</strong><small>{t("Compact options and numeric steps", "گزینه‌های فشرده و گام‌های عددی")}</small></div><Settings2 size={17}/></div>
          <RadioGroup aria-label="Visualizer preference" orientation="horizontal" value={radioChoice} onValueChange={setRadioChoice} items={[
            { value: "auto", label: t("Auto", "خودکار") }, { value: "manual", label: t("Manual", "دستی") },
          ]}/>
          <div className="glisse-lab-row glisse-lab-stepper"><Stepper aria-label="Sample quantity" min={0} max={10} value={stepperValue} onValueChange={setStepperValue}/><b>{stepperValue}</b></div>
        </section>

        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>{t("Progress & Spinner", "Progress و Spinner")}</strong><small>{t("Determinate and indeterminate states", "حالت‌های معین و نامعین")}</small></div><Spinner aria-label="Sample activity" size="sm"/></div>
          <Progress aria-label="Sample progress" value={progress} max={100}/>
          <div className="glisse-lab-row glisse-lab-between"><span>{t(`${progress}% completed`, `${progress}٪ تکمیل شد`)}</span><Button size="sm" onClick={() => setProgress((value) => value >= 100 ? 0 : Math.min(100, value + 10))}>{t("Advance", "پیشروی")}</Button></div>
        </section>
      </div>}

      {tab === "surfaces" && <div className="glisse-lab-grid">
        <section className="glisse-lab-card glisse-lab-wide">
          <div className="glisse-lab-card-head"><div><strong>{t("Interactive Glass", "شیشهٔ تعاملی")}</strong><small>{t("Move or drag over the glass to feel its material response", "روی شیشه حرکت کن یا بکش تا واکنش متریال را ببینی")}</small></div><Sparkles size={18}/></div>
          <div className="glisse-material-stage">
            <div className="glisse-material-backdrop" data-glisse-backdrop="">
              <span className="glisse-orb glisse-orb-one"/><span className="glisse-orb glisse-orb-two"/><span className="glisse-orb glisse-orb-three"/>
            </div>
            <Glass className="glisse-material-card" interactive variant={settings.glass_variant} style={{ borderRadius: 28, padding: 24, "--lg-press-stretch": settings.glass_press_stretch } as CSSProperties}>
              <Sparkles size={28}/><strong>Liquid Glass</strong><span>{t("Grab and drag this surface. The material should react under the pointer.", "این سطح را بگیر و بکش. متریال باید زیر اشاره‌گر واکنش نشان دهد.")}</span>
            </Glass>
          </div>
          <p className="glisse-lab-note">{t(`Press stretch: ${settings.glass_press_stretch === "normal" ? "enabled for glass surfaces" : "disabled"}. Buttons are configured independently to avoid unwanted shifting.`, `Press stretch: ${settings.glass_press_stretch === "normal" ? "فعال برای سطوح شیشه‌ای" : "غیرفعال"}. دکمه‌ها برای جلوگیری از جابه‌جایی ناخواسته مستقل تنظیم شده‌اند.`)}</p>
        </section>
        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>{t("Menu", "منو")}</strong><small>{t("Grows out of its trigger", "از دکمهٔ فعال‌ساز باز می‌شود")}</small></div><MoreHorizontal size={17}/></div>
          <div className="glisse-lab-row"><Menu aria-label="Sample actions menu" items={[
            { label: t("Play sample", "پخش نمونه"), icon: <Play />, onSelect: () => setMessage(t("Play sample selected", "پخش نمونه انتخاب شد")) },
            { label: t("Component details", "جزئیات کامپوننت"), icon: <CircleHelp />, onSelect: () => setModalOpen(true) },
            "separator",
            { label: t("Reset playground", "بازنشانی زمین بازی"), icon: <X />, onSelect: resetDemo },
          ]}/><span className="glisse-lab-note">{t("Open the menu and pick one of the options.", "منو را باز کن و یکی از گزینه‌ها را انتخاب کن.")}</span></div>
        </section>
        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>ContextMenu</strong><small>{t("Right-click the sample surface", "روی سطح نمونه راست‌کلیک کن")}</small></div><MoreHorizontal size={17}/></div>
          <ContextMenu aria-label="Artwork sample context menu" items={[
            { label: t("Mark as favourite", "افزودن به علاقه‌مندی‌ها"), onSelect: () => setMessage(t("The sample was added to favourites.", "نمونه به علاقه‌مندی‌ها اضافه شد.")) },
            { label: t("Show details", "نمایش جزئیات"), onSelect: () => setModalOpen(true) },
          ]}>
            <div className="glisse-context-target"><Palette size={22}/><span>{t("Right-click here", "اینجا راست‌کلیک کن")}</span></div>
          </ContextMenu>
        </section>
      </div>}

      {tab === "overlays" && <div className="glisse-lab-grid">
        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>Dialog</strong><small>{t("One question or confirmation", "یک پرسش یا تأیید")}</small></div><CircleHelp size={17}/></div>
          <p className="glisse-lab-note">{t("Dialog is used for a short question or to confirm an action.", "برای سؤال کوتاه یا تأیید یک عملیات از Dialog استفاده می‌شود.")}</p>
          <Button onClick={() => setDialogOpen(true)}>{t("Open Dialog", "باز کردن Dialog")}</Button>
        </section>
        <section className="glisse-lab-card">
          <div className="glisse-lab-card-head"><div><strong>Modal</strong><small>{t("Panel or form with a clear title and footer", "پنل یا فرم با عنوان و پاورقی مشخص")}</small></div><Copy size={17}/></div>
          <p className="glisse-lab-note">{t("Modal suits larger panels and settings forms.", "Modal برای پنل‌های بزرگ‌تر و فرم‌های تنظیمات مناسب است.")}</p>
          <Button onClick={() => setModalOpen(true)}>{t("Open Modal", "باز کردن Modal")}</Button>
        </section>
        <section className="glisse-lab-card glisse-lab-wide">
          <div className="glisse-lab-card-head"><div><strong>Sheet</strong><small>{t("This component playground itself is a draggable sheet", "همین زمین بازی کامپوننت یک Sheet قابل کشیدن است")}</small></div><Activity size={17}/></div>
          <p className="glisse-lab-note">{t("Grab the current panel by its top handle and move it between heights, or drag it down to close.", "پنل فعلی را از دستگیرهٔ بالایی بگیر و بین ارتفاع‌های مختلف جابه‌جا کن یا به پایین بکش تا بسته شود.")}</p>
          <Progress aria-label="Current sample progress" value={progress} max={100}/>
        </section>
      </div>}
    </div>

    <Dialog
      open={dialogOpen}
      onOpenChange={setDialogOpen}
      title={t("Run this sample action?", "این عملیات نمونه اجرا شود؟")}
      description={t("This window only demonstrates Dialog behavior and does not change any real Audio Hub settings.", "این پنجره فقط رفتار Dialog را نمایش می‌دهد و تغییری در تنظیمات واقعی Audio Hub ایجاد نمی‌کند.")}
      actions={<><Button onClick={() => setDialogOpen(false)}>{t("Cancel", "انصراف")}</Button><Button variant="filled" onClick={() => { setDialogOpen(false); setMessage(t("Dialog action confirmed.", "عملیات Dialog تأیید شد.")); }}>{t("Confirm", "تأیید")}</Button></>}
    />

    <Modal
      open={modalOpen}
      onOpenChange={setModalOpen}
      title={t("Glisse components", "کامپوننت‌های Glisse")}
      size="md"
      footer={<Button variant="filled" onClick={() => setModalOpen(false)}>{t("Done", "تمام")}</Button>}
    >
      <div className="glisse-modal-copy">
        <p>{t("Glisse is a Liquid Glass component set. Each control has its own state and events; these examples use controlled state.", "Glisse یک مجموعه کامپوننت Liquid Glass است. هر کنترل state و رویداد مختص خودش را دارد؛ این نمونه‌ها با state کنترل‌شده پیاده شده‌اند.")}</p>
        <p>{t("Material settings in the Liquid Glass tab apply to the app surfaces. Buttons have their own elasticity so they do not jump when pressed.", "تنظیمات متریال در تب Liquid Glass روی سطوح برنامه اعمال می‌شوند. دکمه‌ها کشسانی جداگانه دارند تا هنگام فشردن پرش نکنند.")}</p>
      </div>
    </Modal>
  </Modal>;
}
