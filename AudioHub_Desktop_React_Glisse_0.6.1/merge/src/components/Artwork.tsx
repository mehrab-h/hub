import { useEffect, useState, type CSSProperties } from "react";
import { Disc3, Music2 } from "lucide-react";
import { Glass, Spinner } from "glisse";
import { invoke } from "@tauri-apps/api/core";
import { useApp } from "../app/AppContext";
import { useT } from "../lib/i18n";

function normalizeText(value: string) {
  return value.normalize("NFKC").toLocaleLowerCase().replace(/[يى]/g, "ی").replace(/ك/g, "ک").replace(/[^\p{L}\p{N}\s]/gu, " ").replace(/\s+/g, " ").trim();
}
function similarity(a: string, b: string) {
  const left = normalizeText(a); const right = normalizeText(b);
  if (!left || !right) return 0;
  if (left === right) return 1;
  const aWords = new Set(left.split(" ")); const bWords = new Set(right.split(" "));
  const intersection = [...aWords].filter((word) => bWords.has(word)).length;
  const union = new Set([...aWords, ...bWords]).size;
  return Math.max(intersection / Math.max(1, union), left.includes(right) || right.includes(left) ? 0.72 : 0);
}

type Candidate = { title: string; artist: string; album: string; image: string };
type Query = { title: string; artist: string; album: string };
const inTauri = () => "__TAURI_INTERNALS__" in window;
/** Desktop app: the request runs in Rust (no CORS, works wherever the OS can reach the host). Browser: plain fetch. */
async function getText(url: string, signal: AbortSignal): Promise<string> {
  if (inTauri()) return invoke<string>("http_text", { url });
  const response = await fetch(url, { signal });
  if (!response.ok) throw new Error(`${new URL(url).host} answered ${response.status}`);
  return response.text();
}
/** Desktop app: the picture itself is downloaded by Rust and handed over as a data: URL, so the web view never needs the image host. */
const getImage = (url: string): Promise<string> => (inTauri() ? invoke<string>("http_image", { url }) : Promise.resolve(url));

const enc = encodeURIComponent;
const providers: Array<{ name: string; search: (q: Query, signal: AbortSignal) => Promise<Candidate[]> }> = [
  { name: "iTunes", async search(q, signal) {
    const term = [q.title, q.artist, q.album].filter(Boolean).join(" ");
    const data = JSON.parse(await getText(`https://itunes.apple.com/search?term=${enc(term)}&media=music&entity=song&limit=25`, signal)) as { results?: Array<{ trackName?: string; artistName?: string; collectionName?: string; artworkUrl100?: string }> };
    return (data.results ?? []).map((r) => ({ title: r.trackName || "", artist: r.artistName || "", album: r.collectionName || "", image: (r.artworkUrl100 || "").replace(/\/\d+x\d+bb(?=\.)/, "/400x400bb") }));
  } },
  { name: "Deezer", async search(q, signal) {
    const term = [q.title, q.artist].filter(Boolean).join(" ");
    const data = JSON.parse(await getText(`https://api.deezer.com/search?q=${enc(term)}&limit=25`, signal)) as { data?: Array<{ title?: string; artist?: { name?: string }; album?: { title?: string; cover_big?: string; cover_medium?: string } }> };
    return (data.data ?? []).map((r) => ({ title: r.title || "", artist: r.artist?.name || "", album: r.album?.title || "", image: r.album?.cover_big || r.album?.cover_medium || "" }));
  } },
  { name: "MusicBrainz", async search(q, signal) {
    if (!q.artist) return [];
    const query = `recording:"${q.title.replace(/"/g, " ")}" AND artist:"${q.artist.replace(/"/g, " ")}"`;
    const data = JSON.parse(await getText(`https://musicbrainz.org/ws/2/recording/?query=${enc(query)}&fmt=json&limit=10`, signal)) as { recordings?: Array<{ title?: string; "artist-credit"?: Array<{ name?: string }>; releases?: Array<{ id: string; title?: string }> }> };
    return (data.recordings ?? []).flatMap((r) => (r.releases ?? []).slice(0, 2).map((rel) => ({ title: r.title || "", artist: r["artist-credit"]?.[0]?.name || "", album: rel.title || "", image: `https://coverartarchive.org/release/${rel.id}/front-500` })));
  } },
];

let lastArtworkError = "";
/** Walks the providers until one gives a matching cover that can actually be downloaded. */
async function findCover(q: Query, signal: AbortSignal): Promise<string> {
  const problems: string[] = [];
  for (const provider of providers) {
    if (signal.aborted) return "";
    try {
      const found = (await provider.search(q, signal)).map((item) => {
        const titleScore = similarity(q.title, item.title);
        const artistScore = q.artist ? similarity(q.artist, item.artist) : 1;
        const score = 0.70 * titleScore + 0.25 * (q.artist ? artistScore : 0.7) + 0.05 * (q.album ? similarity(q.album, item.album) : 0.6);
        return { item, score, titleScore, artistScore };
      }).filter((c) => c.item.image && c.titleScore >= 0.5 && c.score >= (q.artist ? 0.55 : 0.68) && c.artistScore >= 0.25).sort((x, y) => y.score - x.score).slice(0, 3);
      if (!found.length) problems.push(`${provider.name}: no match`);
      for (const candidate of found) {
        try { return await getImage(candidate.item.image); } catch (error) { problems.push(`${provider.name} image: ${String(error)}`); }
      }
    } catch (error) {
      if (error instanceof DOMException && error.name === "AbortError") return "";
      problems.push(`${provider.name}: ${String(error)}`);
    }
  }
  lastArtworkError = problems.join(" · ");
  console.warn("Artwork lookup failed", lastArtworkError);
  return "";
}

