import { useCallback, useEffect, useRef, useState, type CSSProperties, type PropsWithChildren, type ReactNode } from "react";
import { Button, Combobox, Dialog, Glass, Progress, SegmentedControl, Slider, type SliderProps } from "glisse";
import { CheckCircle2, CircleAlert, RadioTower } from "lucide-react";
import { useApp, useAppCore } from "../app/AppContext";
import { useT } from "../lib/i18n";

export function PageHeader({ title, description, actions }: { title: string; description?: string; actions?: ReactNode }) {
  return <div className="page-header"><div><h1>{title}</h1>{description && <p>{description}</p>}</div>{actions && <div className="page-actions">{actions}</div>}</div>;
}

export function Surface({ children, className = "", style, interactive = false }: PropsWithChildren<{ className?: string; style?: CSSProperties; interactive?: boolean }>) {
  const { settings } = useAppCore();
  const respondsToPress = interactive && settings.animations && !settings.performance_mode;
  const glassStyle = {
    borderRadius: 22,
    padding: 20,
    "--lg-blur": `${settings.glass_blur}px`, // Glass sets its own default, so an inherited value never reaches it
    ...style,
  } as CSSProperties;
  // Most panels contain buttons, sliders or fields. They must not receive the
  // parent Glass pointer gesture, or a child press would stretch the whole card.
  return <Glass variant={settings.glass_variant} interactive={respondsToPress} className={`surface ${className}`} style={glassStyle}>{children}</Glass>;
}

export function GlassSurface({ children, className = "", style, interactive = true }: PropsWithChildren<{ className?: string; style?: CSSProperties; interactive?: boolean }>) {
  const { settings } = useAppCore();
  const respondsToPress = interactive && settings.animations && !settings.performance_mode;
  return <Glass variant={settings.glass_variant} interactive={respondsToPress} className={`glass-surface ${className}`} style={{ borderRadius: 22, padding: 18, "--lg-blur": `${settings.glass_blur}px`, ...style } as CSSProperties}>{children}</Glass>;
}

/** Glisse's Slider is an input nested inside its own visual shell. Set dir on the input itself,
 * not only on its parent, so RTL pages still drag from left to right on every platform. */
export function AppSlider({ className = "", ...props }: SliderProps) {
  return <Slider {...props} dir="ltr" className={`ah-glisse-slider ${className}`} />;
}

export function SectionTitle({ title, hint, action }: { title: string; hint?: string; action?: ReactNode }) {
  return <div className="section-title"><div><h2>{title}</h2>{hint && <p>{hint}</p>}</div>{action}</div>;
}

export function Metric({ label, value, note, icon }: { label: string; value: ReactNode; note?: string; icon: ReactNode }) {
  return <GlassSurface className="metric-card"><div className="metric-icon">{icon}</div><div className="metric-label">{label}</div><div className="metric-value">{value}</div>{note && <div className="metric-note">{note}</div>}</GlassSurface>;
}

export function ConnectionBadge() {
  const { connected, connectionMode } = useApp();
  const t = useT();
  const Icon = connected ? CheckCircle2 : CircleAlert;
  return <span className={`connection-badge ${connected ? "is-connected" : "is-disconnected"}`}><Icon size={15} />{connected ? connectionMode === "demo" ? t("Demo connected", "Demo متصل است") : t("Audio Hub connected", "Audio Hub متصل است") : t("Not connected", "متصل نیست")}</span>;
}

export function EmptyState({ title, detail, action }: { title: string; detail: string; action?: ReactNode }) {
  return <div className="empty-state"><RadioTower size={30} /><h3>{title}</h3><p>{detail}</p>{action}</div>;
}

export function LabeledValue({ label, value }: { label: string; value: ReactNode }) {
  return <div className="labeled-value"><span>{label}</span><strong>{value}</strong></div>;
}

export function InlineProgress({ value, label }: { value: number; label: string }) {
  return <div className="inline-progress"><div><span>{label}</span><b>{Math.round(value)}%</b></div><Progress aria-label={label} value={value} max={100} /></div>;
}

/**
 * Glisse draws its sliders, switches and segmented thumbs with left-to-right geometry, and a native
 * range input flips its direction under `dir="rtl"` (drag right -> value goes down). Controls therefore
 * live in an LTR island; only their *text* follows the page language.
 */
