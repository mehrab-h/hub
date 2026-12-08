from __future__ import annotations

import argparse
import json
from pathlib import Path

try:
    from PySide6.QtCore import QSettings
except ImportError as exc:
    raise SystemExit("PySide6 is required. Run this with the existing Audio Hub desktop Python environment.") from exc

DESKTOP_KEYS = (
    "language", "sidebar_mode", "player_layout", "backdrop_mode", "album_backdrop", "blur", "darkness",
    "saturation", "glow", "animations", "ambient_motion", "transition_ms", "transition_style",
    "glass_transparency", "edge_highlight", "refraction", "refraction_strength", "glass_dispersion",
    "glass_depth", "glass_zoom", "glass_rim_shine", "glass_blur", "glass_variant", "glass_corner_shape",
    "glass_press_stretch", "performance_mode", "visualizer_source", "auto_artwork_lookup", "last_port",
)


def main() -> None:
    parser = argparse.ArgumentParser(description="Export legacy Audio Hub Qt QSettings for the React desktop app.")
    parser.add_argument("-o", "--output", type=Path, default=Path("audiohub-qt-migration.json"))
    args = parser.parse_args()

    store = QSettings("Audio Hub", "Audio Hub Desktop")
    store.sync()
    desktop = {key: store.value(f"desktop/{key}") for key in DESKTOP_KEYS if store.contains(f"desktop/{key}")}
    def read_first(keys: tuple[str, ...], default: object) -> object:
        for key in keys:
            if store.contains(key):
                return store.value(key)
        return default

    data = {
        "format": "audiohub-qt-migration",
        "formatVersion": 1,
        "desktopSettings": desktop,
        "designerProfiles": read_first(("designer/profiles", "designer/layout_profiles"), "{}"),
        "activeProfile": str(read_first(("designer/active_profile", "designer/active"), "Default")),
        "customWidgets": read_first(("widgets/custom", "widgets/custom_widgets"), "[]"),
        "widgetBoard": read_first(("widgets/board", "widgets/board_items"), "[]"),
        "lastPage": str(read_first(("ui/last_page", "ui/page"), "player")),
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(data, ensure_ascii=False, indent=2, default=str), encoding="utf-8")
    print(f"Exported Audio Hub Qt preferences to: {args.output.resolve()}")
    print("The Qt application and its settings were not changed.")


if __name__ == "__main__":
    main()
