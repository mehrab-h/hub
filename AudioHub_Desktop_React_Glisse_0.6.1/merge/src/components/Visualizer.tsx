import { useEffect, useRef, useState, type RefObject } from "react";
import { useT } from "../lib/i18n";

const BARS = 36;

/** Cheap string hash → 0..1, so every track gets its own tempo and rhythm. */
const seedOf = (text: string) => {
  let h = 2166136261;
  for (let i = 0; i < text.length; i += 1) h = Math.imul(h ^ text.charCodeAt(i), 16777619);
  return ((h >>> 0) % 10000) / 10000;
};

interface Props {
  playing: boolean;
  /** "loopback" listens to a real audio input; anything else is the simulated, playback-driven signal. */
  source: "auto" | "simulated" | "loopback";
  trackKey: string;
  accent: string;
  lowPower: boolean;
  /** The element that receives `--energy` (0..1) so cover, glow and rim can pulse with the music. */
  pulseTarget: RefObject<HTMLElement | null>;
}

export function Visualizer({ playing, source, trackKey, accent, lowPower, pulseTarget }: Props) {
  const t = useT();
  const canvas = useRef<HTMLCanvasElement>(null);
  const live = useRef<{ analyser: AnalyserNode; data: Uint8Array<ArrayBuffer> } | null>(null);
  const playingRef = useRef(playing);
  const [status, setStatus] = useState<"sim" | "live" | "denied">("sim");
  playingRef.current = playing;

  // Real input: microphone / "Stereo Mix" style device. Windows loopback has no browser API, so this is the honest equivalent.
  useEffect(() => {
    live.current = null;
    setStatus("sim");
    if (source !== "loopback" || !navigator.mediaDevices?.getUserMedia) return;
    let stream: MediaStream | undefined;
    let context: AudioContext | undefined;
    let cancelled = false;
    navigator.mediaDevices.getUserMedia({ audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false } })
      .then((media) => {
        if (cancelled) { media.getTracks().forEach((track) => track.stop()); return; }
        stream = media;
        context = new AudioContext();
        const analyser = context.createAnalyser();
        analyser.fftSize = 512;
        analyser.smoothingTimeConstant = 0.72;
        context.createMediaStreamSource(media).connect(analyser);
        live.current = { analyser, data: new Uint8Array(new ArrayBuffer(analyser.frequencyBinCount)) };
        setStatus("live");
      })
      .catch(() => { if (!cancelled) setStatus("denied"); });
    return () => {
      cancelled = true;
      live.current = null;
      stream?.getTracks().forEach((track) => track.stop());
      void context?.close();
    };
  }, [source]);

  useEffect(() => {
    const el = canvas.current;
    const ctx = el?.getContext("2d");
    if (!el || !ctx) return;
    const seed = seedOf(trackKey);
    const bpm = 96 + seed * 40;
    const levels = new Float32Array(BARS);
    const peaks = new Float32Array(BARS);
    let drive = playingRef.current ? 1 : 0;
    let energy = 0;
    let raf = 0;
    let last = 0;
    let frame = 0;
    const started = performance.now();

    const draw = (now: number) => {
      raf = requestAnimationFrame(draw);
      frame += 1;
      if (lowPower && frame % 2) return;
      const dt = Math.min(0.1, (now - (last || now)) / 1000);
      last = now;
      const dpr = window.devicePixelRatio || 1;
      const w = el.clientWidth, h = el.clientHeight;
      if (el.width !== Math.round(w * dpr) || el.height !== Math.round(h * dpr)) { el.width = Math.round(w * dpr); el.height = Math.round(h * dpr); }
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      ctx.clearRect(0, 0, w, h);

      drive += ((playingRef.current ? 1 : 0) - drive) * Math.min(1, dt * 3);
      const secs = (now - started) / 1000;
      const beat = (secs * bpm / 60) % 1;
      const kick = Math.pow(1 - beat, 3);
      const input = live.current;
      if (input) input.analyser.getByteFrequencyData(input.data);

      let bass = 0;
      for (let i = 0; i < BARS; i += 1) {
        let target: number;
        if (input) {
          const bin = Math.min(input.data.length - 1, Math.floor(Math.pow(i / BARS, 1.7) * input.data.length * 0.8) + 1);
          target = Math.pow(input.data[bin] / 255, 1.35);
        } else {
          const x = i / BARS;
          const wobble = 0.5 + 0.5 * Math.sin(secs * (1.6 + seed * 2) + i * (0.55 + seed)) * Math.sin(secs * 0.9 + i * 0.21 + seed * 9);
          const shape = 0.38 + 0.62 * (1 - x * 0.7);
          target = drive * Math.min(0.92, shape * (0.12 + 0.45 * wobble + 0.4 * kick * (1 - x)));
        }
        levels[i] += (target - levels[i]) * Math.min(1, dt * (target > levels[i] ? 22 : 7));
        peaks[i] = Math.max(levels[i], peaks[i] - dt * 0.5);
        if (i < 6) bass += levels[i] / 6;
      }
      energy += (bass - energy) * Math.min(1, dt * 12);
      pulseTarget.current?.style.setProperty("--energy", energy.toFixed(3));

      const gap = 5, bw = Math.max(2, (w - gap * (BARS - 1)) / BARS);
      const grad = ctx.createLinearGradient(0, h, 0, 0);
      grad.addColorStop(0, accent);
      grad.addColorStop(1, "#d9fbff");
      for (let i = 0; i < BARS; i += 1) {
        const bh = Math.max(3, levels[i] * h);
        const x = i * (bw + gap);
        ctx.fillStyle = grad;
        ctx.shadowColor = accent;
        ctx.shadowBlur = 6 + levels[i] * 10;
        ctx.beginPath();
        ctx.roundRect(x, (h - bh) / 2, bw, bh, bw / 2); // mirrored around the centre line
        ctx.fill();
        ctx.shadowBlur = 0;
        ctx.fillStyle = "rgba(230,250,255,.75)";
        const py = Math.max(bh / 2 + 3, peaks[i] * h / 2 + 3);
        ctx.fillRect(x, h / 2 - py - 2, bw, 2);
        ctx.fillRect(x, h / 2 + py, bw, 2);
      }
    };
    raf = requestAnimationFrame(draw);
    return () => { cancelAnimationFrame(raf); pulseTarget.current?.style.setProperty("--energy", "0"); };
  }, [trackKey, accent, lowPower, pulseTarget]);

  const caption = status === "live" ? t("Live audio input", "ورودی زندهٔ صدا")
    : status === "denied" ? t("Input blocked · simulated", "ورودی در دسترس نیست · شبیه‌سازی")
    : t("Follows playback", "هماهنگ با پخش");
  return <>
    <canvas ref={canvas} className="visualizer-canvas" role="img" aria-label="Visualizer preview" data-status={status} />
    <div className="visualizer-caption"><span>{t("Audio visualizer", "ویژوالایزر صدا")}</span><span>{caption}</span></div>
  </>;
}
