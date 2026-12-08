import { memo, useMemo, useRef, useState, type KeyboardEvent, type PointerEvent } from "react";
import { ArrowDown, ArrowUp, Copy, Grid3X3, Redo2, Save, Trash2, Undo2 } from "lucide-react";
import { Button, ContextMenu, Glass, Input, Switch } from "glisse";
import { useAppCore } from "../app/AppContext";
import type { LayoutElement } from "../app/types";
import { initialLayout } from "../app/types";
import { useT } from "../lib/i18n";
import { AppSlider, ChoiceRow, ConfirmDialog, PageHeader, PickField, SettingLine, Surface, pressable, useBusy } from "../components/ui";

const SCREEN_W = 320; const SCREEN_H = 240; const GRID_OPTIONS = [4, 8, 10, 16];
const RESIZE_HANDLES = ["tl", "t", "tr", "l", "r", "bl", "b", "br"] as const;
type ResizeHandle = typeof RESIZE_HANDLES[number];
const widgetSizes: Record<LayoutElement["kind"], [number, number]> = {
  cover: [96, 96], title: [190, 26], artist: [190, 20], progress: [280, 10], clock: [90, 28], volume: [80, 20],
  visualizer: [140, 44], status: [96, 20], rgb: [70, 16], custom: [100, 28], shape: [80, 40],
};
const newId = () => `el-${Date.now()}-${Math.floor(Math.random() * 100000)}`;
const clone = (items: LayoutElement[]) => items.map((item) => ({ ...item }));
function clampElement(item: LayoutElement): LayoutElement {
  const width = Math.max(12, Math.min(SCREEN_W, item.width));
  const height = Math.max(8, Math.min(SCREEN_H, item.height));
  return { ...item, width, height, x: Math.max(0, Math.min(SCREEN_W - width, item.x)), y: Math.max(0, Math.min(SCREEN_H - height, item.y)), z: Math.max(-1000, Math.min(1000, item.z)), opacity: Math.max(0, Math.min(100, item.opacity)), font_size: Math.max(5, Math.min(48, item.font_size)), rotation: Math.max(-180, Math.min(180, item.rotation)), border_radius: Math.max(0, Math.min(40, item.border_radius)) };
}

