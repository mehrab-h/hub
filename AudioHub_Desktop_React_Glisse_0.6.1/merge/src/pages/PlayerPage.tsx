import { useCallback, useEffect, useRef, useState, type ChangeEvent, type PointerEvent } from "react";
import {
  Disc3, Heart, ImagePlus, ListMusic, MoreHorizontal, Pause, Play,
  SkipBack, SkipForward, Volume2, VolumeX,
} from "lucide-react";
import { Button, ContextMenu, Menu } from "glisse";
import { useApp } from "../app/AppContext";
import type { SeekDirection } from "../lib/protocol";
import { ARTWORK_RETRY_EVENT, Artwork, CoverImage } from "../components/Artwork";
import { AppSlider, ChoiceRow, PageHeader, Surface } from "../components/ui";
import { formatTime } from "../lib/protocol";
import { Visualizer } from "../components/Visualizer";
import { useT } from "../lib/i18n";

interface SeekDragState {
  startPosition: number;
  direction: SeekDirection | 0;
}

export function PlayerPage() {
  const {
    device, connected, settings, updateSetting, sendPlayback, sendSeekHold,
    sendSetting, setPage, artworkUrl, setArtworkUrl, setArtworkStatus,
  } = useApp();
  const t = useT();
  const stageRef = useRef<HTMLDivElement>(null);
  const [volume, setVolume] = useState(device.volume >= 0 ? device.volume : 50);
  const [seekPreview, setSeekPreview] = useState<number | null>(null);
  const coverInput = useRef<HTMLInputElement>(null);
  const volumeDirty = useRef(false);
  const seekDrag = useRef<SeekDragState | null>(null);

  useEffect(() => {
    if (device.volume >= 0 && !volumeDirty.current) setVolume(device.volume);
  }, [device.volume]);

  useEffect(() => {
    if (!volumeDirty.current) return;
    const timer = window.setTimeout(() => {
      volumeDirty.current = false;
      void sendSetting("volume", volume);
    }, 180);
    return () => window.clearTimeout(timer);
  }, [volume, sendSetting]);

  const duration = Math.max(0, device.duration_ms);
  const position = Math.min(duration, Math.max(0, device.position_ms));
  const sliderPosition = Math.min(duration, Math.max(0, seekPreview ?? position));
  const hasTrack = Boolean(device.title || device.artist);
  const layoutClass = `player-stage player-${settings.player_layout}`;
  const showActions = connected && device.a2dp && device.avrc;
  const showAlbumBackdrop = settings.album_backdrop && settings.backdrop_mode !== "signature" && Boolean(artworkUrl);
  const backdropFilter = `saturate(${settings.saturation}%) brightness(${Math.max(0.35, 1 - settings.darkness / 220)}) blur(${settings.blur / 22}px)`;

  const releaseSeek = useCallback(() => {
    const active = seekDrag.current;
    seekDrag.current = null;
    setSeekPreview(null);
    if (active?.direction) void sendSeekHold(active.direction, false);
  }, [sendSeekHold]);

  useEffect(() => {
    const finish = () => releaseSeek();
    window.addEventListener("pointerup", finish);
    window.addEventListener("pointercancel", finish);
    window.addEventListener("blur", finish);
    return () => {
      window.removeEventListener("pointerup", finish);
      window.removeEventListener("pointercancel", finish);
      window.removeEventListener("blur", finish);
      releaseSeek();
    };
  }, [releaseSeek]);

  const beginSeekDrag = (event: PointerEvent<HTMLInputElement>) => {
    if (!showActions || duration <= 0 || event.button !== 0) return;
    seekDrag.current = { startPosition: position, direction: 0 };
    setSeekPreview(position);
  };

  const updateSeekPreview = (value: number) => {
    const active = seekDrag.current;
    if (!active || !showActions) return;
    const nextPosition = Math.max(0, Math.min(duration, Math.round(value)));
    setSeekPreview(nextPosition);

    const delta = nextPosition - active.startPosition;
    const nextDirection: SeekDirection | 0 = Math.abs(delta) < 350 ? 0 : delta > 0 ? 1 : -1;
    if (nextDirection === active.direction) return;
    if (active.direction) void sendSeekHold(active.direction, false);
    active.direction = nextDirection;
    if (nextDirection) void sendSeekHold(nextDirection, true);
  };

  const handleCoverFile = async (event: ChangeEvent<HTMLInputElement>) => {
    const file = event.target.files?.[0];
    event.target.value = "";
    if (!file || !file.type.startsWith("image/") || file.size > 20 * 1024 * 1024) return;
    try {
      const bitmap = await createImageBitmap(file);
      const scale = Math.min(1, 800 / Math.max(bitmap.width, bitmap.height));
      const canvas = document.createElement("canvas");
      canvas.width = Math.max(1, Math.round(bitmap.width * scale));
      canvas.height = Math.max(1, Math.round(bitmap.height * scale));
      const context = canvas.getContext("2d");
      if (!context) throw new Error("Canvas is unavailable");
      context.drawImage(bitmap, 0, 0, canvas.width, canvas.height);
      bitmap.close();
      const dataUrl = canvas.toDataURL("image/jpeg", 0.84);
      const key = `${device.title}|${device.artist}|${device.album}`;
      try { if (key !== "||") localStorage.setItem(`audiohub.manual.cover:${key}`, dataUrl); } catch { /* still show the chosen artwork for this session */ }
      setArtworkUrl(dataUrl);
      setArtworkStatus("found");
    } catch (error) {
      console.error("Could not load manual album artwork", error);
      setArtworkStatus("missing");
    }
  };

  const trackKey = `${device.title}|${device.artist}|${device.album}`;
  const forget = (...kinds: Array<"manual" | "auto">) => {
    try { if (trackKey !== "||") kinds.forEach((kind) => localStorage.removeItem(`audiohub.${kind}.cover:${trackKey}`)); } catch { /* storage may be disabled */ }
    setArtworkUrl(""); setArtworkStatus("idle");
    window.dispatchEvent(new Event(ARTWORK_RETRY_EVENT));
  };
  const artworkMenu = [
    { label: t("Choose image…", "انتخاب تصویر…"), icon: <ImagePlus />, onSelect: () => coverInput.current?.click() },
    { label: t("Search artwork again", "جست‌وجوی دوبارهٔ کاور"), icon: <Disc3 />, onSelect: () => forget("auto") },
    "separator" as const,
    { label: t("Remove my image", "حذف تصویر من"), icon: <MoreHorizontal />, destructive: true, onSelect: () => forget("manual") },
  ];

  return <div className="page-stack player-page">
    <PageHeader
      title={t("Music Player", "پخش‌کننده")}
      description={t("Immersive playback · Metadata from Audio Hub", "پخش فراگیر · اطلاعات آهنگ از Audio Hub")}
      actions={<>
        <input ref={coverInput} type="file" accept="image/*" className="visually-hidden" onChange={(event) => void handleCoverFile(event)} />
        <Menu aria-label="Artwork actions" icon={<ImagePlus />} items={artworkMenu} />
        <Button icon={<ListMusic />} aria-label="Widget Studio" onClick={() => setPage("widgets")} />
      </>}
    />

    <div className={layoutClass} ref={stageRef} data-playing={device.playback === 1}>
      {settings.album_backdrop && <div className="player-backdrop" aria-hidden="true">
        {showAlbumBackdrop
          ? <CoverImage url={artworkUrl} alt="" backdrop style={{ filter: backdropFilter, opacity: settings.backdrop_mode === "hybrid" ? 0.62 : 0.9 }} />
          : <div className="backdrop-fallback" data-glisse-backdrop=""><span>{device.artist || "AUDIO HUB"}</span></div>}
        <div className="player-glow" style={{ opacity: settings.glow / 100 }} />
      </div>}

      <div className="player-stage-content">
        <div className="player-art-column">
          <ContextMenu aria-label="Album artwork actions" items={artworkMenu}>
            <Artwork className="player-artwork" />
          </ContextMenu>
        </div>
        <div className="player-info-column">
          <span className="eyebrow">{t("NOW PLAYING", "در حال پخش")} · {device.source === 1 ? "BLUETOOTH" : device.source === 2 ? "AUX" : "AUDIO HUB"}</span>
          <h2>{hasTrack ? device.title : t("Waiting for music", "منتظر دریافت موسیقی")}</h2>
          <p className="player-artist">{device.artist || t("Connect a phone and the track info shows up here.", "با اتصال تلفن همراه، اطلاعات آهنگ اینجا نمایش داده می‌شود.")}</p>
          {device.album && <p className="player-album">{device.album}</p>}

          <Visualizer playing={device.playback === 1} source={settings.visualizer_source} trackKey={`${device.title}|${device.artist}`} accent={settings.glass_accent_color} lowPower={settings.performance_mode || !settings.animations} pulseTarget={stageRef} />

          <div className="seek-readout"><span>{formatTime(seekPreview ?? position)}</span><span>{formatTime(duration)}</span></div>
          <div className="seek-slider-wrap" dir="ltr">
            <AppSlider
              aria-label="Drag to seek through the track"
              className="seek-slider"
              dir="ltr"
              min={0}
              max={Math.max(1, duration)}
              step={250}
              value={sliderPosition}
              disabled={!showActions || duration <= 0}
              onPointerDown={beginSeekDrag}
              onPointerCancel={releaseSeek}
              onLostPointerCapture={releaseSeek}
              onValueChange={updateSeekPreview}
            />
          </div>
          <p className="seek-hint">{t("Drag the bar to skip forward or back. The device moves by holding the FF/REW command.", "برای جلو یا عقب‌بردن، نوار را بگیر و بکش. حرکت آنی دستگاه با نگه‌داشتن فرمان FF/REW انجام می‌شود.")}</p>

          <div className="player-controls">
            <Button icon={<SkipBack />} aria-label="Previous track" disabled={!showActions} onClick={() => void sendPlayback("previous")} />
            <Button className="main-play-button" variant="filled" icon={device.playback === 1 ? <Pause /> : <Play />} aria-label={device.playback === 1 ? "Pause" : "Play"} disabled={!showActions} onClick={() => void sendPlayback("toggle")} />
            <Button icon={<SkipForward />} aria-label="Next track" disabled={!showActions} onClick={() => void sendPlayback("next")} />
          </div>

          <div className="volume-row" dir="ltr">
            <VolumeX size={16} />
            <AppSlider aria-label="Device volume" min={0} max={150} value={volume} disabled={!connected} onValueChange={(value) => { volumeDirty.current = true; setVolume(value); }} />
            <Volume2 size={16} />
            <span>{volume}</span>
          </div>
        </div>
      </div>

      <div className="player-footer"><span><Disc3 size={15} /> Audio Hub · {device.firmware}</span><span>{connected ? t("Connected", "متصل") : t("Offline", "آفلاین")}</span></div>
    </div>

    <div className="player-options-grid">
      <Surface>
        <div className="player-option-head"><div><strong>{t("Player layout", "چیدمان پلیر")}</strong><small>{t("Layout of the desktop playback space", "چیدمان فضای پخش دسکتاپ")}</small></div><Heart size={17} /></div>
        <ChoiceRow label="Player layout" value={settings.player_layout} onValueChange={(value) => updateSetting("player_layout", value)} items={[
          { value: "center", label: t("Center", "وسط") }, { value: "split", label: t("Split", "دوبخشی") }, { value: "floating", label: t("Floating", "شناور") },
        ]} />
      </Surface>
      <Surface>
        <div className="player-option-head"><div><strong>{t("Backdrop style", "سبک پس‌زمینه")}</strong><small>{t("Ambient backdrop of the player", "پس‌زمینهٔ Ambient پلیر")}</small></div><Disc3 size={17} /></div>
        <ChoiceRow label="Backdrop style" value={settings.backdrop_mode} onValueChange={(value) => updateSetting("backdrop_mode", value)} items={[
          { value: "album", label: t("Album", "آلبوم") }, { value: "signature", label: t("Dark", "تیره") }, { value: "hybrid", label: t("Hybrid", "ترکیبی") },
        ]} />
      </Surface>
    </div>

    <p className="subtle-note">{t("Protocol limit: AHPC v1 in this firmware has no absolute seek position. Dragging the bar holds a relative FF/REW command in the drag direction and cannot guarantee the exact release point. Hardware seeking needs the new ESP32-S3 firmware.", "محدودیت پروتکل: AHPC v1 در این Firmware موقعیت Seek مطلق ندارد. کشیدن نوار، نگه‌داشتن فرمان نسبی FF/REW را در جهت حرکت اجرا می‌کند و موقعیت دقیقِ نقطهٔ رهاسازی را تضمین نمی‌کند. برای عملکرد سخت‌افزاری، Firmware جدید ESP32-S3 لازم است.")}</p>
  </div>;
}
