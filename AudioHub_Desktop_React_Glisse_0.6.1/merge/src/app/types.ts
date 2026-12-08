export type PageKey = "home" | "player" | "designer" | "widgets" | "rgb" | "desktop" | "device" | "diagnostics";

export interface DesktopSettings {
  language: "fa" | "en";
  sidebar_mode: "expanded" | "compact" | "auto";
  player_layout: "center" | "split" | "floating";
  backdrop_mode: "album" | "signature" | "hybrid";
  album_backdrop: boolean;
  blur: number;
  darkness: number;
  saturation: number;
  glow: number;
  animations: boolean;
  ambient_motion: boolean;
  transition_ms: number;
  transition_style: "fade" | "slide" | "scale";
  glass_transparency: number;
  glass_tint_color: string;
  glass_accent_color: string;
  glass_switch_on_color: string;
  glass_switch_off_color: string;
  edge_highlight: number;
  refraction: boolean;
  refraction_strength: number;
  glass_dispersion: number;
  glass_depth: number;
  glass_zoom: number;
  glass_rim_shine: number;
  glass_blur: number;
  glass_variant: "regular" | "clear";
  glass_corner_shape: "round" | "squircle";
  glass_press_stretch: "normal" | "none";
  performance_mode: boolean;
  visualizer_source: "auto" | "simulated" | "loopback";
  auto_artwork_lookup: boolean;
  last_port: string;
}

export const defaultDesktopSettings: DesktopSettings = {
  language: "fa", sidebar_mode: "expanded", player_layout: "center", backdrop_mode: "hybrid",
  album_backdrop: true, blur: 70, darkness: 55, saturation: 80, glow: 60, animations: true,
  ambient_motion: true, transition_ms: 450, transition_style: "fade", glass_transparency: 55,
  glass_tint_color: "#DCF4FF", glass_accent_color: "#43C5E5",
  glass_switch_on_color: "#30D158", glass_switch_off_color: "#8E8E93",
  edge_highlight: 60, refraction: true, refraction_strength: 50, glass_dispersion: 60,
  glass_depth: 30, glass_zoom: 100, glass_rim_shine: 100, glass_blur: 32, glass_variant: "regular",
  glass_corner_shape: "round", glass_press_stretch: "normal", performance_mode: false,
  visualizer_source: "auto", auto_artwork_lookup: true, last_port: "",
};

export interface LayoutElement {
  id: string;
  kind: "cover" | "title" | "artist" | "progress" | "clock" | "volume" | "visualizer" | "status" | "rgb" | "custom" | "shape";
  title: string;
  x: number; y: number; width: number; height: number;
  color: string; visible: boolean; z: number; opacity: number; font_size: number;
  rotation: number; border_radius: number; text_color: string; align: "left" | "center" | "right"; text: string;
}

export const initialLayout: LayoutElement[] = [
  { id: "cover-1", kind: "cover", title: "Album Cover", x: 16, y: 22, width: 104, height: 104, color: "#173a58", visible: true, z: 1, opacity: 100, font_size: 9, rotation: 0, border_radius: 10, text_color: "#f0fbff", align: "center", text: "" },
  { id: "title-1", kind: "title", title: "Track Title", x: 132, y: 30, width: 176, height: 28, color: "#00000000", visible: true, z: 2, opacity: 100, font_size: 16, rotation: 0, border_radius: 0, text_color: "#f0fbff", align: "left", text: "" },
  { id: "artist-1", kind: "artist", title: "Artist", x: 132, y: 62, width: 176, height: 20, color: "#00000000", visible: true, z: 3, opacity: 100, font_size: 11, rotation: 0, border_radius: 0, text_color: "#9fb6cc", align: "left", text: "" },
  { id: "visualizer-1", kind: "visualizer", title: "Visualizer", x: 132, y: 90, width: 176, height: 38, color: "#2aa9c9", visible: true, z: 4, opacity: 100, font_size: 9, rotation: 0, border_radius: 3, text_color: "#f0fbff", align: "center", text: "" },
  { id: "progress-1", kind: "progress", title: "Progress", x: 16, y: 150, width: 288, height: 8, color: "#2aa9c9", visible: true, z: 5, opacity: 100, font_size: 9, rotation: 0, border_radius: 4, text_color: "#f0fbff", align: "center", text: "" },
  { id: "clock-1", kind: "clock", title: "Clock", x: 16, y: 172, width: 88, height: 26, color: "#00000000", visible: true, z: 6, opacity: 100, font_size: 15, rotation: 0, border_radius: 0, text_color: "#f0fbff", align: "left", text: "" },
  { id: "status-1", kind: "status", title: "BT Status", x: 112, y: 174, width: 108, height: 22, color: "#134a3e", visible: true, z: 7, opacity: 100, font_size: 10, rotation: 0, border_radius: 11, text_color: "#7ff0c8", align: "center", text: "" },
  { id: "volume-1", kind: "volume", title: "Volume", x: 228, y: 174, width: 76, height: 22, color: "#173a58", visible: true, z: 8, opacity: 100, font_size: 10, rotation: 0, border_radius: 11, text_color: "#f0fbff", align: "center", text: "" },
];
