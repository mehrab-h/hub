import { useMemo, useState } from "react";
import { Activity, CircleAlert, Copy, Download, RefreshCw, Wifi, WifiOff } from "lucide-react";
import { Button, Combobox, Input, SearchField } from "glisse";
import { useApp } from "../app/AppContext";
import { commandGet, commandPing } from "../lib/protocol";
import { useT } from "../lib/i18n";
import { ConfirmDialog, PageHeader, TINT, SectionTitle, Surface } from "../components/ui";

export function DiagnosticsPage() {
  const t = useT();
  const { connected, connectionMode, connectionDetail, ports, selectedPort, setSelectedPort, scanPorts, connectSerial, disconnect, startDemo, sendLine, logs, clearLogs, device, lastProtocolMessage } = useApp();
  const [filter, setFilter] = useState("");
  const [confirmClear, setConfirmClear] = useState(false);
  const [rawCommand, setRawCommand] = useState("AHPC/1|PING");
  const filtered = useMemo(() => logs.filter((log) => `${log.direction} ${log.text}`.toLowerCase().includes(filter.toLowerCase())), [logs, filter]);
  const exportLogs = () => {
    const content = logs.map((log) => `${log.time}\t${log.direction}\t${log.text}`).join("\n");
    const blob = new Blob([content], { type: "text/plain;charset=utf-8" }); const url = URL.createObjectURL(blob);
    const anchor = document.createElement("a"); anchor.href = url; anchor.download = `audiohub-diagnostics-${new Date().toISOString().replaceAll(":", "-")}.log`; anchor.click(); URL.revokeObjectURL(url);
  };
  const copyLogs = async () => { try { await navigator.clipboard.writeText(logs.map((log) => `${log.time} ${log.direction} ${log.text}`).join("\n")); } catch { /* clipboard blocked: Export log still works */ } };
  return <div className="page-stack">
    <ConfirmDialog open={confirmClear} onOpenChange={setConfirmClear} title={t("Clear the serial monitor?", "مانیتور سریال پاک شود؟")} description={t(`${logs.length} log line(s) will be removed. Exported files are not affected.`, `${logs.length} خط لاگ حذف می‌شود. فایل‌های خروجی‌گرفته‌شده تغییری نمی‌کنند.`)} confirmLabel={t("Clear", "پاک کردن")} cancelLabel={t("Cancel", "انصراف")} onConfirm={clearLogs}/>
    <PageHeader title={t("Diagnostics", "عیب‌یابی")} description={t("Connection status, AHPC v1 traffic and Firmware logs.", "وضعیت اتصال، ترافیک AHPC v1 و لاگ‌های Firmware.")} actions={<Button tint={TINT.ok} icon={<Download/>} onClick={exportLogs}>{t("Export log", "خروجی لاگ")}</Button>}/>
    <div className="two-column-grid">
      <Surface><SectionTitle title={t("Connection", "اتصال")} hint="USB CDC / Serial"/><div className="diagnostic-connection"><span className={connected ? "connection-pulse active" : "connection-pulse"}>{connected ? <Wifi size={21}/> : <WifiOff size={21}/>}</span><div><strong>{connectionDetail}</strong><small>{connectionMode === "serial" ? t("Physical serial connection", "اتصال سریال فیزیکی") : connectionMode === "demo" ? t("Local protocol simulator", "شبیه‌ساز محلی پروتکل") : t("No active session", "نشست فعالی وجود ندارد")}</small></div></div>
        <div className="connection-form"><Combobox aria-label="COM port" placeholder={t("Search COM port…", "جستجوی پورت COM…")} value={selectedPort || null} onValueChange={(value) => setSelectedPort(value || "")} items={ports.map((port) => ({ value: port, label: port }))} empty={t("No serial ports found", "پورت سریالی پیدا نشد")}/><Button size="sm" tint={TINT.info} icon={<RefreshCw/>} onClick={() => void scanPorts()}>{t("Scan", "اسکن")}</Button><Button size="sm" variant="filled" disabled={!selectedPort || connected} onClick={() => void connectSerial()}>{t("Connect", "اتصال")}</Button><Button size="sm" destructive disabled={!connected} onClick={() => void disconnect()}>{t("Disconnect", "قطع اتصال")}</Button><Button size="sm" tint={TINT.demo} onClick={startDemo}>Demo</Button></div>
      </Surface>
      <Surface interactive><SectionTitle title={t("Device telemetry", "تله‌متری دستگاه")} hint={t("Latest STATE received", "آخرین STATE دریافتی")}/><div className="device-facts"><div><span>Firmware</span><strong>{device.firmware}</strong></div><div><span>A2DP / AVRCP</span><strong>{device.a2dp ? "A2DP" : "-"} / {device.avrc ? "AVRCP" : "-"}</strong></div><div><span>{t("Playback", "پخش")}</span><strong>{device.playback}</strong></div><div><span>{t("Volume", "صدا")}</span><strong>{device.volume}</strong></div><div><span>{t("Source", "منبع")}</span><strong>{device.source === 1 ? "Bluetooth" : device.source === 2 ? "AUX" : t("Unknown", "نامشخص")}</strong></div><div><span>{t("RGB hardware", "سخت‌افزار RGB")}</span><strong>{device.rgb_hw ? t(`Ready · ${device.rgb_leds} LEDs`, `آماده · ${device.rgb_leds} LED`) : t("Not ready", "آماده نیست")}</strong></div></div></Surface>
    </div>
    <Surface><SectionTitle title={t("Protocol tools", "ابزارهای پروتکل")} hint={t("Documented AHPC v1 commands", "دستورهای مستند AHPC v1")}/><div className="protocol-tool-row"><Button size="sm" tint={TINT.info} onClick={() => void sendLine(commandGet())}>{t("GET state", "دریافت وضعیت (GET)")}</Button><Button size="sm" tint={TINT.info} onClick={() => void sendLine(commandPing())}>PING</Button><div className="raw-command"><Input aria-label="Raw AHPC command" value={rawCommand} onValueChange={setRawCommand}/><Button size="sm" variant="filled" onClick={() => void sendLine(rawCommand)}>{t("Send", "ارسال")}</Button></div></div><div className="last-protocol-message"><Activity size={15}/><span>{lastProtocolMessage}</span></div></Surface>
    <Surface className="log-surface"><SectionTitle title={t("Serial monitor", "مانیتور سریال")} hint={t(`${filtered.length} visible · ${logs.length} total`, `${filtered.length} نمایان · ${logs.length} کل`)} action={<div className="toolbar-actions"><Button size="sm" tint={TINT.ok} icon={<Copy/>} onClick={() => void copyLogs()}>{t("Copy", "کپی")}</Button><Button size="sm" destructive disabled={!logs.length} onClick={() => setConfirmClear(true)}>{t("Clear", "پاک کردن")}</Button></div>}/><SearchField aria-label="Filter logs" placeholder={t("Search log lines…", "جستجوی خطوط لاگ…")} value={filter} onValueChange={setFilter}/><div className="log-console">{filtered.length ? filtered.map((entry, index) => <div className={`log-line log-${entry.direction.toLowerCase()}`} key={`${entry.time}-${index}`}><time>{entry.time}</time><b>{entry.direction}</b><code>{entry.text}</code></div>) : <div className="log-empty"><CircleAlert size={18}/> {t("No matching log lines", "خط لاگ منطبقی پیدا نشد")}</div>}</div></Surface>
  </div>;
}