export const DesignerPage = memo(function DesignerPage() {
  const { layout, setLayout, layoutProfiles, saveProfile, loadProfile, deleteProfile } = useAppCore();
  const t = useT();
  const [selectedId, setSelectedId] = useState(layout[0]?.id || "");
  const [gridEnabled, setGridEnabled] = useState(true);
  const [gridSize, setGridSize] = useState(8);
  const [profileName, setProfileName] = useState("Default");
  const [newProfileName, setNewProfileName] = useState("My layout");
  const [undoStack, setUndoStack] = useState<LayoutElement[][]>([]);
  const [redoStack, setRedoStack] = useState<LayoutElement[][]>([]);
  const canvasRef = useRef<HTMLDivElement>(null);
  const dragRef = useRef<{ id: string; mode: "move" | "resize"; handle?: ResizeHandle; startX: number; startY: number; original: LayoutElement; recorded: boolean } | null>(null);
  const [confirmDelete, setConfirmDelete] = useState(false);
  const propertyTimer = useRef<number | null>(null);
  const propertyEditOpen = useRef(false);
  const selected = layout.find((item) => item.id === selectedId) || null;
  const profiles = useMemo(() => Object.keys(layoutProfiles).sort((a, b) => a.localeCompare(b)), [layoutProfiles]);

  const checkpoint = () => { setUndoStack((history) => [...history.slice(-99), clone(layout)]); setRedoStack([]); };
  const updateOne = (id: string, changes: Partial<LayoutElement>) => setLayout(layout.map((item) => item.id === id ? clampElement({ ...item, ...changes }) : item));
  const updateProperty = (id: string, changes: Partial<LayoutElement>) => {
    if (!propertyEditOpen.current) { checkpoint(); propertyEditOpen.current = true; }
    if (propertyTimer.current !== null) window.clearTimeout(propertyTimer.current);
    propertyTimer.current = window.setTimeout(() => { propertyEditOpen.current = false; propertyTimer.current = null; }, 450);
    updateOne(id, changes);
  };
  const addElement = (kind: LayoutElement["kind"]) => {
    if (layout.length >= 48) return;
    checkpoint();
    const [width, height] = widgetSizes[kind];
    const n = layout.length;
    const item: LayoutElement = { id: newId(), kind, title: kind.charAt(0).toUpperCase() + kind.slice(1), x: 20 + (n * 12) % 120, y: 20 + (n * 10) % 100, width, height, color: kind === "shape" ? "#24516a" : "#2c8eac", visible: true, z: n + 1, opacity: 100, font_size: kind === "title" ? 16 : 10, rotation: 0, border_radius: 5, text_color: "#f0fbff", align: "center", text: "" };
    setLayout([...layout, clampElement(item)]); setSelectedId(item.id);
  };
  const removeSelected = () => { if (!selected) return; checkpoint(); setLayout(layout.filter((item) => item.id !== selected.id)); setSelectedId(layout.find((item) => item.id !== selected.id)?.id || ""); };
  const duplicateSelected = () => { if (!selected || layout.length >= 48) return; checkpoint(); const copy = clampElement({ ...selected, id: newId(), title: `${selected.title} copy`, x: selected.x + 10, y: selected.y + 10, z: layout.length }); setLayout([...layout, copy]); setSelectedId(copy.id); };
  const moveLayer = (delta: number) => {
    if (!selected) return; const index = layout.findIndex((item) => item.id === selected.id); const next = index + delta;
    if (next < 0 || next >= layout.length) return;
    checkpoint(); const copy = clone(layout); [copy[index], copy[next]] = [copy[next], copy[index]]; setLayout(copy.map((item, i) => ({ ...item, z: i })));
  };
  const undo = () => { if (!undoStack.length) return; setRedoStack((stack) => [...stack, clone(layout)]); setLayout(clone(undoStack[undoStack.length - 1])); setUndoStack((stack) => stack.slice(0, -1)); };
  const redo = () => { if (!redoStack.length) return; setUndoStack((stack) => [...stack, clone(layout)]); setLayout(clone(redoStack[redoStack.length - 1])); setRedoStack((stack) => stack.slice(0, -1)); };
  const coordinate = (event: PointerEvent<HTMLElement>) => {
    const bounds = canvasRef.current?.getBoundingClientRect();
    if (!bounds) return { x: 0, y: 0 };
    return { x: (event.clientX - bounds.left) * SCREEN_W / bounds.width, y: (event.clientY - bounds.top) * SCREEN_H / bounds.height };
  };
  const startDrag = (event: PointerEvent<HTMLElement>, item: LayoutElement, mode: "move" | "resize", handle?: ResizeHandle) => {
    event.stopPropagation();
    setSelectedId(item.id);
    if (event.button !== 0) return;                  // right-click only selects (the context menu takes over)
    event.preventDefault();
    const point = coordinate(event);
    dragRef.current = { id: item.id, mode, handle, startX: point.x, startY: point.y, original: { ...item }, recorded: false };
    event.currentTarget.setPointerCapture(event.pointerId);
  };
  const moveDrag = (event: PointerEvent<HTMLDivElement>) => {
    if (!dragRef.current) return;
    const drag = dragRef.current; const point = coordinate(event);
    const dx = point.x - drag.startX; const dy = point.y - drag.startY;
    if (!drag.recorded) {                            // one undo step per drag, and none for a plain click
      if (Math.abs(dx) < 0.5 && Math.abs(dy) < 0.5) return;
      checkpoint(); drag.recorded = true;
    }
    const snap = (value: number) => gridEnabled ? Math.round(value / gridSize) * gridSize : Math.round(value);
    if (drag.mode === "move") {
      updateOne(drag.id, { x: snap(drag.original.x + dx), y: snap(drag.original.y + dy) });
    } else {
      const handle = drag.handle || "br";
      let left = drag.original.x; let top = drag.original.y;
      let right = drag.original.x + drag.original.width; let bottom = drag.original.y + drag.original.height;
      if (handle.includes("l")) left = Math.max(0, Math.min(right - 12, snap(drag.original.x + dx)));
      if (handle.includes("r")) right = Math.min(SCREEN_W, Math.max(left + 12, snap(drag.original.x + drag.original.width + dx)));
      if (handle.includes("t")) top = Math.max(0, Math.min(bottom - 8, snap(drag.original.y + dy)));
      if (handle.includes("b")) bottom = Math.min(SCREEN_H, Math.max(top + 8, snap(drag.original.y + drag.original.height + dy)));
      updateOne(drag.id, { x: left, y: top, width: right - left, height: bottom - top });
    }
  };
  const stopDrag = () => { dragRef.current = null; };
  const nudge = (event: KeyboardEvent<HTMLDivElement>) => {
    if (!selected) return;
    const step = event.shiftKey ? (gridEnabled ? gridSize : 10) : 1;
    const moves: Record<string, [number, number]> = { ArrowLeft: [-step, 0], ArrowRight: [step, 0], ArrowUp: [0, -step], ArrowDown: [0, step] };
    if (moves[event.key]) { event.preventDefault(); const [dx, dy] = moves[event.key]; updateProperty(selected.id, { x: selected.x + dx, y: selected.y + dy }); }
    else if (event.key === "Delete" || event.key === "Backspace") { event.preventDefault(); removeSelected(); }
    else if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === "z") { event.preventDefault(); if (event.shiftKey) redo(); else undo(); }
    else if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === "d") { event.preventDefault(); duplicateSelected(); }
  };
  const menuItems = selected ? [
    { label: t("Duplicate", "تکثیر"), onSelect: duplicateSelected },
    "separator" as const,
    { label: t("Bring forward", "جلو آوردن"), onSelect: () => moveLayer(1) },
    { label: t("Send backward", "به عقب بردن"), onSelect: () => moveLayer(-1) },
    "separator" as const,
    { label: t("Delete", "حذف"), destructive: true, onSelect: removeSelected },
  ] : [{ label: t("Select an element first", "ابتدا یک عنصر انتخاب کن"), disabled: true }];
  const [saving, runSave] = useBusy();
  const saveNamedProfile = () => runSave(() => { const name = newProfileName.trim().slice(0, 40) || profileName; saveProfile(name, layout); setProfileName(name); setNewProfileName(""); });

  return <div className="page-stack designer-page">
    <ConfirmDialog open={confirmDelete} onOpenChange={setConfirmDelete} title={t(`Delete profile “${profileName}”?`, `پروفایل «${profileName}» حذف شود؟`)} description={t("The saved layout profile is removed from this computer. The layout on screen stays.", "پروفایل چیدمان ذخیره‌شده از این رایانه حذف می‌شود. چیدمان روی صفحه می‌ماند.")} confirmLabel={t("Delete", "حذف")} onConfirm={() => { deleteProfile(profileName); setProfileName("Default"); }}/>
    <PageHeader title={t("Device Display Designer", "طراح نمایشگر دستگاه")} description={t("Local design and preview for the ST7789 display at 320×240 resolution", "طراحی محلی و Preview برای نمایشگر ST7789 با رزولوشن 320×240")} actions={<div className="toolbar-actions"><Button icon={<Undo2/>} aria-label="Undo" disabled={!undoStack.length} onClick={undo}/><Button icon={<Redo2/>} aria-label="Redo" disabled={!redoStack.length} onClick={redo}/><Button variant="filled" icon={<Save/>} loading={saving} onClick={saveNamedProfile}>{t("Save profile", "ذخیره پروفایل")}</Button></div>} />
    <div className="designer-grid">
      <Surface className="designer-canvas-panel"><div className="designer-topbar"><div><strong>{t("Device preview", "پیش‌نمایش دستگاه")}</strong><small>{t("320 × 240 · Landscape · Preview only", "320 × 240 · افقی · فقط پیش‌نمایش")}</small></div><div className="canvas-tools"><label><Switch aria-label="Show grid" checked={gridEnabled} onCheckedChange={setGridEnabled}/> {t("Grid", "شبکه")}</label><PickField aria-label="Grid size" value={String(gridSize)} onValueChange={(v) => setGridSize(Number(v))} items={GRID_OPTIONS.map((value) => ({ value: String(value), label: t(`${value} px`, `${value} پیکسل`) }))}/></div></div>
        <div className="device-canvas-wrap"><ContextMenu aria-label="Element actions" items={menuItems} style={{ width: "100%", display: "flex", justifyContent: "center" }}><div className="device-canvas" ref={canvasRef} tabIndex={0} aria-label="Device display canvas. Arrow keys move the selected element, Shift moves by the grid, Delete removes it." onKeyDown={nudge} onPointerMove={moveDrag} onPointerUp={stopDrag} onPointerCancel={stopDrag} onClick={() => setSelectedId("")}>
          {gridEnabled && <div className="canvas-grid" style={{ backgroundSize: `${gridSize / SCREEN_W * 100}% ${gridSize / SCREEN_H * 100}%` }} />}
          {layout.filter((item) => item.visible).sort((a, b) => a.z - b.z).map((item) => <div key={item.id} className={`device-element ${selectedId === item.id ? "is-selected" : ""}`} style={{ left: `${item.x / SCREEN_W * 100}%`, top: `${item.y / SCREEN_H * 100}%`, width: `${item.width / SCREEN_W * 100}%`, height: `${item.height / SCREEN_H * 100}%`, zIndex: item.z + 2, backgroundColor: item.color, color: item.text_color, opacity: item.opacity / 100, borderRadius: item.border_radius, fontSize: `${item.font_size / SCREEN_W * 100}cqw`, transform: `rotate(${item.rotation}deg)`, textAlign: item.align }} onPointerDown={(event) => startDrag(event, item, "move")} onClick={(event) => { event.stopPropagation(); setSelectedId(item.id); }}>
            {item.kind === "cover" ? <div className="element-cover-placeholder">♪</div> : item.kind === "progress" ? <div className="element-progress"><span/></div> : item.kind === "visualizer" ? <div className="element-bars">{Array.from({ length: 11 }, (_, i) => <i key={i} style={{ height: `${25 + (i * 17 % 70)}%` }}/>)}</div> : item.kind === "clock" ? "12:45" : item.kind === "volume" ? "VOL 72" : item.kind === "status" ? "BT CONNECTED" : item.kind === "rgb" ? "RGB ON" : item.text || item.title}
            {selectedId === item.id && Math.abs(item.rotation) < 0.01 && RESIZE_HANDLES.map((handle) => <button key={handle} className={`resize-handle resize-${handle}`} aria-label={`Resize ${item.title} ${handle}`} onPointerDown={(event) => startDrag(event, item, "resize", handle)} onClick={(event) => event.stopPropagation()}/>)}
          </div>)}
        </div></ContextMenu></div>
        <div className="designer-footer"><span>{t(`${layout.length} / 48 elements`, `${layout.length} / 48 عنصر`)}</span><span>{gridEnabled ? t(`Grid snap: ${gridSize}px horizontal + vertical`, `چسبیدن به شبکه: ${gridSize} پیکسل افقی و عمودی`) : t("Grid snap: Off", "چسبیدن به شبکه: خاموش")}</span><span>{t("Preview does not write to device", "پیش‌نمایش روی دستگاه نوشته نمی‌شود")}</span></div>
      </Surface>
      <div className="designer-tools-column">
        <Surface><h3>{t("Add element", "افزودن عنصر")}</h3><div className="add-element-grid">{(Object.keys(widgetSizes) as LayoutElement["kind"][]).map((kind) => <Button key={kind} size="sm" onClick={() => addElement(kind)}>{kind}</Button>)}</div></Surface>
        <Surface><h3>{t("Layers", "لایه‌ها")}</h3><div className="layers-list">{[...layout].sort((a, b) => b.z - a.z).map((item) => <Glass interactive key={item.id} className={selectedId === item.id ? "layer-row active" : "layer-row"} {...pressable(() => setSelectedId(item.id))}><span className="layer-color" style={{ background: item.color }}/><span>{item.title}</span><small>{item.kind}</small></Glass>)}</div><div className="layer-actions"><Button size="sm" icon={<ArrowUp/>} aria-label="Move layer up" disabled={!selected} onClick={() => moveLayer(1)}/><Button size="sm" icon={<ArrowDown/>} aria-label="Move layer down" disabled={!selected} onClick={() => moveLayer(-1)}/><Button size="sm" icon={<Copy/>} aria-label="Duplicate" disabled={!selected} onClick={duplicateSelected}/><Button size="sm" destructive icon={<Trash2/>} aria-label="Delete" disabled={!selected} onClick={removeSelected}/></div></Surface>
        {selected && <Surface><h3>{t("Selected element", "عنصر انتخاب‌شده")}</h3><div className="property-form">
          <label>{t("Title", "عنوان")}<Input aria-label="Element title" value={selected.title} onValueChange={(value) => updateProperty(selected.id, { title: value })}/></label>
          <label>{t("Text", "متن")}<Input aria-label="Element text" value={selected.text} onValueChange={(value) => updateProperty(selected.id, { text: value })}/></label>
          <SettingLine label={t("X position", "موقعیت X")}><AppSlider aria-label={t("X position", "موقعیت X")} min={0} max={Math.max(0, SCREEN_W - selected.width)} value={selected.x} onValueChange={(value) => updateProperty(selected.id, { x: gridEnabled ? Math.round(value / gridSize) * gridSize : value })}/><b className="value-label">{Math.round(selected.x)}</b></SettingLine>
          <SettingLine label={t("Y position", "موقعیت Y")}><AppSlider aria-label={t("Y position", "موقعیت Y")} min={0} max={Math.max(0, SCREEN_H - selected.height)} value={selected.y} onValueChange={(value) => updateProperty(selected.id, { y: gridEnabled ? Math.round(value / gridSize) * gridSize : value })}/><b className="value-label">{Math.round(selected.y)}</b></SettingLine>
          <SettingLine label={t("Width", "عرض")}><AppSlider aria-label="Element width" min={12} max={SCREEN_W} value={selected.width} onValueChange={(value) => updateProperty(selected.id, { width: value })}/><b className="value-label">{Math.round(selected.width)}</b></SettingLine>
          <SettingLine label={t("Height", "ارتفاع")}><AppSlider aria-label="Element height" min={8} max={SCREEN_H} value={selected.height} onValueChange={(value) => updateProperty(selected.id, { height: value })}/><b className="value-label">{Math.round(selected.height)}</b></SettingLine>
          <SettingLine label={t("Opacity", "شفافیت")}><AppSlider aria-label="Element opacity" min={0} max={100} value={selected.opacity} onValueChange={(value) => updateProperty(selected.id, { opacity: value })}/><b className="value-label">{selected.opacity}%</b></SettingLine>
          <SettingLine label={t("Font size", "اندازهٔ قلم")}><AppSlider aria-label="Element font size" min={5} max={48} value={selected.font_size} onValueChange={(value) => updateProperty(selected.id, { font_size: value })}/><b className="value-label">{selected.font_size}px</b></SettingLine>
          <SettingLine label={t("Rotation", "چرخش")}><AppSlider aria-label="Element rotation" min={-180} max={180} value={selected.rotation} onValueChange={(value) => updateProperty(selected.id, { rotation: value })}/><b className="value-label">{selected.rotation}°</b></SettingLine>
          <SettingLine label={t("Corner radius", "گردی گوشه")}><AppSlider aria-label="Element corner radius" min={0} max={40} value={selected.border_radius} onValueChange={(value) => updateProperty(selected.id, { border_radius: value })}/><b className="value-label">{selected.border_radius}</b></SettingLine>
          <SettingLine label={t("Text alignment", "تراز متن")}><ChoiceRow label={t("Text alignment", "تراز متن")} size="sm" value={selected.align} onValueChange={(value) => updateProperty(selected.id, { align: value })} items={[{ value: "left", label: t("Left", "چپ") }, { value: "center", label: t("Center", "وسط") }, { value: "right", label: t("Right", "راست") }]}/></SettingLine>
          <SettingLine label={t("Visible", "نمایان")}><Switch aria-label="Element visible" checked={selected.visible} onCheckedChange={(value) => updateProperty(selected.id, { visible: value })}/></SettingLine>
          <SettingLine label={t("Background", "پس‌زمینه")}><input aria-label="Background color" type="color" value={selected.color.slice(0, 7)} onChange={(event) => updateProperty(selected.id, { color: event.target.value })}/></SettingLine>
          <SettingLine label={t("Text color", "رنگ متن")}><input aria-label="Text color" type="color" value={selected.text_color.slice(0, 7)} onChange={(event) => updateProperty(selected.id, { text_color: event.target.value })}/></SettingLine>
        </div></Surface>}
        <Surface><h3>{t("Layout profiles", "پروفایل‌های چیدمان")}</h3><PickField aria-label="Layout profile" value={profileName} onValueChange={(name) => { checkpoint(); setProfileName(name); loadProfile(name); setSelectedId(""); }} items={profiles.map((name) => ({ value: name, label: name }))}/><div className="profile-save-row"><Input aria-label="New profile name" value={newProfileName} onValueChange={setNewProfileName}/><Button size="sm" variant="filled" loading={saving} onClick={saveNamedProfile}>{t("Save", "ذخیره")}</Button></div><div className="profile-actions"><Button size="sm" onClick={() => { checkpoint(); setLayout(clone(initialLayout)); }}>{t("Reset layout", "بازنشانی چیدمان")}</Button><Button size="sm" destructive disabled={profileName === "Default"} onClick={() => setConfirmDelete(true)}>{t("Delete", "حذف")}</Button></div></Surface>
      </div>
    </div>
    <div className="warning-banner"><Grid3X3 size={17}/> {t("Live Device Mode and Save to Device are disabled: AHPC v1 has no command to transfer a layout or run a widget on the current Firmware. Profiles are saved on the desktop only.", "Live Device Mode و Save to Device غیرفعال‌اند: AHPC v1 فرمان انتقال Layout یا اجرای Widget روی Firmware فعلی را ندارد. پروفایل‌ها فقط روی دسکتاپ ذخیره می‌شوند.")}</div>
  </div>;
});