export const ARTWORK_RETRY_EVENT = "audiohub:artwork-retry";
const trackKeyOf = (device: { title: string; artist: string; album: string }) => `${device.title}|${device.artist}|${device.album}`;
const readStore = (key: string) => { try { return localStorage.getItem(key) || ""; } catch { return ""; } };
const writeStore = (key: string, value: string) => { try { localStorage.setItem(key, value); } catch { /* storage may be disabled */ } };

/** Mount once (in AppFrame). Finds the cover for whatever is playing, so it follows the song on every page,
 * not only while the Player page is open. Order: cover the user picked > cached lookup > iTunes search. */
export function useArtworkResolver() {
  const { device, artworkUrl, settings, setArtworkUrl, setArtworkStatus } = useApp();
  const [retry, setRetry] = useState(0);
  const trackKey = trackKeyOf(device);
  useEffect(() => {
    const onRetry = () => setRetry((n) => n + 1);
    window.addEventListener(ARTWORK_RETRY_EVENT, onRetry);
    return () => window.removeEventListener(ARTWORK_RETRY_EVENT, onRetry);
  }, []);
  // 1. a new track: restore what we already know about it
  useEffect(() => {
    const saved = trackKey === "||" ? "" : readStore(`audiohub.manual.cover:${trackKey}`) || ((c) => (inTauri() && !c.startsWith("data:") ? "" : c))(readStore(`audiohub.auto.cover:${trackKey}`));
    setArtworkUrl(saved);
  }, [trackKey, retry, setArtworkUrl]);
  // 2. nothing known: search
  useEffect(() => {
    if (!device.title || artworkUrl) { if (!device.title) setArtworkStatus("idle"); return; }
    if (!settings.auto_artwork_lookup) { setArtworkStatus("missing"); return; }
    const controller = new AbortController();
    setArtworkStatus("searching");
    const timer = window.setTimeout(async () => {
      try {
        const url = await findCover({ title: device.title, artist: device.artist, album: device.album }, controller.signal);
        if (controller.signal.aborted) return;
        if (url) { writeStore(`audiohub.auto.cover:${trackKey}`, url); setArtworkUrl(url); }
        else setArtworkStatus("missing");
      } catch (error) {
        if (error instanceof DOMException && error.name === "AbortError") return;
        console.warn("Artwork lookup unavailable", error);
        setArtworkStatus("missing");
      }
    }, 350);
    return () => { window.clearTimeout(timer); controller.abort(); };
  }, [device.title, device.artist, device.album, trackKey, settings.auto_artwork_lookup, artworkUrl, retry, setArtworkUrl, setArtworkStatus]);
}

/** The cover image itself. Tries a CORS request first (Glisse needs readable pixels to refract it);
 * if the host sends no CORS header it is shown anyway, just without being refracted. */
export function CoverImage({ url, alt, className, backdrop = false, style, onFail }: { url: string; alt: string; className?: string; backdrop?: boolean; style?: CSSProperties; onFail?: () => void }) {
  const [cors, setCors] = useState(true);
  useEffect(() => { setCors(true); }, [url]);
  return <img className={className} src={url} alt={alt} style={style} {...(cors ? { crossOrigin: "anonymous" as const } : {})} {...(backdrop && cors ? { "data-glisse-backdrop": "" } : {})}
    onError={() => { if (cors) setCors(false); else onFail?.(); }} />;
}

export function Artwork({ className = "", compact = false }: { className?: string; compact?: boolean }) {
  const { device, artworkUrl, artworkStatus } = useApp();
  const t = useT();
  const [failed, setFailed] = useState(false);
  useEffect(() => { setFailed(false); }, [artworkUrl]);
  const has = Boolean(artworkUrl) && !failed;
  return <div className={`artwork ${compact ? "artwork-compact" : ""} ${className}`}>
    {has ? <CoverImage url={artworkUrl} alt={t(`${device.title || "Track"} album artwork`, `کاور آلبوم ${device.title || "آهنگ"}`)} backdrop onFail={() => setFailed(true)} /> :
      <div className="artwork-placeholder"><Disc3 size={compact ? 36 : 74} strokeWidth={1.1} />{artworkStatus === "searching" ? <Spinner aria-label="Searching artwork" /> : <Music2 size={compact ? 14 : 22} />}</div>}
    {!compact && <Glass className="artwork-caption-glass" variant="clear" title={artworkStatus === "missing" ? lastArtworkError : undefined}>{has ? t("Album artwork", "کاور آلبوم") : artworkStatus === "searching" ? t("Searching artwork…", "در حال جستجوی کاور…") : artworkStatus === "missing" ? t("Artwork not found", "کاور پیدا نشد") : "Audio Hub"}</Glass>}
  </div>;
}