export function Ltr({ children, className = "", style }: PropsWithChildren<{ className?: string; style?: CSSProperties }>) {
  return <div dir="ltr" className={`ltr-island ${className}`} style={style}>{children}</div>;
}

export function SettingLine({ label, description, children }: PropsWithChildren<{ label: string; description?: string }>) {
  return <div className="setting-line"><div className="setting-copy"><strong>{label}</strong>{description && <span>{description}</span>}</div><div className="setting-control" dir="ltr">{children}</div></div>;
}

/** A pick-one row (Glisse SegmentedControl) that keeps its geometry correct in RTL pages. */
export function ChoiceRow<T extends string>({ label, value, onValueChange, items, size, disabled }: {
  label: string; value: T; onValueChange: (value: T) => void; items: Array<{ value: T; label: ReactNode }>; size?: "sm" | "md" | "lg"; disabled?: boolean;
}) {
  return <Ltr className={disabled ? "is-disabled" : ""}><div {...(disabled ? { inert: true, "aria-disabled": true } : {})}><SegmentedControl aria-label={label} size={size} value={value} onValueChange={(next) => onValueChange(next as T)} items={items}/></div></Ltr>;
}

/** Destructive confirmation as a Glisse Dialog: one question, two buttons. */
export function ConfirmDialog({ open, onOpenChange, title, description, confirmLabel, cancelLabel, onConfirm }: {
  open: boolean; onOpenChange: (open: boolean) => void; title: string; description?: string; confirmLabel: string; cancelLabel?: string; onConfirm: () => void;
}) {
  const t = useT();
  return <Dialog open={open} onOpenChange={onOpenChange} title={title} description={description}
    actions={<><Button onClick={() => onOpenChange(false)}>{cancelLabel ?? t("Cancel", "انصراف")}</Button><Button destructive onClick={() => { onOpenChange(false); onConfirm(); }}>{confirmLabel}</Button></>}/>;
}

/** A searchable pick-one field (Glisse Combobox) with the same shape as the native Select it replaces.
 * Emptying the text does not clear the value: a setting always has exactly one value. */
export function PickField({ value, onValueChange, items, disabled, "aria-label": label, size }: {
  value: string; onValueChange: (value: string) => void; items: Array<{ value: string; label?: string; disabled?: boolean }>;
  disabled?: boolean; "aria-label": string; size?: "sm" | "md" | "lg";
}) {
  const shown = items.find((item) => item.value === value)?.label ?? value;
  const [text, setText] = useState<string | undefined>(undefined);
  return <div className={`pick-field ${disabled ? "is-disabled" : ""}`} {...(disabled ? { inert: true } : {})}>
    <Combobox aria-label={label} size={size} items={items} value={value} inputValue={text ?? shown}
      onInputValueChange={setText}
      onValueChange={(next) => { setText(undefined); if (next !== null && next !== undefined) onValueChange(next); }}
      onBlur={() => setText(undefined)} />
  </div>;
}

/** Spinner feedback for save-like actions: runs `fn` immediately and keeps `busy` true for `ms`,
 * so a Glisse Button can show its built-in `loading` spinner and ignore double presses. */
export function useBusy(ms = 650) {
  const [busy, setBusy] = useState(false);
  const timer = useRef<number | undefined>(undefined);
  const run = useCallback((fn: () => void) => {
    fn(); setBusy(true);
    window.clearTimeout(timer.current);
    timer.current = window.setTimeout(() => setBusy(false), ms);
  }, [ms]);
  useEffect(() => () => window.clearTimeout(timer.current), []);
  return [busy, run] as const;
}

/** Glass tints by what a button does, so colour tells the action before the label does. */
export const TINT = { info: "#5cc8ee", demo: "#b79cff", ok: "#7fe0b0" } as const;

/** Makes a Glass panel behave as one button: click, Enter and Space. */
export const pressable = (onActivate: () => void) => ({
  role: "button" as const, tabIndex: 0, onClick: onActivate,
  onKeyDown: (event: { key: string; preventDefault: () => void }) => { if (event.key === "Enter" || event.key === " ") { event.preventDefault(); onActivate(); } },
});
