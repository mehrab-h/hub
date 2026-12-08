#include "display_engine.h"

#include <Arduino.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <TJpg_Decoder.h>
#include <ArabicGFX.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>

#include "board_config.h"
#include "S3_Backlight.h"
#include "ArabicFont_Vazirmatn16.h"
#include "fonts_generated/ArabicFont_Vazirmatn10.h"
#include "fonts_generated/ArabicFont_Vazirmatn12.h"
#include "fonts_generated/ArabicFont_SpotifyLike8.h"
#include "fonts_generated/ArabicFont_SpotifyLike10.h"
#include "fonts_generated/ArabicFont_SpotifyLike12.h"
#include "fonts_generated/ArabicFont_SpotifyLike18B.h"
#include "fonts_generated/ArabicFont_SpotifyLike24B.h"
#include "fonts_generated/ArabicFont_NotoSansArabic10.h"
#include "fonts_generated/ArabicFont_NotoSansArabic12.h"
#include "fonts_generated/ArabicFont_NotoSansArabic16.h"
#include "fonts_generated/ArabicFont_Amiri10.h"
#include "fonts_generated/ArabicFont_Amiri12.h"
#include "fonts_generated/ArabicFont_Amiri16.h"
#include "jpeg_color_test.h"
#include "logo_mark.h"
#include "status_icons.h"
#include "internal_clock.h"
#include "backdrop_blur.h"
#include "jpeg_resampler.h"
#include <esp_heap_caps.h>

namespace {

TFT_eSPI tft;
TFT_eSprite leftRailSprite(&tft);
ArabicGFX arabic(192);
bool displayReady = false;
bool persianReady = false;
bool colorTestActive = false;
bool leftRailSpriteReady = false;
bool leftRailSpriteDirty = true;

// Stage 6.9: blurred + zoomed album-art backdrop for Home / Music Player.
// The 320x240 RGB565 buffer lives in PSRAM; when it is unavailable every page
// simply keeps the flat neutral canvas used by the previous stages.
uint16_t* backdropPixels = nullptr;
uint8_t backdropGrid[Backdrop::GRID_BYTES];
// Persistent scratch memory: never place the backdrop renderer workspace on loopTask stack.
Backdrop::RenderWorkspace backdropRenderWorkspace;
bool backdropGridValid = false;
bool backdropBufferStale = true;
bool backdropRepaintPending = false;
uint32_t backdropGeneration = UINT32_MAX;

constexpr int16_t SCREEN_W = 320;
constexpr int16_t SCREEN_H = 240;
uint16_t C_BG = 0x0008;
// Header/logo backing stays neutral; album colours must never tint the brand mark.
uint16_t C_HEADER_BG = 0x0008;
uint16_t C_BG2 = 0x10A3;
uint16_t C_PANEL = 0x10A3;
uint16_t C_PANEL2 = 0x2128;
uint16_t C_BORDER = 0x2946;
uint16_t C_WHITE = 0xFFFF;
uint16_t C_MUTED = 0xBDF7;
uint16_t C_DIM = 0x632C;
uint16_t C_CYAN = 0x07FF;
uint16_t C_CYAN_DARK = 0x05D7;
uint16_t C_PURPLE = 0x8010; // deep purple, avoids magenta/pink cast
uint16_t C_GREEN = 0x05A0;
uint16_t C_ORANGE = 0xFBE0;
uint16_t C_RED = 0xE800;

// Album-art palette is captured from decoded RGB565 tiles, then eased into
// the UI accent/background glow without clearing the full screen.
bool coverPaletteCaptureActive = false;
uint32_t coverPaletteR = 0;
uint32_t coverPaletteG = 0;
uint32_t coverPaletteB = 0;
uint32_t coverPaletteSamples = 0;
uint32_t coverPaletteAllR = 0;
uint32_t coverPaletteAllG = 0;
uint32_t coverPaletteAllB = 0;
uint32_t coverPaletteAllSamples = 0;
uint16_t coverAccentTarget = 0x07FF;
uint16_t coverAccentStart = 0x07FF;
uint32_t coverAccentTransitionAt = 0;
uint32_t lastCoverAccentPaintAt = 0;
bool coverAccentTransitionActive = false;
constexpr uint16_t COVER_ACCENT_TRANSITION_MS = 1100;
constexpr uint16_t COVER_ACCENT_PAINT_INTERVAL_MS = 32;

Preferences uiPreferences;
bool uiPreferencesReady = false;
bool darkModeEnabled = true;
bool settingsItemEditMode = false;
bool backlightSavePending = false;
uint32_t backlightSaveRequestedAt = 0;
constexpr uint16_t BACKLIGHT_SAVE_DEBOUNCE_MS = 700;

DisplayEngine::RgbLightingConfig rgbProfile{};
uint16_t rgbHueDegrees = 198;
bool rgbProfilePending = false;
bool rgbProfileInFlight = false;
bool rgbSavePending = false;
uint32_t rgbSaveRequestedAt = 0;
constexpr uint16_t RGB_SAVE_DEBOUNCE_MS = 700;
int16_t rgbSelectedRow = 0;
bool rgbLinkConnected = false;
bool rgbStatusKnown = false;
bool rgbHardwareReady = false;
bool rgbCommandAccepted = false;
bool rgbCommandResultKnown = false;
uint16_t rgbRemoteLedCount = 0;
uint32_t lastRgbPreviewAt = 0;
uint16_t rgbPreviewLastPixels[24] = {};
bool rgbPreviewInitialized = false;
uint8_t rgbPreviewLastEffect = 0xFF;
bool rgbPreviewLastEnabled = false;
int16_t rgbPreviewLastPanelX = -1;
int16_t rgbPreviewLastPanelW = -1;
DisplayEngine::PhoneStatus phoneStatus{};
int16_t lastPhoneMinutePainted = -1;

void scheduleRgbPreferenceSave() {
    if (!uiPreferencesReady) return;
    rgbSavePending = true;
    rgbSaveRequestedAt = millis();
}

void serviceRgbPreferenceSave() {
    if (!rgbSavePending || !uiPreferencesReady) return;
    if (millis() - rgbSaveRequestedAt < RGB_SAVE_DEBOUNCE_MS) return;
    uiPreferences.putBool("rgb_on", rgbProfile.enabled);
    uiPreferences.putUChar("rgb_fx", rgbProfile.effect);
    uiPreferences.putUShort("rgb_hue", rgbHueDegrees);
    uiPreferences.putUChar("rgb_br", rgbProfile.brightness);
    uiPreferences.putUChar("rgb_sp", rgbProfile.speed);
    uiPreferences.putUChar("rgb_sn", rgbProfile.sensitivity);
    rgbSavePending = false;
    Serial.printf("[RGB UI] Profile saved | power=%s effect=%u hue=%u brightness=%u speed=%u sensitivity=%u\n",
                  rgbProfile.enabled ? "ON" : "OFF",
                  static_cast<unsigned>(rgbProfile.effect),
                  static_cast<unsigned>(rgbHueDegrees),
                  static_cast<unsigned>(rgbProfile.brightness),
                  static_cast<unsigned>(rgbProfile.speed),
                  static_cast<unsigned>(rgbProfile.sensitivity));
}

void scheduleBacklightPreferenceSave() {
    if (!uiPreferencesReady) return;
    backlightSavePending = true;
    backlightSaveRequestedAt = millis();
}

void serviceBacklightPreferenceSave() {
    if (!backlightSavePending || !uiPreferencesReady) return;
    if (millis() - backlightSaveRequestedAt < BACKLIGHT_SAVE_DEBOUNCE_MS) return;
    uiPreferences.putUChar("bl", Backlight::getBrightness());
    backlightSavePending = false;
    Serial.printf("[Backlight] Saved brightness=%u\n",
                  static_cast<unsigned int>(Backlight::getBrightness()));
}

uint16_t rgbColor565(uint8_t red, uint8_t green, uint8_t blue) {
    return static_cast<uint16_t>(((red & 0xF8U) << 8U) |
                                 ((green & 0xFCU) << 3U) |
                                 (blue >> 3U));
}

void rgbHueToRgb(uint16_t hue, uint8_t& red, uint8_t& green, uint8_t& blue) {
    hue = static_cast<uint16_t>(hue % 360U);
    const uint8_t sector = static_cast<uint8_t>(hue / 60U);
    const uint8_t fraction = static_cast<uint8_t>((hue % 60U) * 255U / 60U);
    const uint8_t falling = static_cast<uint8_t>(255U - fraction);
    switch (sector) {
        case 0: red = 255; green = fraction; blue = 0; break;
        case 1: red = falling; green = 255; blue = 0; break;
        case 2: red = 0; green = 255; blue = fraction; break;
        case 3: red = 0; green = falling; blue = 255; break;
        case 4: red = fraction; green = 0; blue = 255; break;
        default: red = 255; green = 0; blue = falling; break;
    }
}

DisplayEngine::RgbLightingConfig currentRgbProfile() {
    DisplayEngine::RgbLightingConfig result = rgbProfile;
    rgbHueToRgb(rgbHueDegrees, result.red, result.green, result.blue);
    return result;
}

bool sameRgbProfile(const DisplayEngine::RgbLightingConfig& a,
                    const DisplayEngine::RgbLightingConfig& b) {
    return a.enabled == b.enabled && a.effect == b.effect &&
           a.brightness == b.brightness && a.speed == b.speed &&
           a.red == b.red && a.green == b.green && a.blue == b.blue &&
           a.sensitivity == b.sensitivity;
}

void markRgbProfileChanged() {
    rgbProfilePending = true;
    rgbProfileInFlight = false;
    rgbCommandAccepted = false;
    rgbCommandResultKnown = false;
    scheduleRgbPreferenceSave();
}

uint16_t blend565(uint16_t from, uint16_t to, uint8_t amount) {
    const uint8_t fr = static_cast<uint8_t>((from >> 11) & 0x1F);
    const uint8_t fg = static_cast<uint8_t>((from >> 5) & 0x3F);
    const uint8_t fb = static_cast<uint8_t>(from & 0x1F);
    const uint8_t tr = static_cast<uint8_t>((to >> 11) & 0x1F);
    const uint8_t tg = static_cast<uint8_t>((to >> 5) & 0x3F);
    const uint8_t tb = static_cast<uint8_t>(to & 0x1F);
    const uint8_t r = static_cast<uint8_t>((static_cast<uint16_t>(fr) * (255U - amount) + static_cast<uint16_t>(tr) * amount + 127U) / 255U);
    const uint8_t g = static_cast<uint8_t>((static_cast<uint16_t>(fg) * (255U - amount) + static_cast<uint16_t>(tg) * amount + 127U) / 255U);
    const uint8_t b = static_cast<uint8_t>((static_cast<uint16_t>(fb) * (255U - amount) + static_cast<uint16_t>(tb) * amount + 127U) / 255U);
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

void render();
void renderVolumeOverlay();
void drawNowBar(const AudioHubState::PlaybackInfo& info);

bool coverAccentValid = false;
uint16_t coverAccentColor = 0x07FF;
bool themeRenderPending = false;

// On the light theme the album colour is darkened so text stays readable.
uint16_t themedAccent(uint16_t accent) {
    return darkModeEnabled ? accent : blend565(accent, 0x0000, 90);
}

// Keep structural surfaces neutral in both themes. Album art colours are
// reserved for compact accents (icons, slim indicators and selected strokes),
// never used to tint every menu/card surface.
void deriveAccentTheme() {
    C_BG = darkModeEnabled ? 0x0008 : 0xEF7D;
    C_HEADER_BG = darkModeEnabled ? 0x0008 : 0xEF7D;
    if (darkModeEnabled) {
        C_BG2 = 0x1083;       // neutral deep navy-gray
        C_PANEL = 0x18C4;     // neutral glass base
        C_PANEL2 = 0x2947;    // selected surface, still neutral
        C_BORDER = 0x4208;    // restrained slate border
        C_CYAN_DARK = blend565(0x18C4, C_CYAN, 92);
    } else {
        C_BG2 = 0xDEDB;       // neutral light gray
        C_PANEL = 0xF7BE;     // soft off-white
        C_PANEL2 = 0xD69A;    // selected light surface
        C_BORDER = 0x9CF3;    // neutral gray border
        C_CYAN_DARK = blend565(0x8410, C_CYAN, 112);
    }
}

void beginCoverAccentTransition(uint16_t target) {
    coverAccentColor = target;
    coverAccentValid = true;
    coverAccentStart = C_CYAN;
    coverAccentTarget = themedAccent(target);
    coverAccentTransitionAt = millis();
    coverAccentTransitionActive = true;
}

void applyColorTheme() {
    if (darkModeEnabled) {
        C_WHITE = 0xFFFF;
        C_MUTED = 0xBDF7;
        C_DIM = 0x632C;
        C_PURPLE = 0x8010;
        C_GREEN = 0x05A0;
        C_ORANGE = 0xFBE0;
        C_RED = 0xE800;
    } else {
        C_WHITE = 0x0841;
        C_MUTED = 0x52AA;
        C_DIM = 0x8410;
        C_PURPLE = 0x7015;
        C_GREEN = 0x04A0;
        C_ORANGE = 0xF980;
        C_RED = 0xD080;
    }
    const uint16_t fallback = darkModeEnabled ? 0x07FF : 0x039F;
    C_CYAN = coverAccentValid ? themedAccent(coverAccentColor) : fallback;
    deriveAccentTheme();
    backdropBufferStale = true; // neutral base colour changes with the theme
}

constexpr int16_t HEADER_H = 38;
constexpr int16_t COVER_X = 8;
constexpr int16_t COVER_Y = 48;
constexpr int16_t COVER_SIZE = 144;
constexpr int16_t PROGRESS_X = 16;
constexpr int16_t PROGRESS_Y = 198;
constexpr int16_t PROGRESS_W = 288;
constexpr int16_t PROGRESS_H = 6;
constexpr uint32_t OVERLAY_LIFETIME_MS = 1700;

// Stage 6.9: one rounded glass card holds cover, track text and progress.
constexpr int16_t PLAYER_CARD_X = 8;
constexpr int16_t PLAYER_CARD_Y = 48;
constexpr int16_t PLAYER_CARD_W = 304;
constexpr int16_t PLAYER_CARD_H = 144;
constexpr int16_t PLAYER_CARD_R = 14; // match the 14px top Now Bar and bottom status pill
// Connection status lives on its own slim glass pill below the card.
constexpr int16_t STATUS_PILL_X = 8;
constexpr int16_t STATUS_PILL_Y = 203;
constexpr int16_t STATUS_PILL_W = 304;
constexpr int16_t STATUS_PILL_H = 28;

const char* const MENU_ITEMS[] = {
    "Home", "Music Player", "Details", "Equalizer",
    "Visual", "RGB Light", "Input", "PC Link", "Settings"
};
const char* const MENU_ITEMS_FA[] = {
    "خانه", "موزیک پلیر", "جزئیات", "اکولایزر",
    "موج‌نما", "نور RGB", "ورودی", "رایانه", "تنظیمات"
};
constexpr uint8_t MENU_COUNT = sizeof(MENU_ITEMS) / sizeof(MENU_ITEMS[0]);
// Display Studio is temporarily hidden from the main navigation. Its useful
// backlight and theme controls remain under Settings > Display.
const DisplayEngine::Page MENU_PAGES[MENU_COUNT] = {
    DisplayEngine::Page::Home,
    DisplayEngine::Page::NowPlaying,
    DisplayEngine::Page::Details,
    DisplayEngine::Page::Equalizer,
    DisplayEngine::Page::Visualizer,
    DisplayEngine::Page::RgbLighting,
    DisplayEngine::Page::InputSelector,
    DisplayEngine::Page::PcLauncher,
    DisplayEngine::Page::Settings
};
const uint8_t MENU_ICON_IDS[MENU_COUNT] = {0, 1, 2, 3, 4, 5, 7, 8, 9};

int16_t menuIndexForPage(DisplayEngine::Page page) {
    for (uint8_t i = 0; i < MENU_COUNT; ++i) {
        if (MENU_PAGES[i] == page) return static_cast<int16_t>(i);
    }
    return 0; // Hidden/unmapped pages fall back to Home in the navigation highlight.
}

// The slim 48px rail uses compact one-word labels to protect the player canvas.
const char* const MENU_RAIL_ITEMS[] = {
    "Home", "Player", "Details", "EQ",
    "Visual", "RGB", "Input", "PC Link", "Settings"
};
const char* const MENU_RAIL_ITEMS_FA[] = {
    "خانه", "پلیر", "جزئیات", "اکو",
    "موج‌نما", "نور", "ورودی", "رایانه", "تنظیم"
};

DisplayEngine::Page activePage = DisplayEngine::Page::Home;
bool sidebarOpen = false;
bool sidebarClosing = false;
bool sidebarAnimating = false;
uint8_t menuContentMode = 2; // 0=icons only, 1=names only, 2=icon + name
uint8_t menuLayout = 0; // 0=GRID, 1=LIST, 2=LEFT RAIL
uint8_t animationMode = 1; // 0=OFF, 1=SMOOTH, 2=FAST
uint8_t uiLanguage = 0; // 0=ENGLISH, 1=PERSIAN
uint8_t menuFontSize = 0; // 0=COMPACT, 1=STANDARD
uint8_t persianFontStyle = 0; // 0=NOTO SANS ARABIC, 1=VAZIRMATN, 2=AMIRI
uint8_t persianTextSize = 0; // 0=COMPACT, 1=STANDARD
uint8_t englishMenuFont = 0; // 0=FONT2, 1=FONT4, 2=FONT6
uint8_t englishFontFamily = 0; // 0=original TFT font, 1=DM Sans bitmap font
int16_t settingsSectionSelection = 0;
int16_t settingsItemSelection = 0;
bool settingsInsideSection = false;
int16_t menuSelection = 0;
int16_t menuScroll = 0;
int16_t leftRailOffset = -48;
int16_t overlayRevealWidth = 0;
int16_t sidebarAnimationFrom = 0;
int16_t sidebarAnimationTo = 0;
int16_t lastLeftRailDrawOffset = -48;
uint32_t sidebarAnimationAt = 0;
uint16_t sidebarAnimationDuration = 240;
uint32_t lastSidebarActivityAt = 0;
bool sidebarAutoClosed = false;
bool sidebarAutoClosePending = false;

constexpr int16_t LEFT_RAIL_W = 48;          // Narrow rail borrowed from the Cloud design
constexpr int16_t LEFT_RAIL_VISIBLE_ROWS = 5;
constexpr int16_t RAIL_ROW_H = 34;
constexpr int16_t RAIL_ROW_STEP = 37;
constexpr int16_t RAIL_ITEM_X = 4;
constexpr int16_t RAIL_ITEM_W = LEFT_RAIL_W - 8;
constexpr int16_t RAIL_ICON_SIZE = 16;

// Compact player card, used while the left rail is open.
constexpr int16_t COMPACT_CARD_X = LEFT_RAIL_W + 6;
constexpr int16_t COMPACT_CARD_Y = 48;
constexpr int16_t COMPACT_CARD_W = 312 - COMPACT_CARD_X;
constexpr int16_t COMPACT_CARD_H = 154;
constexpr int16_t COMPACT_COVER_X = COMPACT_CARD_X + 8;
constexpr int16_t COMPACT_COVER_Y = 56;
constexpr int16_t COMPACT_COVER_SIZE = 92;
constexpr int16_t COMPACT_INFO_X = COMPACT_COVER_X + COMPACT_COVER_SIZE + 10;
constexpr int16_t COMPACT_BAR_X = COMPACT_COVER_X + 6;
constexpr int16_t COMPACT_BAR_W = 306 - COMPACT_BAR_X;
constexpr int16_t COMPACT_PILL_Y = 207;
constexpr int16_t COMPACT_PILL_H = 26;
constexpr int16_t OVERLAY_VISIBLE_ROWS = 4;

bool isLeftRailActive() { return sidebarOpen && menuLayout == 2; }
int16_t contentPanelX() {
    if (isLeftRailActive()) return LEFT_RAIL_W + 6;
    return sidebarOpen ? 120 : 14;
}
int16_t contentPanelWidth() {
    if (isLeftRailActive()) return 240;
    return sidebarOpen ? 190 : 292;
}

AudioHubState::PlaybackInfo lastInfo{};
bool haveInfo = false;

const uint8_t* albumArt = nullptr;
uint32_t albumArtLength = 0;
uint32_t albumArtGeneration = 0;
bool albumArtValid = false;

bool volumeOverlayVisible = false;
int16_t overlayVolume = -1;
uint8_t playbackOverlayCommand = 0;
bool playbackOverlayVisible = false;
uint32_t overlayStartedAt = 0;
uint32_t lastProgressAt = 0;
uint32_t lastMarqueeAt = 0;
uint32_t lastNowBarAnimationAt = 0;
uint32_t lastCompactProgressAt = 0;
struct ProgressCache {
    int16_t fill;
    uint32_t positionSecond;
    uint32_t durationSecond;
};
ProgressCache fullProgressCache = {-1, UINT32_MAX, UINT32_MAX};
ProgressCache compactProgressCache = {-1, UINT32_MAX, UINT32_MAX};

int16_t jpgOffsetX = 0;
int16_t jpgOffsetY = 0;
bool jpgResampleActive = false;
uint16_t* jpgResampleBuffer = nullptr;
uint16_t jpgSourceWidth = 0;
uint16_t jpgSourceHeight = 0;
uint16_t jpgTargetWidth = 0;
uint16_t jpgTargetHeight = 0;
bool uiClipActive = false;
int16_t uiClipX = 0;
int16_t uiClipY = 0;
int16_t uiClipW = 0;
int16_t uiClipH = 0;
// Single scanline scratch buffer: translucent UI compositing stays off loopTask stack.
uint16_t glassTileBuffer[SCREEN_W * 8];

bool backdropActive();
void fillBackdropGlassRect(int16_t x, int16_t y, int16_t w, int16_t h,
                           uint16_t tint, uint8_t tintAmount);
void fillBackdropGlassRoundRect(int16_t x, int16_t y, int16_t w, int16_t h,
                                int16_t radius, uint16_t tint, uint8_t tintAmount);
void drawPlayerCardOutline();
void drawNowBarBars(const AudioHubState::PlaybackInfo& info);
void invalidateTextCache();
void drawHomeCompact(const AudioHubState::PlaybackInfo& info);
void paintPlayerInfoSurface();
void drawHomeInfoCard(const AudioHubState::PlaybackInfo& info);
void drawStatusPill(int16_t x, int16_t y, int16_t w, int16_t h);
void drawFullStatusRow(const AudioHubState::PlaybackInfo& info);

void paintCoverAccentDecorations() {
    // Animate only thin accents. Never clear or redraw title/artist during the fade.
    if (sidebarOpen) { leftRailSpriteDirty = true; return; }
    if (activePage != DisplayEngine::Page::Home && activePage != DisplayEngine::Page::NowPlaying) return;
    drawPlayerCardOutline();
    tft.drawFastHLine(10, 36, 300, C_BORDER);
    tft.drawFastHLine(8, 37, SCREEN_W - 16, C_CYAN_DARK);
    tft.drawRoundRect(STATUS_PILL_X, STATUS_PILL_Y, STATUS_PILL_W, STATUS_PILL_H,
                      static_cast<int16_t>(STATUS_PILL_H / 2), C_BORDER);
    drawNowBarBars(lastInfo);
    if (!volumeOverlayVisible) tft.fillCircle(309, 29, 2, C_CYAN);
}

void repaintCoverAccentFinal() {
    if (activePage != DisplayEngine::Page::Home && activePage != DisplayEngine::Page::NowPlaying) {
        themeRenderPending = true;
        return;
    }
    if (sidebarOpen) { leftRailSpriteDirty = true; return; }
    // Any card clear invalidates the marquee cache before text is repainted.
    invalidateTextCache();
    fullProgressCache = {-1, UINT32_MAX, UINT32_MAX};
    compactProgressCache = {-1, UINT32_MAX, UINT32_MAX};
    if (isLeftRailActive()) {
        drawHomeCompact(lastInfo);
    } else {
        paintPlayerInfoSurface();
        drawHomeInfoCard(lastInfo);
        drawStatusPill(STATUS_PILL_X, STATUS_PILL_Y, STATUS_PILL_W, STATUS_PILL_H);
        drawFullStatusRow(lastInfo);
    }
    drawNowBar(lastInfo);
    drawPlayerCardOutline();
    tft.drawFastHLine(10, 36, 300, C_BORDER);
    tft.drawFastHLine(8, 37, SCREEN_W - 16, C_CYAN_DARK);
}

void updateCoverAccentTransition() {
    if ((themeRenderPending || backdropRepaintPending) && !sidebarAnimating && !sidebarClosing) {
        themeRenderPending = false;
        backdropRepaintPending = false;
        render();
        return;
    }
    if (!coverAccentTransitionActive) return;
    const uint32_t elapsed = millis() - coverAccentTransitionAt;
    if (elapsed >= COVER_ACCENT_TRANSITION_MS) {
        C_CYAN = coverAccentTarget;
        deriveAccentTheme();
        coverAccentTransitionActive = false;
        leftRailSpriteDirty = true;
        repaintCoverAccentFinal();
        return;
    }
    const uint32_t t = (elapsed * 1000UL) / COVER_ACCENT_TRANSITION_MS;
    const uint32_t eased = (t * t * (3000UL - 2UL * t)) / 1000000UL;
    const uint8_t amount = static_cast<uint8_t>((eased * 255UL) / 1000UL);
    C_CYAN = blend565(coverAccentStart, coverAccentTarget, amount);
    // Keep C_PANEL/C_PANEL2 stable during the fade. Only edge accents animate;
    // the expensive content and text regions are redrawn exactly once at completion.
    if (millis() - lastCoverAccentPaintAt >= COVER_ACCENT_PAINT_INTERVAL_MS) {
        paintCoverAccentDecorations();
        lastCoverAccentPaintAt = millis();
    }
}

bool jpgOutput(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
    if (bitmap == nullptr) return false;

    if (coverPaletteCaptureActive) {
        const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
        for (size_t i = 0; i < pixelCount; i += 7) {
            // The decoder buffer is byte swapped (setSwapBytes(true)); convert to native
            // RGB565 before reading channels, otherwise the hues are scrambled.
            const uint16_t pixel = Backdrop::COVER_BUFFER_IS_BYTE_SWAPPED
                ? Backdrop::swap16(bitmap[i]) : bitmap[i];
            const uint8_t r5 = static_cast<uint8_t>((pixel >> 11) & 0x1F);
            const uint8_t g6 = static_cast<uint8_t>((pixel >> 5) & 0x3F);
            const uint8_t b5 = static_cast<uint8_t>(pixel & 0x1F);
            const uint8_t r = static_cast<uint8_t>((r5 * 255U) / 31U);
            const uint8_t g = static_cast<uint8_t>((g6 * 255U) / 63U);
            const uint8_t b = static_cast<uint8_t>((b5 * 255U) / 31U);
            uint8_t hi = r;
            if (g > hi) hi = g;
            if (b > hi) hi = b;
            uint8_t lo = r;
            if (g < lo) lo = g;
            if (b < lo) lo = b;
            if (hi >= 28) {
                coverPaletteAllR += r;
                coverPaletteAllG += g;
                coverPaletteAllB += b;
                ++coverPaletteAllSamples;
            }
            // Prefer chromatic pixels; neutral covers use the non-dark fallback average.
            if (hi < 38 || hi - lo < 22) continue;
            coverPaletteR += r;
            coverPaletteG += g;
            coverPaletteB += b;
            ++coverPaletteSamples;
        }
    }

    // In resample mode TJpg_Decoder decodes at full resolution, while this
    // callback copies the exact source samples needed by the target-size image.
    // This avoids the decoder's 1/2/4/8 scale steps, which previously made a
    // 200px cover jump from 200px to 100px instead of fitting the exact 144px frame.
    if (jpgResampleActive && jpgResampleBuffer != nullptr &&
        jpgSourceWidth > 0 && jpgSourceHeight > 0 &&
        jpgTargetWidth > 0 && jpgTargetHeight > 0) {
        // Visit only target pixels mapped to this decoder tile. The previous
        // implementation scanned the entire target image for every 16x16 tile,
        // multiplying S3 work by the number of JPEG callback tiles.
        JpegResampler::copyTile(jpgSourceWidth, jpgSourceHeight,
                                jpgTargetWidth, jpgTargetHeight,
                                x, y, w, h, bitmap, jpgResampleBuffer);
        return true;
    }

    // TJpg_Decoder is configured with setSwapBytes(true), matching the
    // standard TFT_eSPI callback path. Do not reinterpret RGB565 channel bits.
    tft.pushImage(x + jpgOffsetX, y + jpgOffsetY, w, h, bitmap);
    return true;
}

// Restrict drawing to a box, intersected with the active slide-animation clip.
// Every text helper uses this pair so a label drawn while the menu is sliding in
// never leaks outside the revealed area (the old code reset to full screen).
bool enterBox(int16_t x, int16_t y, int16_t w, int16_t h) {
    int16_t x1 = static_cast<int16_t>(x + w);
    int16_t y1 = static_cast<int16_t>(y + h);
    if (uiClipActive) {
        if (x < uiClipX) x = uiClipX;
        if (y < uiClipY) y = uiClipY;
        if (x1 > uiClipX + uiClipW) x1 = static_cast<int16_t>(uiClipX + uiClipW);
        if (y1 > uiClipY + uiClipH) y1 = static_cast<int16_t>(uiClipY + uiClipH);
    }
    if (x1 <= x || y1 <= y) return false;
    tft.setViewport(x, y, static_cast<int16_t>(x1 - x), static_cast<int16_t>(y1 - y), false);
    return true;
}

void leaveBox() {
    if (uiClipActive) tft.setViewport(uiClipX, uiClipY, uiClipW, uiClipH, false);
    else tft.setViewport(0, 0, SCREEN_W, SCREEN_H, false);
}

// Forward declarations for the optional English bitmap-font adapter.
void uiSetTextDatum(TFT_eSPI& canvas, uint8_t datum);
void uiSetTextColor(TFT_eSPI& canvas, uint16_t fg, uint16_t bg,
                    bool transparentBackground = false);
int16_t uiTextWidth(const char* text, uint8_t fontId);
int16_t uiFontHeight(uint8_t fontId);
int16_t uiDrawString(TFT_eSPI& canvas, const char* text, int16_t x, int16_t y,
                     uint8_t fontId);

void drawEnglish(const char* value, int16_t x, int16_t y, uint16_t color,
                 uint8_t font = 2, uint16_t background = C_BG) {
    if (value == nullptr) return;
    uiSetTextDatum(tft, TL_DATUM);
    uiSetTextColor(tft, color, background, backdropActive());
    tft.setTextWrap(false);
    // Render once. Offset overprinting caused doubled edges and uneven glyph weight.
    uiDrawString(tft, value, x, y, font);
}

int16_t marqueeOffset(int16_t overflow) {
    if (overflow <= 0) return 0;
    constexpr uint32_t PAUSE_MS = 900;
    constexpr uint32_t PIXEL_STEP_MS = 24;
    const uint32_t travelMs = static_cast<uint32_t>(overflow) * PIXEL_STEP_MS;
    const uint32_t period = PAUSE_MS * 2U + travelMs;
    const uint32_t phase = millis() % period;
    if (phase <= PAUSE_MS) return 0;
    if (phase < PAUSE_MS + travelMs)
        return static_cast<int16_t>((phase - PAUSE_MS) / PIXEL_STEP_MS);
    return overflow;
}

struct TextCacheEntry {
    int16_t x;
    int16_t y;
    int16_t offset;
    bool used;
    char text[96];
};
TextCacheEntry textCache[12];

void invalidateTextCache() {
    for (TextCacheEntry& e : textCache) e.used = false;
}

// True when the same text at the same scroll offset is already on screen,
// so the region is not erased and redrawn every tick (this removes the flicker).
bool textCacheHit(int16_t x, int16_t y, int16_t offset, const char* value) {
    TextCacheEntry* slot = nullptr;
    for (TextCacheEntry& e : textCache) {
        if (e.used && e.x == x && e.y == y) { slot = &e; break; }
    }
    if (slot != nullptr && slot->offset == offset &&
        strncmp(slot->text, value, sizeof(slot->text) - 1) == 0) {
        return true;
    }
    if (slot == nullptr) {
        for (TextCacheEntry& e : textCache) {
            if (!e.used) { slot = &e; break; }
        }
    }
    if (slot == nullptr) slot = &textCache[0];
    slot->used = true;
    slot->x = x;
    slot->y = y;
    slot->offset = offset;
    strncpy(slot->text, value, sizeof(slot->text) - 1);
    slot->text[sizeof(slot->text) - 1] = '\0';
    return false;
}

void drawMarqueeEnglish(const char* value, int16_t x, int16_t y,
                        int16_t width, int16_t height, uint16_t color,
                        uint8_t font, uint16_t background, uint8_t glassSurfaceOpacity = 0) {
    if (value == nullptr || width <= 0 || height <= 0) return;
    const int16_t measured = uiTextWidth(value, font);
    const int16_t offset = marqueeOffset(measured - width);
    if (!enterBox(x, y, width, height)) return;
    if (textCacheHit(x, y, offset, value)) { leaveBox(); return; }
    const bool glass = backdropActive();
    if (glass && glassSurfaceOpacity > 0) {
        // Match the parent card's glass level; never stack a stronger patch.
        fillBackdropGlassRect(x, y, width, height, background, glassSurfaceOpacity);
    } else if (!glass && measured > width) {
        // A moving marquee must erase its previous glyph position. Static text
        // is left transparent so it cannot acquire a rectangular text halo.
        tft.fillRect(x, y, width, height, background);
    }
    uiSetTextDatum(tft, TL_DATUM);
    uiSetTextColor(tft, color, background, glass);
    tft.setTextWrap(false);
    uiDrawString(tft, value, static_cast<int16_t>(x - offset), y, font);
    leaveBox();
}

bool containsNonAscii(const char* value) {
    if (value == nullptr) return false;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(value); *p; ++p) {
        if (*p >= 0x80) return true;
    }
    return false;
}

// Remove invisible bidi/control formatting marks that some AVRCP metadata
// sources append around Persian text. Preserve U+200C ZWNJ because Persian
// orthography uses it to keep words and letter forms correct.
void sanitizePersian(const char* in, char* out, size_t size) {
    if (out == nullptr || size == 0) return;
    out[0] = '\0';
    if (in == nullptr) return;

    size_t o = 0;
    for (size_t i = 0; in[i] != '\0' && o + 1 < size; ) {
        const uint8_t c0 = static_cast<uint8_t>(in[i]);
        const uint8_t c1 = in[i + 1] ? static_cast<uint8_t>(in[i + 1]) : 0;
        const uint8_t c2 = (in[i + 1] && in[i + 2]) ? static_cast<uint8_t>(in[i + 2]) : 0;

        // Remove zero-width formatting marks and unsupported explicit bidi controls.
        // U+200C ZWNJ is deliberately preserved for correct Persian joining.
        if (c0 == 0xE2 && c1 == 0x80 &&
            (c2 == 0x8B || c2 == 0x8D || c2 == 0x8E || c2 == 0x8F ||
             c2 == 0xA8 || c2 == 0xA9 || c2 == 0xAA || c2 == 0xAB ||
             c2 == 0xAC || c2 == 0xAD || c2 == 0xAE)) {
            i += 3;
            continue;
        }
        // U+2060 word joiner and U+2066..U+2069 directional isolates.
        if (c0 == 0xE2 && c1 == 0x81 &&
            (c2 == 0xA0 || (c2 >= 0xA6 && c2 <= 0xA9))) {
            i += 3;
            continue;
        }
        // Non-breaking spaces are rendered as ordinary spaces by the display font.
        if ((c0 == 0xC2 && c1 == 0xA0) || (c0 == 0xE2 && c1 == 0x80 && c2 == 0xAF)) {
            if (o > 0 && out[o - 1] != ' ') out[o++] = ' ';
            i += (c0 == 0xC2) ? 2 : 3;
            continue;
        }
        // Arabic Letter Mark U+061C.
        if (c0 == 0xD8 && c1 == 0x9C) {
            i += 2;
            continue;
        }
        // Soft hyphen U+00AD.
        if (c0 == 0xC2 && c1 == 0xAD) {
            i += 2;
            continue;
        }
        // UTF-8 BOM / U+FEFF.
        if (c0 == 0xEF && c1 == 0xBB && c2 == 0xBF) {
            i += 3;
            continue;
        }
        // Normalize Arabic keyboard variants to the Persian codepoints used by metadata.
        // Arabic Yeh (U+064A) and Alef Maksura (U+0649) become Farsi Yeh (U+06CC).
        if (c0 == 0xD9 && (c1 == 0x8A || c1 == 0x89)) {
            if (o + 2 >= size) break;
            out[o++] = static_cast<char>(0xD9);
            out[o++] = static_cast<char>(0x8C);
            i += 2;
            continue;
        }
        // Arabic Kaf (U+0643) becomes Persian Keheh (U+06A9).
        if (c0 == 0xD9 && c1 == 0x83) {
            if (o + 2 >= size) break;
            out[o++] = static_cast<char>(0xDA);
            out[o++] = static_cast<char>(0xA9);
            i += 2;
            continue;
        }
        if (c0 < 0x20 || c0 == 0x7F) {
            if (o > 0 && out[o - 1] != ' ') out[o++] = ' ';
            ++i;
            continue;
        }
        out[o++] = in[i++];
    }
    while (o > 0 && out[o - 1] == ' ') --o;
    out[o] = '\0';
}

const ArabicFont* persianFontForPixels(uint8_t pixels) {
    // All three embedded families contain Persian extended glyphs, including گ and ی.
    switch (persianFontStyle) {
        case 1:
            if (pixels <= 10) return &ArabicFont_Vazirmatn10;
            if (pixels <= 12) return &ArabicFont_Vazirmatn12;
            return &ArabicFont_Vazirmatn16;
        case 2:
            if (pixels <= 10) return &ArabicFont_Amiri10;
            if (pixels <= 12) return &ArabicFont_Amiri12;
            return &ArabicFont_Amiri16;
        default:
            if (pixels <= 10) return &ArabicFont_NotoSansArabic10;
            if (pixels <= 12) return &ArabicFont_NotoSansArabic12;
            return &ArabicFont_NotoSansArabic16;
    }
}

const ArabicFont* selectedPersianFont() {
    return persianFontForPixels(persianTextSize == 0 ? 12 : 16);
}

const ArabicFont* selectedPersianFontForHeight(int16_t height) {
    const ArabicFont* font = selectedPersianFont();
    if (height > 0) {
        arabic.setFont(font);
        if (arabic.lineHeight() > height) {
            return persianFontForPixels(height >= 14 ? 12 : 10);
        }
    }
    return font;
}

const ArabicFont* selectedPersianMenuFontForHeight(int16_t height) {
    const ArabicFont* font = persianFontForPixels(menuFontSize == 0 ? 10 : 12);
    if (height > 0) {
        arabic.setFont(font);
        if (arabic.lineHeight() > height) return persianFontForPixels(10);
    }
    return font;
}

uint8_t selectedEnglishMenuFont() {
    switch (englishMenuFont) {
        case 1: return 4;
        case 2: return 6;
        default: return 2;
    }
}

// ---------------------------------------------------------------------------
// Localisation helpers
// ---------------------------------------------------------------------------
bool uiPersian() { return uiLanguage == 1 && persianReady; }

// Pick the string for the active interface language. English is also the
// fallback when the Persian shaper failed to start.
const char* tr(const char* en, const char* fa) {
    return (uiPersian() && fa != nullptr) ? fa : en;
}

// Shaping a Persian string is the most expensive thing the UI does, and the
// marquee asks for the same width every 24 ms. Remember recent widths.
struct WidthCacheEntry {
    const ArabicFont* font;
    uint32_t hash;
    uint16_t length;
    int16_t width;
    bool used;
};
WidthCacheEntry widthCache[16];
uint8_t widthCacheNext = 0;

int16_t persianTextWidth(const char* text) {
    if (text == nullptr) return 0;
    const ArabicFont* font = arabic.getFont();
    uint32_t hash = 2166136261UL;
    uint16_t length = 0;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(text); *p; ++p, ++length) {
        hash = (hash ^ *p) * 16777619UL;
    }
    for (const WidthCacheEntry& e : widthCache) {
        if (e.used && e.font == font && e.hash == hash && e.length == length) return e.width;
    }
    const int16_t width = arabic.textWidth(text);
    WidthCacheEntry& slot = widthCache[widthCacheNext];
    widthCacheNext = static_cast<uint8_t>((widthCacheNext + 1U) % 16U);
    slot.font = font;
    slot.hash = hash;
    slot.length = length;
    slot.width = width;
    slot.used = true;
    return width;
}

// English UI font adapter. The original TFT_eSPI fonts remain the default;
// DM Sans is an optional embedded bitmap family selected in Settings.
struct LatinFontInfo {
    const ArabicFont* font;
    int16_t ascent;
    int16_t descent;
};

const LatinFontInfo& latinFontInfo(uint8_t id) {
    static const LatinFontInfo f8   = {&ArabicFont_SpotifyLike8,   7, 2};
    static const LatinFontInfo f10  = {&ArabicFont_SpotifyLike10,  8, 2};
    static const LatinFontInfo f12  = {&ArabicFont_SpotifyLike12,  9, 3};
    static const LatinFontInfo f18b = {&ArabicFont_SpotifyLike18B, 15, 4};
    static const LatinFontInfo f24b = {&ArabicFont_SpotifyLike24B, 20, 5};
    switch (id) {
        case 0: return f8;
        case 1: return f10;
        case 2: return f12;
        case 4: return f18b;
        default: return f24b;
    }
}

bool latinFontsActive() {
    return englishFontFamily == 1 && persianReady;
}

uint8_t uiTextDatumState = TL_DATUM;
uint16_t uiTextFgState = 0xFFFF;
uint16_t uiTextBgState = 0;
bool uiTextBackgroundTransparent = false;

void uiSetTextDatum(TFT_eSPI& canvas, uint8_t datum) {
    uiTextDatumState = datum;
    canvas.setTextDatum(datum);
}

void uiSetTextColor(TFT_eSPI& canvas, uint16_t fg, uint16_t bg,
                    bool transparentBackground) {
    // Text is always transparent. The containing card/row owns its surface;
    // painting a glyph-cell background creates little rectangular halos.
    (void)bg;
    (void)transparentBackground;
    uiTextFgState = fg;
    uiTextBgState = 0;
    uiTextBackgroundTransparent = true;
    canvas.setTextColor(fg);
}

int16_t uiTextWidth(const char* text, uint8_t fontId) {
    if (text == nullptr) return 0;
    if (!latinFontsActive()) return tft.textWidth(text, fontId == 0 ? 1 : fontId);
    arabic.setFont(latinFontInfo(fontId).font);
    return persianTextWidth(text);
}

int16_t uiFontHeight(uint8_t fontId) {
    if (!latinFontsActive()) return tft.fontHeight(fontId == 0 ? 1 : fontId);
    const LatinFontInfo& info = latinFontInfo(fontId);
    return static_cast<int16_t>(info.ascent + info.descent);
}

int16_t uiDrawString(TFT_eSPI& canvas, const char* text, int16_t x, int16_t y,
                     uint8_t fontId) {
    if (text == nullptr) return 0;
    if (!latinFontsActive()) return canvas.drawString(text, x, y, fontId == 0 ? 1 : fontId);

    const LatinFontInfo& info = latinFontInfo(fontId);
    arabic.setFont(info.font);
    arabic.setDirection(ArabicBidi::DIR_AUTO);
    arabic.setLineSpacing(0);
    if (uiTextBackgroundTransparent) arabic.setTextColor(uiTextFgState);
    else arabic.setTextColor(uiTextFgState, uiTextBgState);
    arabic.setAlign(AR_ALIGN_LEFT);

    const int16_t width = arabic.textWidth(text);
    int16_t left = x;
    if (uiTextDatumState == TC_DATUM || uiTextDatumState == MC_DATUM)
        left = static_cast<int16_t>(x - width / 2);
    else if (uiTextDatumState == TR_DATUM || uiTextDatumState == MR_DATUM)
        left = static_cast<int16_t>(x - width);

    int16_t top = y;
    if (uiTextDatumState == ML_DATUM || uiTextDatumState == MC_DATUM ||
        uiTextDatumState == MR_DATUM) {
        // Align the capital-letter band to TFT_eSPI's middle datums.
        top = static_cast<int16_t>(y - (info.ascent * 7) / 20 -
                                   (info.ascent - (info.ascent * 7) / 10));
    }
    // TFT_eSPI's opaque text mode clears the glyph cell automatically. The
    // bitmap renderer does not, so mirror that behaviour only on solid panels.
    // Glass/backdrop paths stay transparent to preserve the artwork beneath.
    if (!uiTextBackgroundTransparent && width > 0) {
        canvas.fillRect(left, top, width,
                        static_cast<int16_t>(info.ascent + info.descent + 1),
                        uiTextBgState);
    }
    arabic.drawText(canvas, left, top, text);
    return width;
}

enum class TextAlign : uint8_t { Left, Center, Right, Start, End };

// Draw a UI string in its allocated bounds. Solid panels clear locally; glass
// panels stay transparent unless a caller requests an exact-opacity parent
// repaint for a changing field. Start/End follow the reading direction.
void drawTextBox(const char* value, int16_t x, int16_t y, int16_t w, int16_t h,
                 uint16_t color, uint16_t background,
                 TextAlign align = TextAlign::Start, uint8_t font = 1,
                 uint8_t glassSurfaceOpacity = 0) {
    if (w <= 0 || h <= 0) return;
    if (!enterBox(x, y, w, h)) return;
    // Only refresh an explicitly requested glass surface when this page uses
    // the album backdrop. Non-player pages keep their existing parent surface,
    // avoiding the opaque/translucent rectangles previously painted per label.
    if (backdropActive() && glassSurfaceOpacity > 0) {
        fillBackdropGlassRect(x, y, w, h, background, glassSurfaceOpacity);
    }
    if (value == nullptr || value[0] == '\0') {
        leaveBox();
        return;
    }

    bool right = false;
    bool center = false;
    switch (align) {
        case TextAlign::Left: break;
        case TextAlign::Center: center = true; break;
        case TextAlign::Right: right = true; break;
        case TextAlign::Start: right = uiPersian(); break;
        case TextAlign::End: right = !uiPersian(); break;
    }

    if (persianReady && containsNonAscii(value)) {
        char clean[120];
        sanitizePersian(value, clean, sizeof(clean));
        if (clean[0] != '\0') {
            arabic.setFont(selectedPersianFontForHeight(h));
            if (persianTextWidth(clean) > w - 2) arabic.setFont(persianFontForPixels(10));
            arabic.setDirection(ArabicBidi::DIR_RTL);
            arabic.setLineSpacing(0);
            arabic.setTextColor(color);
            const int16_t lineHeight = arabic.lineHeight() > 0 ? arabic.lineHeight() : h;
            const int16_t textY = static_cast<int16_t>(y + (h > lineHeight ? (h - lineHeight) / 2 : 0));
            if (center) {
                arabic.setAlign(AR_ALIGN_CENTER);
                arabic.drawText(tft, static_cast<int16_t>(x + w / 2), textY, clean);
            } else if (right) {
                arabic.setAlign(AR_ALIGN_RIGHT);
                arabic.drawText(tft, static_cast<int16_t>(x + w - 1), textY, clean);
            } else {
                arabic.setAlign(AR_ALIGN_LEFT);
                arabic.drawText(tft, static_cast<int16_t>(x + 1), textY, clean);
            }
        }
    } else {
        // Step down to the largest built-in font that really fits the box.
        uint8_t f = font;
        while (f > 1 && (uiTextWidth(value, f) > w || uiFontHeight(f) > h)) {
            f = f >= 6 ? 4 : (f >= 4 ? 2 : 1);
        }
        uiSetTextColor(tft, color, background, true);
        tft.setTextWrap(false);
        uiSetTextDatum(tft, center ? MC_DATUM : (right ? MR_DATUM : ML_DATUM));
        const int16_t textX = center ? static_cast<int16_t>(x + w / 2)
                                     : (right ? static_cast<int16_t>(x + w - 1) : static_cast<int16_t>(x + 1));
        uiDrawString(tft, value, textX, static_cast<int16_t>(y + h / 2), f);
        uiSetTextDatum(tft, TL_DATUM);
    }
    leaveBox();
}

// Draw already-normalized UTF-8 metadata without allocating/sanitizing a
// second copy on every marquee frame. Classic normalizes AVRCP strings once.
void drawPersianPrepared(const char* value, int16_t rightX, int16_t y, uint16_t color,
                         uint16_t background, uint16_t maxWidth = 170,
                         int16_t clipY = -1, int16_t clipH = 0,
                         uint8_t glassSurfaceOpacity = 0) {
    if (value == nullptr || value[0] == '\0' || !persianReady || maxWidth == 0) return;
    arabic.setFont(selectedPersianFontForHeight(clipH));
    const int16_t measured = persianTextWidth(value);
    arabic.setAlign(AR_ALIGN_RIGHT);
    arabic.setDirection(ArabicBidi::DIR_RTL);
    const bool glass = backdropActive();
    if (glass) arabic.setTextColor(color);
    else arabic.setTextColor(color, background);
    arabic.setLineSpacing(0);
    const int16_t overflow = measured > maxWidth ? measured - maxWidth : 0;
    const int16_t offset = marqueeOffset(overflow);
    const int16_t leftX = rightX - static_cast<int16_t>(maxWidth);
    const int16_t lineHeight = arabic.lineHeight() > 0 ? arabic.lineHeight() : 18;
    const int16_t vy = clipH > 0 ? clipY : y;
    const int16_t vh = clipH > 0 ? clipH : static_cast<int16_t>(lineHeight + 2);
    const int16_t textY = clipH > 0 && lineHeight < clipH
        ? static_cast<int16_t>(clipY + (clipH - lineHeight) / 2)
        : vy;
    int16_t drawX = leftX;
    int16_t drawY = vy;
    int16_t drawW = maxWidth;
    int16_t drawH = vh;
    if (uiClipActive) {
        const int16_t right = drawX + drawW;
        const int16_t bottom = drawY + drawH;
        if (drawX < uiClipX) drawX = uiClipX;
        if (drawY < uiClipY) drawY = uiClipY;
        const int16_t clippedRight = right < uiClipX + uiClipW ? right : uiClipX + uiClipW;
        const int16_t clippedBottom = bottom < uiClipY + uiClipH ? bottom : uiClipY + uiClipH;
        drawW = clippedRight - drawX;
        drawH = clippedBottom - drawY;
        if (drawW <= 0 || drawH <= 0) return;
    }
    if (!uiClipActive && textCacheHit(rightX, static_cast<int16_t>(y + 1000), offset, value)) return;
    if (glass && glassSurfaceOpacity > 0) {
        fillBackdropGlassRect(drawX, drawY, drawW, drawH, background, glassSurfaceOpacity);
    } else if (!glass && overflow > 0) {
        // Only scrolling fields need a cleanup pass on solid surfaces.
        tft.fillRect(drawX, drawY, drawW, drawH, background);
    }
    tft.setViewport(drawX, drawY, drawW, drawH, false);
    arabic.drawText(tft, static_cast<int16_t>(rightX + offset), textY, value);
    if (uiClipActive) tft.setViewport(uiClipX, uiClipY, uiClipW, uiClipH, false);
    else tft.setViewport(0, 0, SCREEN_W, SCREEN_H, false);
}

// General UI strings still pass through the defensive sanitizer. Track
// metadata uses drawPersianPrepared() because Classic already normalized it.
void drawPersian(const char* rawValue, int16_t rightX, int16_t y, uint16_t color,
                 uint16_t background, uint16_t maxWidth = 170,
                 int16_t clipY = -1, int16_t clipH = 0,
                 uint8_t glassSurfaceOpacity = 0) {
    if (rawValue == nullptr || rawValue[0] == '\0' || !persianReady || maxWidth == 0) return;
    char value[120];
    sanitizePersian(rawValue, value, sizeof(value));
    if (value[0] == '\0') return;
    drawPersianPrepared(value, rightX, y, color, background, maxWidth, clipY, clipH,
                        glassSurfaceOpacity);
}

enum class TextVariant : uint8_t { NowBar, Full, Compact };

const char* trackTitleText(const AudioHubState::PlaybackInfo& info, TextVariant variant) {
    if (info.metadata.title[0]) return info.metadata.title;
    if (info.a2dpConnected) {
        return variant == TextVariant::Full
            ? tr("Waiting for track metadata", "در انتظار اطلاعات آهنگ")
            : tr("Waiting for track", "در انتظار آهنگ");
    }
    return variant == TextVariant::Compact ? tr("Connect phone", "اتصال گوشی")
                                           : tr("Connect your phone", "گوشی را وصل کنید");
}

const char* trackArtistText(const AudioHubState::PlaybackInfo& info, TextVariant variant) {
    if (info.metadata.artist[0]) return info.metadata.artist;
    if (info.a2dpConnected) return tr("Artist unavailable", "هنرمند نامشخص");
    return variant == TextVariant::Compact ? tr("Bluetooth off", "بلوتوث خاموش")
                                           : tr("Bluetooth disconnected", "بلوتوث قطع است");
}

const char* playbackStateText(const AudioHubState::PlaybackInfo& info, bool unknownIsStopped) {
    switch (info.playbackStatus) {
        case AudioHubState::PlaybackStatus::Playing: return tr("PLAYING", "در حال پخش");
        case AudioHubState::PlaybackStatus::Paused: return tr("PAUSED", "مکث");
        case AudioHubState::PlaybackStatus::Stopped: return tr("STOPPED", "متوقف");
        default: return unknownIsStopped ? tr("STOPPED", "متوقف") : tr("UNKNOWN", "نامشخص");
    }
}

uint16_t playbackStateColor(const AudioHubState::PlaybackInfo& info, uint16_t idleColor) {
    if (info.playbackStatus == AudioHubState::PlaybackStatus::Playing) return C_GREEN;
    if (info.playbackStatus == AudioHubState::PlaybackStatus::Paused) return C_ORANGE;
    return idleColor;
}

const char* pageTitle(DisplayEngine::Page page) {
    using P = DisplayEngine::Page;
    switch (page) {
        case P::Home: return tr("HOME", "خانه");
        case P::NowPlaying: return tr("MUSIC PLAYER", "موزیک پلیر");
        case P::Details: return tr("TRACK DETAILS", "جزئیات آهنگ");
        case P::Equalizer: return tr("EQUALIZER", "اکولایزر");
        case P::Visualizer: return tr("VISUALIZER", "موج‌نما");
        case P::RgbLighting: return tr("RGB LIGHTING", "نورپردازی RGB");
        case P::DisplayStudio: return tr("DISPLAY STUDIO", "استودیو نمایشگر");
        case P::InputSelector: return tr("INPUT SELECTOR", "انتخاب ورودی");
        case P::PcLauncher: return tr("PC LAUNCHER", "اتصال رایانه");
        case P::Settings: return tr("SETTINGS", "تنظیمات");
    }
    return "";
}

// One scrolling track field. Persian text is shaped and right-aligned, other
// text uses the built-in font. With onlyIfOverflow the field is touched only
// when the text is wider than the box, i.e. when the marquee must move.
void drawTrackField(const char* value, int16_t x, int16_t y, int16_t w, int16_t h,
                    uint16_t color, uint8_t font, uint16_t background,
                    int16_t persianY, int16_t persianClipH, bool onlyIfOverflow,
                    bool metadataAlreadyNormalized = false, uint8_t glassSurfaceOpacity = 0) {
    if (value == nullptr) return;
    if (persianReady && containsNonAscii(value)) {
        if (onlyIfOverflow) {
            arabic.setFont(selectedPersianFontForHeight(persianClipH));
            if (persianTextWidth(value) <= w) return;
        }
        if (metadataAlreadyNormalized) {
            drawPersianPrepared(value, static_cast<int16_t>(x + w), persianY, color, background,
                                static_cast<uint16_t>(w),
                                persianClipH > 0 ? persianY : static_cast<int16_t>(-1), persianClipH,
                                glassSurfaceOpacity);
        } else {
            drawPersian(value, static_cast<int16_t>(x + w), persianY, color, background,
                        static_cast<uint16_t>(w),
                        persianClipH > 0 ? persianY : static_cast<int16_t>(-1), persianClipH,
                        glassSurfaceOpacity);
        }
    } else {
        if (onlyIfOverflow && uiTextWidth(value, font) <= w) return;
        drawMarqueeEnglish(value, x, y, w, h, color, font, background, glassSurfaceOpacity);
    }
}

const char* menuLabel(uint8_t index) {
    if (index >= MENU_COUNT) return "";
    return uiLanguage == 1 ? MENU_ITEMS_FA[index] : MENU_ITEMS[index];
}

const char* railLabel(uint8_t index) {
    if (index >= MENU_COUNT) return "";
    return uiLanguage == 1 ? MENU_RAIL_ITEMS_FA[index] : MENU_RAIL_ITEMS[index];
}

uint8_t menuLabelFont(const char* label, int16_t availableWidth, int16_t availableHeight) {
    // Compact is the next smaller size within the selected family, not a forced generic font.
    uint8_t requested = selectedEnglishMenuFont();
    if (menuFontSize == 0) {
        if (requested >= 6) requested = 4;
        else if (requested >= 4) requested = 2;
        else requested = 1;
    }
    if (label == nullptr) return 1;
    if (uiLanguage == 1 && persianReady && containsNonAscii(label)) return 1;
    if (requested >= 6 && (uiTextWidth(label, requested) > availableWidth || uiFontHeight(requested) > availableHeight)) requested = 4;
    if (requested >= 4 && (uiTextWidth(label, requested) > availableWidth || uiFontHeight(requested) > availableHeight)) requested = 2;
    if (requested >= 2 && (uiTextWidth(label, requested) > availableWidth || uiFontHeight(requested) > availableHeight)) requested = 1;
    if (uiTextWidth(label, requested) > availableWidth || uiFontHeight(requested) > availableHeight) requested = 1;
    return requested;
}

void drawMenuLabel(uint8_t index, int16_t x, int16_t y, int16_t width, int16_t height,
                   uint16_t color, uint16_t background) {
    const char* label = menuLabel(index);
    if (uiLanguage == 1 && persianReady) {
        char clean[120];
        sanitizePersian(label, clean, sizeof(clean));
        arabic.setFont(selectedPersianMenuFontForHeight(height));
        if (persianTextWidth(clean) > width - 8) arabic.setFont(persianFontForPixels(10));
        arabic.setAlign(AR_ALIGN_CENTER);
        arabic.setDirection(ArabicBidi::DIR_RTL);
        arabic.setTextColor(color);
        arabic.setLineSpacing(0);
        const int16_t lineHeight = arabic.lineHeight() > 0 ? arabic.lineHeight() : height;
        const int16_t drawY = y + ((height - lineHeight) / 2);
        if (enterBox(x, y, width, height)) {
            arabic.drawText(tft, x + width / 2, drawY, clean);
            leaveBox();
        }
        return;
    }
    const uint8_t font = menuLabelFont(label, width - 8, height);
    uiSetTextDatum(tft, MC_DATUM);
    uiSetTextColor(tft, color, background, backdropActive());
    tft.setTextWrap(false);
    if (enterBox(x, y, width, height)) {
        uiDrawString(tft, label, x + width / 2, y + height / 2, font);
        leaveBox();
    }
    uiSetTextDatum(tft, TL_DATUM);
}

void drawSettingsText(const char* english, const char* persian, int16_t x, int16_t y,
                      int16_t width, int16_t height, uint16_t color, uint16_t background) {
    if (width <= 0 || height <= 0) return;
    if (uiLanguage == 1 && persianReady && persian != nullptr) {
        char clean[120];
        sanitizePersian(persian, clean, sizeof(clean));
        if (clean[0] == '\0') return;
        arabic.setFont(selectedPersianFontForHeight(height));
        if (persianTextWidth(clean) > width - 8) {
            arabic.setFont(persianFontForPixels(persianTextSize == 0 ? 10 : 12));
        }
        arabic.setAlign(AR_ALIGN_CENTER);
        arabic.setDirection(ArabicBidi::DIR_RTL);
        arabic.setTextColor(color);
        arabic.setLineSpacing(0);
        const int16_t lineHeight = arabic.lineHeight() > 0 ? arabic.lineHeight() : height;
        const int16_t drawY = y + ((height - lineHeight) / 2);
        if (enterBox(x, y, width, height)) {
            arabic.drawText(tft, x + width / 2, drawY, clean);
            leaveBox();
        }
    } else {
        uiSetTextDatum(tft, MC_DATUM);
        uiSetTextColor(tft, color, background, true);
        tft.setTextWrap(false);
        if (enterBox(x, y, width, height)) {
            uiDrawString(tft, english != nullptr ? english : "", x + width / 2,
                         y + height / 2, 1);
            leaveBox();
        }
        uiSetTextDatum(tft, TL_DATUM);
    }
}

void drawNavList();

// ---- Stage 6.9 blurred cover backdrop -------------------------------------
bool pageUsesBackdrop() {
    return !colorTestActive &&
           (activePage == DisplayEngine::Page::Home || activePage == DisplayEngine::Page::NowPlaying);
}

bool backdropActive() {
    return backdropPixels != nullptr && backdropGridValid && pageUsesBackdrop();
}

// The 320x240 buffer is rebuilt lazily (cover change or theme change) from the
// tiny colour grid; the cover itself is never decoded a second time.
void ensureBackdropBuffer() {
    if (!backdropBufferStale || backdropPixels == nullptr || !backdropGridValid) return;
    Backdrop::Params params;
    params.baseNative565 = C_HEADER_BG;
    params.strength = darkModeEnabled ? 216 : 188;
    params.headerHeight = HEADER_H;
    params.fadeHeight = 22;
    params.darkTheme = darkModeEnabled;
    Backdrop::render(backdropGrid, backdropPixels, params, backdropRenderWorkspace);
    backdropBufferStale = false;
}

// Restore a rectangle of the page background. Without an active backdrop this is
// the same flat C_BG fill the older stages used, so other pages are unchanged.
void paintBackdrop(int16_t x, int16_t y, int16_t w, int16_t h) {
    if (x < 0) { w = static_cast<int16_t>(w + x); x = 0; }
    if (y < 0) { h = static_cast<int16_t>(h + y); y = 0; }
    if (x + w > SCREEN_W) w = static_cast<int16_t>(SCREEN_W - x);
    if (y + h > SCREEN_H) h = static_cast<int16_t>(SCREEN_H - y);
    if (w <= 0 || h <= 0) return;
    if (!backdropActive()) {
        tft.fillRect(x, y, w, h, C_BG);
        return;
    }
    ensureBackdropBuffer();
    if (x == 0 && w == SCREEN_W) {
        tft.pushImage(0, y, SCREEN_W, h, backdropPixels + static_cast<size_t>(y) * SCREEN_W);
        return;
    }
    for (int16_t row = 0; row < h; ++row) {
        tft.pushImage(x, static_cast<int16_t>(y + row), w, 1,
                      backdropPixels + static_cast<size_t>(y + row) * SCREEN_W + x);
    }
}

// Blend a tint over the cached blurred wallpaper. Source and destination use the
// byte order expected by the project JPEG/TFT path; scratch is one 320-pixel row.
void fillBackdropGlassRect(int16_t x, int16_t y, int16_t w, int16_t h,
                           uint16_t tint, uint8_t tintAmount) {
    if (w <= 0 || h <= 0) return;
    int16_t x0 = x, y0 = y, x1 = static_cast<int16_t>(x + w), y1 = static_cast<int16_t>(y + h);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    if (uiClipActive) {
        if (x0 < uiClipX) x0 = uiClipX;
        if (y0 < uiClipY) y0 = uiClipY;
        const int16_t clipRight = static_cast<int16_t>(uiClipX + uiClipW);
        const int16_t clipBottom = static_cast<int16_t>(uiClipY + uiClipH);
        if (x1 > clipRight) x1 = clipRight;
        if (y1 > clipBottom) y1 = clipBottom;
    }
    if (x1 <= x0 || y1 <= y0) return;
    if (!backdropActive()) {
        tft.fillRect(x0, y0, x1 - x0, y1 - y0, tint);
        return;
    }
    ensureBackdropBuffer();
    const int16_t rowWidth = static_cast<int16_t>(x1 - x0);
    // Compose eight scanlines at once. This reduces SPI transactions during
    // sidebar reveal from ~200 tiny writes to at most ~25 bounded tile writes.
    for (int16_t yy = y0; yy < y1; ) {
        const int16_t rows = static_cast<int16_t>((y1 - yy) > 8 ? 8 : (y1 - yy));
        for (int16_t row = 0; row < rows; ++row) {
            const size_t offset = static_cast<size_t>(yy + row) * SCREEN_W + x0;
            uint16_t* dst = glassTileBuffer + static_cast<size_t>(row) * rowWidth;
            for (int16_t xx = 0; xx < rowWidth; ++xx) {
                const uint16_t under = Backdrop::swap16(backdropPixels[offset + xx]);
                dst[xx] = Backdrop::swap16(blend565(under, tint, tintAmount));
            }
        }
        tft.pushImage(x0, yy, rowWidth, rows, glassTileBuffer);
        yy = static_cast<int16_t>(yy + rows);
    }
}

void fillBackdropGlassRoundRect(int16_t x, int16_t y, int16_t w, int16_t h,
                                int16_t radius, uint16_t tint, uint8_t tintAmount) {
    if (w <= 0 || h <= 0) return;
    if (radius < 0) radius = 0;
    if (radius * 2 > w) radius = w / 2;
    if (radius * 2 > h) radius = h / 2;
    if (radius == 0) { fillBackdropGlassRect(x, y, w, h, tint, tintAmount); return; }
    int16_t row = 0;
    while (row < h) {
        int16_t inset = 0;
        int16_t edgeDistance = 0;
        if (row < radius) edgeDistance = static_cast<int16_t>(radius - row - 1);
        else if (row >= h - radius) edgeDistance = static_cast<int16_t>(row - (h - radius));
        if (edgeDistance > 0) {
            const float rr = static_cast<float>(radius * radius);
            const float dd = static_cast<float>(edgeDistance * edgeDistance);
            inset = static_cast<int16_t>(radius - static_cast<int16_t>(sqrtf(rr - dd)));
        }
        int16_t run = 1;
        while (row + run < h) {
            const int16_t nextRow = static_cast<int16_t>(row + run);
            int16_t nextEdge = 0;
            if (nextRow < radius) nextEdge = static_cast<int16_t>(radius - nextRow - 1);
            else if (nextRow >= h - radius) nextEdge = static_cast<int16_t>(nextRow - (h - radius));
            int16_t nextInset = 0;
            if (nextEdge > 0) {
                const float rr = static_cast<float>(radius * radius);
                const float dd = static_cast<float>(nextEdge * nextEdge);
                nextInset = static_cast<int16_t>(radius - static_cast<int16_t>(sqrtf(rr - dd)));
            }
            if (nextInset != inset) break;
            ++run;
        }
        fillBackdropGlassRect(static_cast<int16_t>(x + inset), static_cast<int16_t>(y + row),
                              static_cast<int16_t>(w - 2 * inset), run, tint, tintAmount);
        row = static_cast<int16_t>(row + run);
    }
}

// Left Rail is a navigation surface, not a continuation of the album wallpaper.
// Keep it fully opaque and theme-neutral so saturated cover colours cannot bleed
// through as pink/purple patches on the physical ST7789 panel.
uint16_t leftRailSurface() {
    return darkModeEnabled ? 0x1083 : 0xDEDB;
}

uint16_t leftRailSelectedSurface() {
    return darkModeEnabled ? 0x2947 : 0xD69A;
}

uint16_t leftRailAccent() {
    // Stable navigation accent; deliberately independent from the cover palette.
    return darkModeEnabled ? 0x36BF : 0x1D7A;
}

uint16_t leftRailText() {
    return darkModeEnabled ? 0xBDF7 : 0x52AA;
}

void fillLeftRailSpriteSurface() {
    if (leftRailSpriteReady) leftRailSprite.fillSprite(leftRailSurface());
}

void drawBackground() {
    if (backdropActive()) {
        paintBackdrop(0, 0, SCREEN_W, SCREEN_H);
        tft.drawFastHLine(0, 37, SCREEN_W, C_BORDER);
        return;
    }
    tft.fillScreen(C_BG);
    tft.fillCircle(318, 3, 48, C_BG2);
    tft.fillCircle(318, 3, 38, C_BG);
    tft.fillCircle(0, 238, 42, C_BG2);
    tft.fillCircle(0, 238, 33, C_BG);
    tft.drawFastHLine(0, 37, SCREEN_W, C_BORDER);
}

void drawNowBarText(const AudioHubState::PlaybackInfo& info) {
    char line[160];
    const char* title = trackTitleText(info, TextVariant::NowBar);
    if (info.metadata.artist[0]) snprintf(line, sizeof(line), "%s - %s", title, info.metadata.artist);
    else snprintf(line, sizeof(line), "%s", title);
    if (persianReady && containsNonAscii(line))
        drawPersianPrepared(line, 186, 8, C_WHITE, C_PANEL2, 134, 8, 22, 116);
    else drawMarqueeEnglish(line, 52, 11, 134, 16, C_WHITE, 2, C_PANEL2, 116);
}

void drawNowBarBars(const AudioHubState::PlaybackInfo& info) {
    // Playback feedback lives in the existing Now Bar indicator slot. It never
    // covers album art, track text or the main content, so live redraws cannot
    // paint through a modal overlay or leave stale pixels behind it.
    // Match the exact tint/opacity of the parent Now Bar. A solid rectangle here
    // looked like a dark patch behind the animated level-meter glyph.
    fillBackdropGlassRect(190, 10, 20, 18, C_PANEL2, 116);

    if (playbackOverlayVisible) {
        const uint32_t elapsed = millis() - overlayStartedAt;
        uint8_t amount = 255;
        constexpr uint32_t FADE_IN_MS = 140;
        constexpr uint32_t FADE_OUT_MS = 240;
        if (elapsed < FADE_IN_MS) {
            amount = static_cast<uint8_t>((elapsed * 255UL) / FADE_IN_MS);
        } else if (elapsed > OVERLAY_LIFETIME_MS - FADE_OUT_MS) {
            const uint32_t remaining = elapsed >= OVERLAY_LIFETIME_MS
                ? 0 : OVERLAY_LIFETIME_MS - elapsed;
            amount = static_cast<uint8_t>((remaining * 255UL) / FADE_OUT_MS);
        }
        const uint16_t feedback = blend565(C_PANEL2, C_CYAN, amount);
        const int16_t cy = 19;

        if (playbackOverlayCommand == 3) {
            if (info.playbackStatus == AudioHubState::PlaybackStatus::Playing) {
                tft.fillRoundRect(196, 13, 3, 12, 1, feedback);
                tft.fillRoundRect(202, 13, 3, 12, 1, feedback);
            } else {
                tft.fillTriangle(196, 13, 196, 25, 206, cy, feedback);
            }
        } else if (playbackOverlayCommand == 5) {
            tft.fillTriangle(192, 13, 192, 25, 200, cy, feedback);
            tft.fillTriangle(199, 13, 199, 25, 207, cy, feedback);
            tft.fillRect(208, 14, 2, 10, feedback);
        } else if (playbackOverlayCommand == 6) {
            tft.fillRect(192, 14, 2, 10, feedback);
            tft.fillTriangle(201, 13, 201, 25, 193, cy, feedback);
            tft.fillTriangle(208, 13, 208, 25, 200, cy, feedback);
        }
        return;
    }

    const bool playing = info.playbackStatus == AudioHubState::PlaybackStatus::Playing;
    for (int16_t i = 0; i < 3; ++i) {
        int16_t h = 3;
        if (playing) {
            const uint32_t phase = (millis() / (110U + static_cast<uint32_t>(i) * 45U)) + static_cast<uint32_t>(i) * 3U;
            h = static_cast<int16_t>(4 + (phase % 9U));
        }
        tft.fillRoundRect(192 + i * 6, 27 - h, 4, h, 1, playing ? C_GREEN : C_DIM);
    }
}

void drawNowBar(const AudioHubState::PlaybackInfo& info) {
    // Forget only the header entries (English y=11, Persian y=8+1000) so the
    // body text is not redrawn when the accent animation repaints this bar.
    for (TextCacheEntry& e : textCache) {
        if (e.used && (e.y < 40 || (e.y >= 1000 && e.y < 1040))) e.used = false;
    }
    fillBackdropGlassRoundRect(44, 5, 176, 28, 14, C_PANEL2, 116);
    tft.drawRoundRect(44, 5, 176, 28, 14, C_CYAN_DARK);
    drawNowBarText(info);
    drawNowBarBars(info);
}

// Audio Hub "M" mark (tools/generate_logo.py reduces the reference artwork to
// this alpha + RGB565 bitmap). It is blended over the live header colour so the
// anti-aliased rounded corners and the fold shadow are correct in both themes.
void drawLogoMark(int16_t x, int16_t y) {
    // Draw ONLY the pixels that belong to the letter. The old code pushed the whole
    // 36x26 rectangle with pushImage(): that call expects byte-swapped RGB565 (the
    // cover path uses TJpgDec.setSwapBytes(true) for the same reason), but the logo
    // buffer held native values. Every pixel, including the "transparent" ones, came
    // out in the wrong colour, which is the visible box / yellow halo around the M.
    // drawPixel() takes native colours and leaves transparent pixels untouched, so the
    // header keeps its own background and nothing rectangular is drawn.
    const uint16_t background = C_HEADER_BG;
    const uint16_t lightTint = 0x1090;  // light theme: same mark, tinted deep indigo
    tft.startWrite();
    for (int16_t row = 0; row < LogoMark::HEIGHT; ++row) {
        for (int16_t col = 0; col < LogoMark::WIDTH; ++col) {
            const int16_t i = static_cast<int16_t>(row * LogoMark::WIDTH + col);
            const uint8_t alpha = pgm_read_byte(&LogoMark::ALPHA[i]);
            if (alpha < 32) continue;  // skip the faint glow fringe completely
            uint16_t color = pgm_read_word(&LogoMark::COLOR[i]);
            if (!darkModeEnabled) color = blend565(color, lightTint, 215);
            if (alpha < 224) color = blend565(background, color, alpha);  // soft edge only
            tft.drawPixel(static_cast<int16_t>(x + col), static_cast<int16_t>(y + row), color);
        }
    }
    tft.endWrite();
}

void drawHeaderTitle() {
    // The title slot doubles as a compact volume HUD. Keeping the feedback in
    // the header avoids covering track text or artwork during playback changes.
    tft.fillRect(222, 0, 98, 36, C_HEADER_BG);
    if (volumeOverlayVisible) {
        renderVolumeOverlay();
        return;
    }
    drawTextBox(pageTitle(activePage), 222, 7, 86, 20, C_MUTED, C_HEADER_BG, TextAlign::Right, 1);
    tft.fillCircle(309, 29, 2, C_CYAN);
}

void drawBrandHeader() {
    tft.fillRect(0, 0, SCREEN_W, HEADER_H, C_HEADER_BG);
    drawLogoMark(5, 5);
    drawNowBar(lastInfo);
    drawHeaderTitle();
    tft.drawFastHLine(10, 36, 300, C_BORDER);
}

void drawArtworkUnavailable(int16_t x, int16_t y, int16_t size, bool flushLeft = false) {
    const int16_t cornerRadius = size >= 120 ? 10 : 8;
    if (!flushLeft) {
        tft.fillRoundRect(x, y, size, size, cornerRadius, C_PANEL);
        tft.drawRoundRect(x, y, size, size, cornerRadius, C_BORDER);
    }
    tft.drawRoundRect(x + 5, y + 5, size - 10, size - 10, 7, C_CYAN_DARK);
    const int16_t cx = x + size / 2;
    const int16_t cy = y + size / 2 - 7;
    tft.drawRoundRect(cx - 17, cy - 17, 34, 34, 5, C_MUTED);
    tft.drawFastHLine(cx - 11, cy + 7, 22, C_CYAN_DARK);
    tft.drawPixel(cx - 8, cy - 7, C_CYAN);
    tft.drawPixel(cx + 8, cy - 7, C_PURPLE);
    drawTextBox(tr("NO ART", "بدون کاور"), x + 6, y + size - 22, size - 12, 16,
                C_MUTED, C_PANEL, TextAlign::Center, 1);
}

// The resampled cover is kept so a repaint (menu close, theme change, language
// change) is a plain memory copy instead of a full JPEG decode every time.
struct CoverCache {
    uint16_t* pixels;
    uint16_t w;
    uint16_t h;
    int16_t offX;
    int16_t offY;
    int16_t size;
    uint32_t generation;
};
CoverCache coverCache[2] = {};

uint16_t* allocCoverPixels(size_t count) {
    void* p = heap_caps_malloc(count * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == nullptr) p = malloc(count * sizeof(uint16_t));
    return static_cast<uint16_t*>(p);
}

void maskRoundedCoverCorners(int16_t x, int16_t y, int16_t size,
                             int16_t radius, uint16_t background) {
    if (size <= 0 || radius <= 0) return;
    if (radius > size / 2) radius = size / 2;
    const float r = static_cast<float>(radius);
    for (int16_t row = 0; row < radius; ++row) {
        const float dy = r - (static_cast<float>(row) + 0.5f);
        const float inside = sqrtf((r * r) - (dy * dy));
        int16_t inset = static_cast<int16_t>(ceilf(r - inside - 0.5f));
        if (inset < 0) inset = 0;
        if (inset > radius) inset = radius;
        if (inset == 0) continue;
        const int16_t topY = static_cast<int16_t>(y + row);
        const int16_t bottomY = static_cast<int16_t>(y + size - 1 - row);
        tft.drawFastHLine(x, topY, inset, background);
        tft.drawFastHLine(static_cast<int16_t>(x + size - inset), topY, inset, background);
        tft.drawFastHLine(x, bottomY, inset, background);
        tft.drawFastHLine(static_cast<int16_t>(x + size - inset), bottomY, inset, background);
    }
}

// Full-size cover sits flush in the left end of the player card: only its two
// outer corners are rounded, so they must show the page backdrop, and the right
// edge butts straight against the info side of the same card.
void maskCardLeftCorners(int16_t x, int16_t y, int16_t size, int16_t radius) {
    if (size <= 0 || radius <= 0) return;
    if (radius > size / 2) radius = static_cast<int16_t>(size / 2);
    const float r = static_cast<float>(radius);
    for (int16_t row = 0; row < radius; ++row) {
        const float dy = r - (static_cast<float>(row) + 0.5f);
        const float inside = sqrtf((r * r) - (dy * dy));
        int16_t inset = static_cast<int16_t>(ceilf(r - inside - 0.5f));
        if (inset < 0) inset = 0;
        if (inset > radius) inset = radius;
        if (inset == 0) continue;
        paintBackdrop(x, static_cast<int16_t>(y + row), inset, 1);
        paintBackdrop(x, static_cast<int16_t>(y + size - 1 - row), inset, 1);
    }
}

void drawPlayerCardOutline() {
    tft.drawRoundRect(PLAYER_CARD_X, PLAYER_CARD_Y, PLAYER_CARD_W, PLAYER_CARD_H,
                      PLAYER_CARD_R, C_CYAN_DARK);
}

void finishCoverFrame(int16_t x, int16_t y, int16_t size, int16_t cornerRadius,
                      bool flushLeft, uint16_t cornerBackground) {
    if (flushLeft) {
        maskCardLeftCorners(x, y, size, cornerRadius);
        drawPlayerCardOutline();
    } else {
        maskRoundedCoverCorners(x, y, size, cornerRadius, cornerBackground);
        tft.drawRoundRect(x, y, size, size, cornerRadius, C_CYAN_DARK);
    }
}

void updateBackdropFromCover(const uint16_t* pixels, uint16_t w, uint16_t h) {
    if (backdropPixels == nullptr) return;
    // The full (144px) and compact (92px) cover decodes both call this; the first one
    // for a track wins, so opening/closing the rail never shifts the backdrop tint.
    if (backdropGridValid && backdropGeneration == albumArtGeneration) return;
    if (!Backdrop::buildGrid(pixels, w, h, backdropGrid)) return;
    backdropGridValid = true;
    backdropBufferStale = true;
    backdropGeneration = albumArtGeneration;
    if (pageUsesBackdrop()) backdropRepaintPending = true;
    Serial.println("[Backdrop] blurred cover backdrop rebuilt");
}

// paint=false decodes + caches the cover (and its palette/backdrop) without
// touching the display, so a new cover and its backdrop can appear in one repaint.
bool drawAlbumArtAt(int16_t x, int16_t y, int16_t size, bool flushLeft = false, bool paint = true) {
    const int16_t cornerRadius = flushLeft ? PLAYER_CARD_R : (size >= 120 ? 10 : 8);
    if (paint) {
        if (flushLeft) {
            tft.fillRect(x, y, size, size, C_PANEL);
        } else {
            tft.fillRoundRect(x, y, size, size, cornerRadius, C_PANEL);
            tft.drawRoundRect(x, y, size, size, cornerRadius, C_CYAN_DARK);
        }
    }
    if (albumArt == nullptr || albumArtLength == 0 || !albumArtValid) {
        if (paint) {
            drawArtworkUnavailable(x, y, size, flushLeft);
            if (flushLeft) { maskCardLeftCorners(x, y, size, cornerRadius); drawPlayerCardOutline(); }
        }
        return false;
    }

    CoverCache& cache = coverCache[size >= 120 ? 0 : 1];
    const uint16_t cornerBackground = size >= 120 ? C_BG : C_PANEL;
    if (cache.pixels != nullptr && cache.generation == albumArtGeneration && cache.size == size) {
        if (backdropGeneration != albumArtGeneration) updateBackdropFromCover(cache.pixels, cache.w, cache.h);
        if (paint) {
            tft.pushImage(x + cache.offX, y + cache.offY, cache.w, cache.h, cache.pixels);
            finishCoverFrame(x, y, size, cornerRadius, flushLeft, cornerBackground);
        }
        return true;
    }

    uint16_t originalW = 0;
    uint16_t originalH = 0;
    if (TJpgDec.getJpgSize(&originalW, &originalH, albumArt, albumArtLength) != 0 ||
        originalW == 0 || originalH == 0) {
        if (paint) {
            drawArtworkUnavailable(x, y, size, flushLeft);
            if (flushLeft) {
                maskCardLeftCorners(x, y, size, cornerRadius);
                drawPlayerCardOutline();
            }
        }
        return false;
    }

    // Fit the whole artwork into the square target. Decode at 1x and resample
    // to the exact destination dimensions rather than rounding to 1/2/4/8.
    const float fit = (originalW > originalH)
        ? static_cast<float>(size) / static_cast<float>(originalW)
        : static_cast<float>(size) / static_cast<float>(originalH);
    uint16_t targetW = static_cast<uint16_t>(lroundf(originalW * fit));
    uint16_t targetH = static_cast<uint16_t>(lroundf(originalH * fit));
    if (targetW == 0) targetW = 1;
    if (targetH == 0) targetH = 1;
    if (targetW > static_cast<uint16_t>(size)) targetW = static_cast<uint16_t>(size);
    if (targetH > static_cast<uint16_t>(size)) targetH = static_cast<uint16_t>(size);

    jpgOffsetX = (size - static_cast<int16_t>(targetW)) / 2;
    jpgOffsetY = (size - static_cast<int16_t>(targetH)) / 2;
    jpgSourceWidth = originalW;
    jpgSourceHeight = originalH;
    jpgTargetWidth = targetW;
    jpgTargetHeight = targetH;

    Serial.printf("[CoverArt] size=%u x %u | target=%u x %u | offset=%d,%d | bytes=%u\n",
                  originalW, originalH, targetW, targetH,
                  jpgOffsetX, jpgOffsetY, albumArtLength);

    const size_t outputPixels = static_cast<size_t>(targetW) * targetH;
    uint16_t* scaledBuffer = allocCoverPixels(outputPixels);
    uint8_t decodeResult = 255;

    // Palette extraction always runs against the real decoded RGB565 pixels.
    coverPaletteR = 0;
    coverPaletteG = 0;
    coverPaletteB = 0;
    coverPaletteSamples = 0;
    coverPaletteAllR = 0;
    coverPaletteAllG = 0;
    coverPaletteAllB = 0;
    coverPaletteAllSamples = 0;
    coverPaletteCaptureActive = true;

    if (scaledBuffer != nullptr) {
        memset(scaledBuffer, 0, outputPixels * sizeof(uint16_t));
        jpgResampleBuffer = scaledBuffer;
        jpgResampleActive = true;
        TJpgDec.setJpgScale(1);
        decodeResult = TJpgDec.drawJpg(0, 0, albumArt, albumArtLength);
        jpgResampleActive = false;
        jpgResampleBuffer = nullptr;
        coverPaletteCaptureActive = false;
        if (decodeResult == 0) {
            // pushImage expects tightly packed RGB565 rows; bytes remain in the
            // same byte order validated by the user's RGB565/JPEG test.
            if (paint) tft.pushImage(x + jpgOffsetX, y + jpgOffsetY, targetW, targetH, scaledBuffer);
            if (cache.pixels != nullptr) free(cache.pixels);
            cache.pixels = scaledBuffer;
            cache.w = targetW;
            cache.h = targetH;
            cache.offX = jpgOffsetX;
            cache.offY = jpgOffsetY;
            cache.size = size;
            cache.generation = albumArtGeneration;
            updateBackdropFromCover(cache.pixels, cache.w, cache.h);
        } else {
            free(scaledBuffer);
        }
    } else {
        // Low-memory fallback: retain the original decoder-scale path if the
        // exact-size working buffer cannot be allocated. Make the fallback
        // visible in Serial so the user can tell why the cover may be smaller.
        Serial.printf("[CoverArt] exact-size buffer unavailable (%u bytes); using decoder-scale fallback\n",
                      static_cast<unsigned>(outputPixels * sizeof(uint16_t)));
        uint8_t scale = 1;
        const uint16_t longestSide = originalW > originalH ? originalW : originalH;
        while (scale < 8 && ((longestSide + scale - 1U) / scale) > static_cast<uint16_t>(size))
            scale = static_cast<uint8_t>(scale * 2U);
        const int16_t scaledW = static_cast<int16_t>((originalW + scale - 1U) / scale);
        const int16_t scaledH = static_cast<int16_t>((originalH + scale - 1U) / scale);
        jpgOffsetX = (size - scaledW) / 2;
        jpgOffsetY = (size - scaledH) / 2;
        jpgResampleActive = false;
        jpgResampleBuffer = nullptr;
        TJpgDec.setJpgScale(scale);
        tft.setViewport(x, y, size, size);
        decodeResult = TJpgDec.drawJpg(0, 0, albumArt, albumArtLength);
        tft.setViewport(0, 0, SCREEN_W, SCREEN_H);
        coverPaletteCaptureActive = false;
    }

    tft.setViewport(0, 0, SCREEN_W, SCREEN_H);
    if (decodeResult == 0 && (coverPaletteSamples >= 8 || coverPaletteAllSamples >= 12)) {
        const bool useVivid = coverPaletteSamples >= 8;
        const uint32_t sampleCount = useVivid ? coverPaletteSamples : coverPaletteAllSamples;
        const uint32_t sumR = useVivid ? coverPaletteR : coverPaletteAllR;
        const uint32_t sumG = useVivid ? coverPaletteG : coverPaletteAllG;
        const uint32_t sumB = useVivid ? coverPaletteB : coverPaletteAllB;
        const uint8_t r = static_cast<uint8_t>(sumR / sampleCount);
        const uint8_t g = static_cast<uint8_t>(sumG / sampleCount);
        const uint8_t b = static_cast<uint8_t>(sumB / sampleCount);
        // Keep the hue but make sure the accent is bright enough to read as text.
        uint32_t hi = r;
        if (g > hi) hi = g;
        if (b > hi) hi = b;
        uint32_t rr = r, gg = g, bb = b;
        if (hi > 0 && hi < 190) {
            rr = rr * 190U / hi;
            gg = gg * 190U / hi;
            bb = bb * 190U / hi;
        }
        const uint16_t target = static_cast<uint16_t>(((rr >> 3) << 11) | ((gg >> 2) << 5) | (bb >> 3));
        beginCoverAccentTransition(target);
        Serial.printf("[CoverArt] palette target=#%04X samples=%lu source=%s\n",
                      target, static_cast<unsigned long>(sampleCount), useVivid ? "vivid" : "fallback");
    } else if (decodeResult == 0) {
        Serial.printf("[CoverArt] palette skipped: vivid=%lu fallback=%lu\n",
                      static_cast<unsigned long>(coverPaletteSamples),
                      static_cast<unsigned long>(coverPaletteAllSamples));
    }

    Serial.printf("[CoverArt] decodeResult=%u\n", decodeResult);
    if (decodeResult != 0) {
        if (paint) {
            drawArtworkUnavailable(x, y, size, flushLeft);
            if (flushLeft) { maskCardLeftCorners(x, y, size, cornerRadius); drawPlayerCardOutline(); }
        }
        return false;
    }
    if (paint) finishCoverFrame(x, y, size, cornerRadius, flushLeft, cornerBackground);
    return true;
}

void formatTime(uint32_t milliseconds, char* out, size_t size) {
    const uint32_t seconds = milliseconds / 1000UL;
    const uint32_t minutes = seconds / 60UL;
    snprintf(out, size, "%02lu:%02lu",
             static_cast<unsigned long>(minutes),
             static_cast<unsigned long>(seconds % 60UL));
}

uint32_t currentPositionMs(const AudioHubState::PlaybackInfo& info) {
    uint32_t position = info.positionMs;
    if (info.playbackStatus == AudioHubState::PlaybackStatus::Playing &&
        info.positionUpdatedAtMs > 0) {
        const uint32_t elapsed = millis() - info.positionUpdatedAtMs;
        if (elapsed < 30000UL) position += elapsed;
    }
    if (info.durationMs > 0 && position > info.durationMs) position = info.durationMs;
    return position;
}

// Spotify-style progress: thin rounded track, accent fill, round knob, and the
// elapsed / total time underneath. The whole strip is redrawn only when the
// knob moves a pixel (or a second ticks), so it never flickers.
void drawProgressWidget(const AudioHubState::PlaybackInfo& info, int16_t x, int16_t barY,
                        int16_t w, int16_t timeY, uint16_t background,
                        ProgressCache& cache, bool force) {
    const uint32_t position = currentPositionMs(info);
    int16_t fill = 0;
    if (info.durationMs > 0) {
        fill = static_cast<int16_t>((static_cast<uint64_t>(position) * w) / info.durationMs);
        if (fill > w) fill = w;
    }
    if (force || fill != cache.fill) {
        if (backdropActive()) fillBackdropGlassRect(static_cast<int16_t>(x - 6), static_cast<int16_t>(barY - 6),
                                                     static_cast<int16_t>(w + 12), 13, background, 96);
        else tft.fillRect(x - 6, barY - 6, w + 12, 13, background);
        tft.fillRoundRect(x, barY - 2, w, 4, 2, blend565(background, C_WHITE, 70));
        if (fill > 0) tft.fillRoundRect(x, barY - 2, fill < 4 ? 4 : fill, 4, 2, C_CYAN);
        if (info.durationMs > 0) tft.fillCircle(x + fill, barY, 4, C_WHITE);
        cache.fill = fill;
    }
    const uint32_t positionSecond = position / 1000UL;
    const uint32_t durationSecond = info.durationMs / 1000UL;
    if (force || positionSecond != cache.positionSecond || durationSecond != cache.durationSecond) {
        char positionText[12] = "--:--";
        char durationText[12] = "--:--";
        if (info.durationMs > 0) {
            formatTime(position, positionText, sizeof(positionText));
            formatTime(info.durationMs, durationText, sizeof(durationText));
        }
        drawTextBox(positionText, x, timeY, 52, 13, C_MUTED, background,
                    TextAlign::Left, 1, 96);
        drawTextBox(durationText, x + w - 52, timeY, 52, 13, C_MUTED, background,
                    TextAlign::Right, 1, 96);
        cache.positionSecond = positionSecond;
        cache.durationSecond = durationSecond;
    }
}

void drawStatusPill(int16_t x, int16_t y, int16_t w, int16_t h) {
    fillBackdropGlassRoundRect(x, y, w, h, static_cast<int16_t>(h / 2), C_PANEL, 104);
    tft.drawRoundRect(x, y, w, h, static_cast<int16_t>(h / 2), C_BORDER);
}

// Phone battery is shown in 5 coarse steps (no exact percentage). 1 step = red.
uint8_t phoneBatterySteps(uint8_t percent) {
    if (percent > 100) percent = 100;
    uint8_t steps = static_cast<uint8_t>((percent + 19U) / 20U);  // 1-20=1 ... 81-100=5
    return steps < 1 ? 1 : steps;
}

void drawPhoneBatteryIcon(int16_t x, int16_t y, uint8_t percent, bool available) {
    constexpr int16_t BODY_W = 26;
    constexpr int16_t BODY_H = 13;
    const uint8_t steps = phoneBatterySteps(percent);
    const uint16_t color = !available ? C_DIM : (steps <= 1 ? 0xF800 : 0x07E0);
    tft.drawRoundRect(x, y, BODY_W, BODY_H, 3, color);
    tft.fillRect(x + BODY_W, y + 4, 2, 5, color);
    if (!available) return;
    for (uint8_t i = 0; i < steps; ++i) {
        tft.fillRect(static_cast<int16_t>(x + 3 + i * 4), y + 3, 3, BODY_H - 6, color);
    }
}

// Tint an 8-bit coverage mask (see status_icons.h) and blend only its soft edges.
void drawStatusIconMask(const uint8_t* alpha, int16_t w, int16_t h, int16_t x, int16_t y,
                        uint16_t color, uint16_t background) {
    tft.startWrite();
    for (int16_t row = 0; row < h; ++row) {
        for (int16_t col = 0; col < w; ++col) {
            const uint8_t a = pgm_read_byte(alpha + row * w + col);
            if (a < 24) continue;
            tft.drawPixel(static_cast<int16_t>(x + col), static_cast<int16_t>(y + row),
                          a >= 224 ? color : blend565(background, color, a));
        }
    }
    tft.endWrite();
}

// Bold clock (DM Sans Bold, same family as the Spotify-style UI), drawn directly
// so it is bold regardless of the English font setting.
void drawBoldClock(const char* text, int16_t cx, int16_t cy, uint16_t color) {
    if (!persianReady) {
        uiSetTextDatum(tft, MC_DATUM);
        uiSetTextColor(tft, color, 0, true);
        tft.drawString(text, cx, cy, 2);
        return;
    }
    const LatinFontInfo& info = latinFontInfo(4);  // SpotifyLike18B
    arabic.setFont(info.font);
    arabic.setDirection(ArabicBidi::DIR_AUTO);
    arabic.setLineSpacing(0);
    arabic.setTextColor(color);
    arabic.setAlign(AR_ALIGN_LEFT);
    const int16_t width = arabic.textWidth(text);
    const int16_t top = static_cast<int16_t>(cy - (info.ascent * 7) / 20 -
                                             (info.ascent - (info.ascent * 7) / 10));
    arabic.drawText(tft, static_cast<int16_t>(cx - width / 2), top, text);
}

bool phoneStatusFresh() {
    return phoneStatus.available && phoneStatus.batteryPercent <= 100 &&
           phoneStatus.hour < 24 && phoneStatus.minute < 60 &&
           (millis() - phoneStatus.receivedAtMs) <= 600000UL;
}

// Shared bottom status row: [source logo + label]   [bold clock]   [5-step battery].
// The source mark is shown ONLY for the active input (Bluetooth or AUX). The layout
// is identical in English and Persian, like a phone status bar.
void drawPhoneStatusRow(int16_t px, int16_t pw, int16_t py, int16_t ph,
                        const AudioHubState::PlaybackInfo& info) {
    constexpr uint16_t BT_BLUE = 0x1C9F;  // matches the reference artwork
    const int16_t cy = static_cast<int16_t>(py + ph / 2);
    const bool aux = info.audioSource == AudioHubState::AudioSource::Aux;
    const bool bluetooth = !aux && (info.a2dpConnected ||
        info.audioSource == AudioHubState::AudioSource::Bluetooth);

    const int16_t leftX = static_cast<int16_t>(px + 14);
    if (bluetooth) {
        drawStatusIconMask(StatusIcons::BT_ALPHA, StatusIcons::BT_W, StatusIcons::BT_H,
                           leftX, static_cast<int16_t>(cy - StatusIcons::BT_H / 2), BT_BLUE, C_PANEL);
        drawTextBox("Bluetooth", static_cast<int16_t>(leftX + StatusIcons::BT_W + 6), cy - 8, 74, 16,
                    C_WHITE, C_PANEL, TextAlign::Left, 2);
    } else if (aux) {
        drawStatusIconMask(StatusIcons::AUX_ALPHA, StatusIcons::AUX_W, StatusIcons::AUX_H,
                           leftX, static_cast<int16_t>(cy - StatusIcons::AUX_H / 2), C_ORANGE, C_PANEL);
        drawTextBox("AUX", static_cast<int16_t>(leftX + StatusIcons::AUX_W + 6), cy - 8, 40, 16,
                    C_WHITE, C_PANEL, TextAlign::Left, 2);
    }

    // The clock is the device's own internal clock (set in Settings > CLOCK or via
    // Wi-Fi). It is shown on every source; "--:--" until it has been set/synced.
    uint8_t clockHour = 0;
    uint8_t clockMinute = 0;
    const bool clockOk = InternalClock::getHourMinute(clockHour, clockMinute);
    char clockText[8] = "--:--";
    if (clockOk) {
        snprintf(clockText, sizeof(clockText), "%02u:%02u",
                 static_cast<unsigned>(clockHour), static_cast<unsigned>(clockMinute));
    }
    drawBoldClock(clockText, static_cast<int16_t>(px + pw / 2), cy, clockOk ? C_WHITE : C_DIM);

    // Battery belongs to the connected phone; dim outline until the phone reports it.
    const bool batteryAvailable = phoneStatusFresh();
    if (batteryAvailable || bluetooth) {
        drawPhoneBatteryIcon(static_cast<int16_t>(px + pw - 14 - 28), static_cast<int16_t>(cy - 6),
                             phoneStatus.batteryPercent, batteryAvailable);
    }
    lastPhoneMinutePainted = static_cast<int16_t>(clockOk ? clockHour * 60 + clockMinute : -1);
}

void drawFullStatusRow(const AudioHubState::PlaybackInfo& info) {
    // Rebuild the small rounded surface first so stale digits/icons are cleared
    // without opaque rectangles behind individual labels.
    drawStatusPill(STATUS_PILL_X, STATUS_PILL_Y, STATUS_PILL_W, STATUS_PILL_H);
    drawPhoneStatusRow(STATUS_PILL_X, STATUS_PILL_W, STATUS_PILL_Y, STATUS_PILL_H, info);
}

void drawCompactProgress(const AudioHubState::PlaybackInfo& info, bool force = false) {
    drawProgressWidget(info, COMPACT_BAR_X, 176, COMPACT_BAR_W, 185, C_PANEL, compactProgressCache, force);
    lastCompactProgressAt = millis();
}

constexpr int16_t FULL_TEXT_X = 172;
constexpr int16_t FULL_TEXT_W = 128;
constexpr int16_t FULL_BAR_Y = 160;

void drawFullTrackText(const AudioHubState::PlaybackInfo& info, bool onlyIfOverflow) {
    drawTrackField(trackTitleText(info, TextVariant::Full), FULL_TEXT_X, 76, FULL_TEXT_W, 30,
                   C_WHITE, 4, C_PANEL, 78, 28, onlyIfOverflow, true, 96);
    drawTrackField(trackArtistText(info, TextVariant::Full), FULL_TEXT_X, 112, FULL_TEXT_W, 22,
                   C_MUTED, 2, C_PANEL, 112, 22, onlyIfOverflow, true, 96);
}

// Caption row: small level-meter glyph in the accent colour + playback state.
void drawFullStateLabel(const AudioHubState::PlaybackInfo& info) {
    const bool rtl = uiPersian();
    const bool playing = info.playbackStatus == AudioHubState::PlaybackStatus::Playing;
    const int16_t glyphX = rtl ? static_cast<int16_t>(FULL_TEXT_X + FULL_TEXT_W - 12) : FULL_TEXT_X;
    fillBackdropGlassRect(glyphX, 54, 14, 14, C_PANEL, 96);
    static const int16_t heights[3] = {7, 12, 9};
    for (int16_t i = 0; i < 3; ++i) {
        const int16_t h = playing ? heights[i] : 3;
        tft.fillRect(glyphX + i * 5, 66 - h, 3, h, playing ? C_CYAN : C_DIM);
    }
    drawTextBox(playbackStateText(info, true),
                rtl ? FULL_TEXT_X : static_cast<int16_t>(FULL_TEXT_X + 18), 52,
                static_cast<int16_t>(FULL_TEXT_W - 18), 18,
                playbackStateColor(info, C_MUTED), C_PANEL, TextAlign::Start, 1, 96);
}

// One glass card for the whole player: lifted tinted fill + hairline accent border.
void drawPlayerCardSurface() {
    invalidateTextCache();
    fillBackdropGlassRoundRect(PLAYER_CARD_X, PLAYER_CARD_Y, PLAYER_CARD_W, PLAYER_CARD_H,
                               PLAYER_CARD_R, C_PANEL, 96);
    drawPlayerCardOutline();
}

// Re-tints only the info side of the card (used by the accent transition), so the
// cover is never redrawn while the colour fades.
void paintPlayerInfoSurface() {
    invalidateTextCache();
    const int16_t left = static_cast<int16_t>(COVER_X + COVER_SIZE);
    fillBackdropGlassRect(left, static_cast<int16_t>(PLAYER_CARD_Y + 1),
                          static_cast<int16_t>(PLAYER_CARD_W - COVER_SIZE - PLAYER_CARD_R),
                          static_cast<int16_t>(PLAYER_CARD_H - 2), C_PANEL, 96);
    fillBackdropGlassRoundRect(static_cast<int16_t>(PLAYER_CARD_X + PLAYER_CARD_W - 2 * PLAYER_CARD_R),
                               PLAYER_CARD_Y, static_cast<int16_t>(2 * PLAYER_CARD_R), PLAYER_CARD_H,
                               PLAYER_CARD_R, C_PANEL, 96);
    drawPlayerCardOutline();
}

void drawHomeInfoCard(const AudioHubState::PlaybackInfo& info) {
    // Content of the info side: soft top highlight, state, title/artist, progress.
    tft.drawFastHLine(174, 49, 124, blend565(C_PANEL, 0xFFFF, 90));
    drawFullStateLabel(info);
    drawFullTrackText(info, false);
    drawProgressWidget(info, FULL_TEXT_X, FULL_BAR_Y, FULL_TEXT_W, FULL_BAR_Y + 9,
                       C_PANEL, fullProgressCache, true);
}

void drawHomeFull(const AudioHubState::PlaybackInfo& info) {
    drawPlayerCardSurface();
    drawAlbumArtAt(COVER_X, COVER_Y, COVER_SIZE, true);
    drawHomeInfoCard(info);
    drawStatusPill(STATUS_PILL_X, STATUS_PILL_Y, STATUS_PILL_W, STATUS_PILL_H);
    drawFullStatusRow(info);
}

const char* const DETAILS_LABEL_EN[7] = {
    "TITLE", "ARTIST", "ALBUM", "GENRE", "TRACK", "DURATION", "STATUS / SOURCE"
};
const char* const DETAILS_LABEL_FA[7] = {
    "عنوان", "هنرمند", "آلبوم", "سبک", "شماره آهنگ", "مدت", "وضعیت / منبع"
};

struct DetailsValues {
    const char* value[7];
    char track[24];
    char duration[24];
    char status[56];
};

void buildDetailsValues(const AudioHubState::PlaybackInfo& info, DetailsValues& out) {
    const char* notProvided = tr("Not provided", "ارائه نشده");
    snprintf(out.track, sizeof(out.track), "%s", notProvided);
    if (info.metadata.trackNumber > 0) {
        if (info.metadata.totalTracks > 0) {
            snprintf(out.track, sizeof(out.track), "%u / %u",
                     static_cast<unsigned>(info.metadata.trackNumber),
                     static_cast<unsigned>(info.metadata.totalTracks));
        } else {
            snprintf(out.track, sizeof(out.track), "%u", static_cast<unsigned>(info.metadata.trackNumber));
        }
    }
    snprintf(out.duration, sizeof(out.duration), "%s", tr("Not available", "در دسترس نیست"));
    if (info.durationMs > 0) formatTime(info.durationMs, out.duration, sizeof(out.duration));

    const char* source = info.a2dpConnected ? (info.avrcConnected ? "AVRCP" : "A2DP")
                                            : tr("DISCONNECTED", "قطع");
    snprintf(out.status, sizeof(out.status), "%s / %s", playbackStateText(info, false), source);

    out.value[0] = info.metadata.title[0] ? info.metadata.title : notProvided;
    out.value[1] = info.metadata.artist[0] ? info.metadata.artist : notProvided;
    out.value[2] = info.metadata.album[0] ? info.metadata.album : notProvided;
    out.value[3] = info.metadata.genre[0] ? info.metadata.genre : notProvided;
    out.value[4] = out.track;
    out.value[5] = out.duration;
    out.value[6] = info.a2dpConnected ? out.status : source;
}

// Label and value columns swap sides in Persian (labels on the right).
struct DetailsGeometry {
    int16_t labelX;
    int16_t labelW;
    int16_t valueX;
    int16_t valueW;
};

DetailsGeometry detailsGeometry(int16_t x, int16_t width) {
    if (uiPersian()) {
        return {static_cast<int16_t>(x + width - 106), 100,
                static_cast<int16_t>(x + 6), static_cast<int16_t>(width - 114)};
    }
    return {static_cast<int16_t>(x + 6), 96,
            static_cast<int16_t>(x + 103), static_cast<int16_t>(width - 110)};
}

void drawDetailsValue(const char* value, const DetailsGeometry& g, int16_t rowY,
                      bool onlyIfOverflow, bool metadataAlreadyNormalized) {
    drawTrackField(value, g.valueX, static_cast<int16_t>(rowY + 4), g.valueW, 13,
                   C_WHITE, 1, C_PANEL, static_cast<int16_t>(rowY + 2), 16,
                   onlyIfOverflow, metadataAlreadyNormalized);
}

void drawDetails(const AudioHubState::PlaybackInfo& info) {
    const int16_t x = contentPanelX();
    const int16_t width = contentPanelWidth();
    drawTextBox(tr("TRACK INFORMATION", "اطلاعات آهنگ"), x + 4, 46, width - 8, 22,
                C_CYAN, C_BG, TextAlign::Start, 2);

    DetailsValues values;
    buildDetailsValues(info, values);
    const DetailsGeometry geometry = detailsGeometry(x, width);
    int16_t y = 71;
    for (uint8_t i = 0; i < 7; ++i) {
        tft.fillRoundRect(x, y, width, 20, 5, C_PANEL);
        const char* label = (i == 6 && sidebarOpen) ? tr("STATE", "وضعیت")
                                                    : tr(DETAILS_LABEL_EN[i], DETAILS_LABEL_FA[i]);
        drawTextBox(label, geometry.labelX, y + 1, geometry.labelW, 18,
                    C_MUTED, C_PANEL, TextAlign::Start, 1);
        drawDetailsValue(values.value[i], geometry, y, false, i < 4);
        y += 22;
    }
}

struct PlaceholderText {
    const char* titleEn;
    const char* titleFa;
    const char* detailEn;
    const char* detailFa;
    const char* entryEn[4];
    const char* entryFa[4];
};

const PlaceholderText* placeholderFor(DisplayEngine::Page page) {
    using P = DisplayEngine::Page;
    static const PlaceholderText equalizer = {
        "Equalizer", "اکولایزر", "DSP is not enabled", "پردازش صدا فعال نیست",
        {"Flat / Reference", "Bass Boost", "Vocal / Speech", "Custom EQ"},
        {"تخت / مرجع", "تقویت باس", "صدای خواننده / گفتار", "اکولایزر دلخواه"}};
    static const PlaceholderText visualizer = {
        "Visualizer", "موج‌نما", "Audio analysis offline", "تحلیل صدا غیرفعال است",
        {"Spectrum Analyzer", "Waveform", "Peak Meter", "Ambient Visuals"},
        {"تحلیل طیف", "شکل موج", "نشانگر پیک", "جلوه‌های محیطی"}};
    static const PlaceholderText rgb = {
        "RGB Lighting", "نورپردازی RGB", "RGB control on Classic node", "کنترل RGB روی برد کلاسیک",
        {"Static Color", "Color Cycle", "Audio Reactive", "Brightness"},
        {"رنگ ثابت", "چرخش رنگ", "واکنش به صدا", "روشنایی"}};
    static const PlaceholderText display = {
        "Display Studio", "استودیو نمایشگر", "Display profiles", "پروفایل‌های نمایشگر",
        {"Display Brightness", "Color Theme", "Animation Level", "Screen Timeout"},
        {"روشنایی نمایشگر", "رنگ‌بندی", "سطح انیمیشن", "زمان خاموشی صفحه"}};
    static const PlaceholderText input = {
        "Input Selector", "انتخاب ورودی", "Bluetooth active", "بلوتوث فعال است",
        {"Bluetooth Audio", "USB Audio", "AUX Input", "Digital Input"},
        {"صدای بلوتوث", "صدای USB", "ورودی AUX", "ورودی دیجیتال"}};
    static const PlaceholderText pc = {
        "PC Launcher", "اتصال رایانه", "Companion not connected", "برنامه همراه متصل نیست",
        {"Desktop Companion", "Device Sync", "Firmware Update", "Connection Status"},
        {"برنامه همراه دسکتاپ", "همگام‌سازی دستگاه", "به‌روزرسانی فریم‌ور", "وضعیت اتصال"}};
    switch (page) {
        case P::Equalizer: return &equalizer;
        case P::Visualizer: return &visualizer;
        case P::RgbLighting: return &rgb;
        case P::DisplayStudio: return &display;
        case P::InputSelector: return &input;
        case P::PcLauncher: return &pc;
        default: return nullptr;
    }
}

uint16_t rgbPreviewWheel(uint8_t hue) {
    uint8_t position = static_cast<uint8_t>(255U - hue);
    uint8_t red = 0, green = 0, blue = 0;
    if (position < 85U) {
        red = static_cast<uint8_t>(255U - position * 3U);
        blue = static_cast<uint8_t>(position * 3U);
    } else if (position < 170U) {
        position = static_cast<uint8_t>(position - 85U);
        green = static_cast<uint8_t>(position * 3U);
        blue = static_cast<uint8_t>(255U - position * 3U);
    } else {
        position = static_cast<uint8_t>(position - 170U);
        red = static_cast<uint8_t>(position * 3U);
        green = static_cast<uint8_t>(255U - position * 3U);
    }
    return rgbColor565(red, green, blue);
}

uint16_t scalePreviewColor(uint16_t color, uint8_t level) {
    const uint8_t red = static_cast<uint8_t>(((color >> 11) & 0x1FU) * 255U / 31U);
    const uint8_t green = static_cast<uint8_t>(((color >> 5) & 0x3FU) * 255U / 63U);
    const uint8_t blue = static_cast<uint8_t>((color & 0x1FU) * 255U / 31U);
    return rgbColor565(static_cast<uint8_t>(red * level / 255U),
                       static_cast<uint8_t>(green * level / 255U),
                       static_cast<uint8_t>(blue * level / 255U));
}

void drawRgbPreviewBar() {
    const int16_t x = contentPanelX();
    const int16_t width = contentPanelWidth();
    constexpr int16_t panelY = 72;
    constexpr int16_t panelH = 29;
    constexpr uint8_t SEGMENTS = 24;
    constexpr int16_t GAP = 2;
    const int16_t panelX = static_cast<int16_t>(x + 10);
    const int16_t panelW = static_cast<int16_t>(width - 20);
    const uint8_t effect = rgbProfile.effect <= 5 ? rgbProfile.effect : 0;
    const bool staticChanged = !rgbPreviewInitialized ||
        effect != rgbPreviewLastEffect || rgbProfile.enabled != rgbPreviewLastEnabled ||
        panelX != rgbPreviewLastPanelX || panelW != rgbPreviewLastPanelW;

    if (staticChanged) {
        tft.fillRoundRect(panelX, panelY, panelW, panelH, 7, C_PANEL2);
        static const char* effectsEn[6] = {
            "SOLID", "BREATHING", "RAINBOW", "COLOR CYCLE", "AUDIO PULSE", "AUDIO METER"
        };
        static const char* effectsFa[6] = {
            "ثابت", "تنفسی", "رنگین‌کمان", "چرخه رنگ", "ضربان صدا", "نوار صدا"
        };
        char previewLabel[48];
        snprintf(previewLabel, sizeof(previewLabel), "%s%s%s",
                 tr("PREVIEW  /  ", "پیش‌نمایش  /  "),
                 tr(effectsEn[effect], effectsFa[effect]),
                 rgbProfile.enabled ? "" : "  /  OFF");
        drawTextBox(previewLabel, panelX + 4, panelY + 1, panelW - 8, 10,
                    C_MUTED, C_PANEL2, TextAlign::Center, 1);
        rgbPreviewInitialized = false;
        rgbPreviewLastEffect = effect;
        rgbPreviewLastEnabled = rgbProfile.enabled;
        rgbPreviewLastPanelX = panelX;
        rgbPreviewLastPanelW = panelW;
    }

    const int16_t barX = static_cast<int16_t>(panelX + 7);
    const int16_t barY = static_cast<int16_t>(panelY + 16);
    const int16_t barW = static_cast<int16_t>(panelW - 14);
    const int16_t segW = static_cast<int16_t>((barW - (SEGMENTS - 1) * GAP) / SEGMENTS);
    const uint32_t now = millis();
    const uint8_t brightness = static_cast<uint8_t>(rgbProfile.brightness * 255U / 100U);
    const uint8_t baseHue = static_cast<uint8_t>((rgbHueDegrees * 255U) / 360U);
    const DisplayEngine::RgbLightingConfig liveProfile = currentRgbProfile();
    const uint16_t solid = rgbColor565(liveProfile.red, liveProfile.green, liveProfile.blue);
    const uint8_t speed = rgbProfile.speed < 1 ? 1 : (rgbProfile.speed > 10 ? 10 : rgbProfile.speed);
    const uint32_t rainbowStepMs = 96U - static_cast<uint32_t>(speed) * 7U;
    const uint32_t cycleStepMs = 64U - static_cast<uint32_t>(speed) * 5U;
    const float slowPhase = static_cast<float>(now) / (900.0f - speed * 55.0f);
    const uint8_t breathing = static_cast<uint8_t>(75.0f + (sinf(slowPhase) + 1.0f) * 90.0f);
    const uint8_t audioPulse = static_cast<uint8_t>(100.0f + (sinf(static_cast<float>(now) / 180.0f) + 1.0f) * 77.5f);
    const uint8_t meterLit = static_cast<uint8_t>(3U + ((sinf(static_cast<float>(now) / 430.0f) + 1.0f) * 10.0f));

    // Batch the segment updates into a single SPI transaction. The old per-segment
    // transaction pattern made the preview visibly jitter on the 320x240 TFT.
    tft.startWrite();
    for (uint8_t i = 0; i < SEGMENTS; ++i) {
        uint16_t color = solid;
        uint8_t level = brightness;
        switch (effect) {
            case 0: break;
            case 1:
                level = static_cast<uint8_t>(static_cast<uint16_t>(brightness) * breathing / 255U);
                break;
            case 2:
                color = rgbPreviewWheel(static_cast<uint8_t>(baseHue + i * 11U + now / rainbowStepMs));
                break;
            case 3:
                color = rgbPreviewWheel(static_cast<uint8_t>(now / cycleStepMs));
                break;
            case 4:
                level = static_cast<uint8_t>(static_cast<uint16_t>(brightness) * audioPulse / 255U);
                break;
            case 5:
                color = rgbPreviewWheel(static_cast<uint8_t>(i * 8U));
                level = i < meterLit ? brightness : static_cast<uint8_t>(brightness / 10U);
                break;
        }
        if (!rgbProfile.enabled) level = static_cast<uint8_t>(level * 45U / 100U);
        const uint16_t pixel = scalePreviewColor(color, level);
        if (!rgbPreviewInitialized || rgbPreviewLastPixels[i] != pixel) {
            const int16_t px = static_cast<int16_t>(barX + i * (segW + GAP));
            tft.fillRoundRect(px, barY, segW, 8, 2, pixel);
            rgbPreviewLastPixels[i] = pixel;
        }
    }
    tft.endWrite();
    rgbPreviewInitialized = true;
    lastRgbPreviewAt = now;
}
void drawRgbLightingPage() {
    rgbPreviewInitialized = false;
    const bool rtl = uiPersian();
    const int16_t x = contentPanelX();
    const int16_t width = contentPanelWidth();
    const int16_t cardX = x;
    const int16_t cardY = 48;
    const int16_t cardW = width;
    const int16_t cardH = 174;

    tft.fillRoundRect(cardX, cardY, cardW, cardH, 12, C_PANEL);
    tft.drawRoundRect(cardX, cardY, cardW, cardH, 12, C_CYAN_DARK);
    drawSettingsText("RGB LIGHTING", "نورپردازی RGB", x + 10, 52, width - 20, 17,
                     C_WHITE, C_PANEL);
    drawRgbPreviewBar();

    char statusText[72];
    uint16_t statusColor = C_ORANGE;
    if (!rgbLinkConnected) {
        snprintf(statusText, sizeof(statusText), "%s",
                 tr("CLASSIC LINK OFFLINE", "ارتباط با برد کلاسیک قطع است"));
    } else if (!rgbStatusKnown) {
        snprintf(statusText, sizeof(statusText), "%s",
                 tr("CHECKING RGB CONTROLLER...", "در حال بررسی کنترلر RGB..."));
    } else if (!rgbHardwareReady) {
        snprintf(statusText, sizeof(statusText), "%s",
                 tr("HARDWARE NOT CONFIGURED", "سخت‌افزار RGB پیکربندی نشده"));
    } else {
        statusColor = C_GREEN;
        if (rgbCommandResultKnown && rgbCommandAccepted) {
            snprintf(statusText, sizeof(statusText), "%s %u %s",
                     tr("PROFILE APPLIED |", "پروفایل اعمال شد |"),
                     static_cast<unsigned>(rgbRemoteLedCount),
                     tr("LEDS READY", "LED آماده"));
        } else if (rgbCommandResultKnown && !rgbCommandAccepted) {
            snprintf(statusText, sizeof(statusText), "%s",
                     tr("CONTROLLER REJECTED PROFILE", "کنترلر پروفایل را نپذیرفت"));
            statusColor = C_RED;
        } else if (rgbProfilePending) {
            snprintf(statusText, sizeof(statusText), "%s %u %s",
                     tr("PROFILE PENDING |", "پروفایل در انتظار |"),
                     static_cast<unsigned>(rgbRemoteLedCount),
                     tr("LEDS READY", "LED آماده"));
            statusColor = C_CYAN;
        } else {
            snprintf(statusText, sizeof(statusText), "%s %u %s",
                     tr("WS2812 READY |", "WS2812 آماده |"),
                     static_cast<unsigned>(rgbRemoteLedCount),
                     tr("LEDS", "LED"));
        }
    }
    tft.fillRoundRect(x + 10, 103, width - 20, 15, 6, C_PANEL2);
    drawTextBox(statusText, x + 14, 103, width - 28, 15, statusColor, C_PANEL2,
                TextAlign::Center, 1);

    const char* labelsEn[6] = {"POWER", "EFFECT", "COLOR", "BRIGHTNESS", "SPEED", "SENSITIVITY"};
    const char* labelsFa[6] = {"وضعیت", "جلوه", "رنگ", "شدت نور", "سرعت", "حساسیت صدا"};
    const char* effectsEn[6] = {"SOLID", "BREATHING", "RAINBOW", "COLOR CYCLE", "AUDIO PULSE", "AUDIO METER"};
    const char* effectsFa[6] = {"ثابت", "تنفسی", "رنگین‌کمان", "چرخه رنگ", "ضربان صدا", "نوار صدا"};

    char valueText[32];
    uint8_t red = 0, green = 0, blue = 0;
    rgbHueToRgb(rgbHueDegrees, red, green, blue);
    for (uint8_t i = 0; i < 6; ++i) {
        const int16_t rowY = static_cast<int16_t>(120 + i * 16);
        const int16_t rowH = 15;
        const bool selected = rgbSelectedRow == i;
        const uint16_t rowBg = selected ? C_PANEL2 : C_PANEL;
        tft.fillRoundRect(x + 8, rowY, width - 16, rowH, 4, rowBg);
        tft.drawRoundRect(x + 8, rowY, width - 16, rowH, 4,
                          selected ? (settingsItemEditMode ? C_GREEN : C_CYAN) : C_BORDER);

        const int16_t labelX = rtl ? x + width - 132 : x + 12;
        const int16_t valueX = rtl ? x + 28 : x + width - 132;
        drawSettingsText(labelsEn[i], labelsFa[i], labelX, rowY + 1, 112, 13,
                         selected ? C_WHITE : C_MUTED, rowBg);

        uint16_t valueColor = C_CYAN;
        switch (i) {
            case 0:
                snprintf(valueText, sizeof(valueText), "%s",
                         tr(rgbProfile.enabled ? "ON" : "OFF",
                            rgbProfile.enabled ? "روشن" : "خاموش"));
                valueColor = rgbProfile.enabled ? C_GREEN : C_MUTED;
                break;
            case 1:
                snprintf(valueText, sizeof(valueText), "%s",
                         tr(effectsEn[rgbProfile.effect], effectsFa[rgbProfile.effect]));
                valueColor = C_CYAN;
                break;
            case 2:
                snprintf(valueText, sizeof(valueText), "#%02X%02X%02X", red, green, blue);
                valueColor = C_WHITE;
                break;
            case 3:
                snprintf(valueText, sizeof(valueText), "%u%%",
                         static_cast<unsigned>(rgbProfile.brightness));
                break;
            case 4:
                snprintf(valueText, sizeof(valueText), "%u / 10",
                         static_cast<unsigned>(rgbProfile.speed));
                break;
            default:
                snprintf(valueText, sizeof(valueText), "%u / 10",
                         static_cast<unsigned>(rgbProfile.sensitivity));
                break;
        }
        const int16_t valueWidth = (i == 2) ? 92 : 112;
        drawTextBox(valueText, valueX, rowY + 1, valueWidth, 13, valueColor,
                    rowBg, TextAlign::Center, 1);
        if (i == 2) {
            const int16_t swatchX = rtl ? x + 12 : x + width - 28;
            tft.fillRoundRect(swatchX, rowY + 2, 10, 10, 3,
                              rgbColor565(red, green, blue));
            tft.drawRoundRect(swatchX, rowY + 2, 10, 10, 3, C_WHITE);
        }
    }

    const char* hintEn = settingsItemEditMode
        ? "HOLD + TURN: ADJUST   RELEASE: DONE"
        : (rgbSelectedRow >= 3
            ? "ROTATE: SELECT   CLICK: EDIT   HOLD + TURN: ADJUST"
            : "ROTATE: SELECT   CLICK: CHANGE   HOLD + TURN: ADJUST");
    const char* hintFa = settingsItemEditMode
        ? "فشار و چرخش: تنظیم   رها کردن: پایان"
        : (rgbSelectedRow >= 3
            ? "چرخش: انتخاب   کلیک: ویرایش   نگه‌داشتن و چرخش: تنظیم"
            : "چرخش: انتخاب   کلیک: تغییر   نگه‌داشتن و چرخش: تنظیم");
    drawTextBox(tr(hintEn, hintFa), x + 4, 224, width - 8, 14, C_MUTED, C_BG,
                TextAlign::Center, 1);
}

void drawModulePlaceholder() {
    const PlaceholderText* text = placeholderFor(activePage);
    if (text == nullptr) return;
    const bool rtl = uiPersian();
    const int16_t x = contentPanelX();
    const int16_t width = contentPanelWidth();

    tft.fillRoundRect(x, 48, width, 174, 12, C_PANEL);
    tft.drawRoundRect(x, 48, width, 174, 12, C_CYAN_DARK);
    tft.fillRoundRect(rtl ? x + width - 13 : x + 10, 60, 3, 145, 1, C_CYAN);

    const int16_t headX = rtl ? x + 14 : x + 22;
    const int16_t headW = width - 36;
    drawTextBox(tr(text->titleEn, text->titleFa), headX, 56, headW, 22, C_WHITE, C_PANEL, TextAlign::Start, 2);
    drawTextBox(tr(text->detailEn, text->detailFa), headX, 80, headW, 18, C_MUTED, C_PANEL, TextAlign::Start, 1);

    const char* soon = tr("SOON", "به‌زودی");
    for (uint8_t i = 0; i < 4; ++i) {
        const int16_t y = 108 + static_cast<int16_t>(i) * 27;
        tft.fillRoundRect(x + 18, y, width - 30, 22, 5, C_PANEL2);
        const int16_t soonX = rtl ? x + 24 : x + width - 56;
        const int16_t entryX = rtl ? x + 70 : x + 24;
        drawTextBox(tr(text->entryEn[i], text->entryFa[i]), entryX, y + 2, width - 94, 18,
                    C_WHITE, C_PANEL2, TextAlign::Start, 1);
        drawTextBox(soon, soonX, y + 2, 42, 18, C_ORANGE, C_PANEL2, TextAlign::End, 1);
    }
    drawTextBox(tr("Module controls are not enabled yet", "کنترل این بخش هنوز فعال نیست"),
                x + 14, 224, width - 28, 14, C_ORANGE, C_BG, TextAlign::Start, 1);
}

uint8_t settingsOptionCount(uint8_t section) {
    // Counts include an explicit Back row in every settings category.
    switch (section) {
        case 0: return 3; // Backlight, Color Theme, Back
        case 1: return 2; // Transitions, Back
        case 2: return 3; // Menu Layout, Menu Content, Back
        case 3: return 7; // Six language/font options, Back
        case 4: return 1; // Back (Bluetooth is a status page)
        case 5: return 5; // Hour, Minute, Wi-Fi sync, UTC offset, Back
        default: return 1; // Back (About is an information page)
    }
}

const char* persianFontName() {
    switch (persianFontStyle) {
        case 1: return "VAZIRMATN";
        case 2: return "AMIRI";
        default: return "NOTO SANS";
    }
}

const char* englishFontName() {
    switch (englishMenuFont) {
        case 1: return "FONT 4";
        case 2: return "FONT 6";
        default: return "FONT 2";
    }
}

const char* englishFontFamilyName() {
    return englishFontFamily == 1 ? "DM SANS" : "ORIGINAL";
}

// Bottom hint line of the settings pages: one clean line in its own box, no
// mixed-direction symbols, shrunk to fit instead of overflowing both sides.
void drawSettingsHint(const char* english, const char* persian) {
    const int16_t x = contentPanelX();
    const int16_t width = contentPanelWidth();
    drawTextBox(tr(english, persian), x + 4, 219, width - 8, 18, C_MUTED, C_BG, TextAlign::Center, 1);
}

void drawSettingsBackRow(int16_t x, int16_t width, int16_t y, int16_t height, bool selected) {
    const uint16_t bg = selected ? C_PANEL2 : C_PANEL;
    tft.fillRoundRect(x, y, width, height, 7, bg);
    tft.drawRoundRect(x, y, width, height, 7, selected ? C_CYAN : C_BORDER);
    drawSettingsText("BACK", "بازگشت", x + 8, y + 1, width - 16, height - 2,
                     selected ? C_WHITE : C_MUTED, bg);
}

void drawSettingsPage() {
    invalidateTextCache();
    const int16_t x = contentPanelX();
    const int16_t width = contentPanelWidth();
    const int16_t cardX = x;
    const int16_t cardY = 48;
    const int16_t cardW = width;
    const int16_t cardH = 168;

    tft.fillRoundRect(cardX, cardY, cardW, cardH, 12, C_PANEL);
    tft.drawRoundRect(cardX, cardY, cardW, cardH, 12, C_CYAN_DARK);

    const char* sectionNames[7] = {
        "DISPLAY", "ANIMATIONS", "MENU & NAVIGATION", "LANGUAGE & FONTS",
        "BLUETOOTH", "CLOCK", "ABOUT DEVICE"
    };
    const char* sectionNamesFa[7] = {
        "نمایشگر", "انیمیشن‌ها", "منو و پیمایش", "زبان و فونت‌ها",
        "بلوتوث", "ساعت", "درباره دستگاه"
    };

    if (!settingsInsideSection) {
        drawSettingsText("SETTINGS", "تنظیمات", x + 11, 53, width - 22, 22, C_WHITE, C_PANEL);
        constexpr int16_t ROW_Y = 76;
        constexpr int16_t ROW_STEP = 19;
        constexpr int16_t ROW_H = 17;
        for (uint8_t i = 0; i < 7; ++i) {
            const int16_t y = ROW_Y + static_cast<int16_t>(i) * ROW_STEP;
            const bool selected = settingsSectionSelection == i;
            const uint16_t bg = selected ? C_PANEL2 : C_PANEL;
            tft.fillRoundRect(x + 8, y, width - 16, ROW_H, 5, bg);
            if (selected) tft.drawRoundRect(x + 8, y, width - 16, ROW_H, 5, C_CYAN);
            drawSettingsText(sectionNames[i], sectionNamesFa[i], x + 14, y,
                             width - 28, ROW_H, selected ? C_WHITE : C_MUTED, bg);
            if (selected) tft.fillCircle(uiPersian() ? x + 17 : x + width - 17, y + ROW_H / 2, 2, C_CYAN);
        }
        drawSettingsHint("TURN: SELECT   CLICK: OPEN   HOLD 1.0S: MENU",
                         "چرخش: انتخاب   کلیک: ورود   نگه‌داشتن ۱ ثانیه: منو");
        return;
    }

    const uint8_t section = static_cast<uint8_t>(settingsSectionSelection);
    drawSettingsText(sectionNames[section], sectionNamesFa[section], x + 11, 53,
                     width - 22, 22, C_WHITE, C_PANEL);
    const uint8_t count = settingsOptionCount(section);
    const bool backSelected = settingsItemSelection == static_cast<int16_t>(count - 1U);

    if (section == 4) {
        const char* btState = lastInfo.a2dpConnected ? "A2DP: CONNECTED" : "A2DP: DISCONNECTED";
        const char* btStateFa = lastInfo.a2dpConnected ? "دریافت صدا: متصل" : "دریافت صدا: قطع";
        drawSettingsText("BLUETOOTH RECEIVER STATUS", "وضعیت گیرنده بلوتوث", x + 10, 82,
                         width - 20, 20, C_CYAN, C_PANEL);
        drawSettingsText(btState, btStateFa, x + 10, 108,
                         width - 20, 20, lastInfo.a2dpConnected ? C_GREEN : C_ORANGE, C_PANEL);
        drawSettingsText(lastInfo.avrcConnected ? "AVRCP: AVAILABLE" : "AVRCP: NOT AVAILABLE",
                         lastInfo.avrcConnected ? "کنترل آهنگ فعال" : "کنترل آهنگ غیرفعال",
                         x + 10, 134, width - 20, 20, C_WHITE, C_PANEL);
        drawSettingsText("SCAN/PAIR/OUTPUT: NOT YET",
                         "اسکن و جفت‌سازی هنوز فعال نیست",
                         x + 10, 160, width - 20, 18, C_ORANGE, C_PANEL);
        drawSettingsBackRow(x + 8, width - 16, 185, 24, backSelected);
        drawSettingsHint(backSelected ? "CLICK: BACK" : "TURN: SELECT   CLICK BACK ROW: BACK",
                         backSelected ? "کلیک: بازگشت" : "چرخش: انتخاب   روی بازگشت کلیک کن");
        return;
    }

    if (section == 6) {
        drawSettingsText("AUDIO HUB STAGE 6.9.12", nullptr, x + 8, 79, width - 16, 18, C_CYAN, C_PANEL);
        drawSettingsText("DEVELOPER", "توسعه‌دهنده", x + 8, 98, width - 16, 17, C_MUTED, C_PANEL);
        drawSettingsText("Mehrab", nullptr, x + 8, 116, width - 16, 18, C_WHITE, C_PANEL);
        drawSettingsText("AI ENGINEERING ASSISTANT", "دستیار مهندسی هوش مصنوعی",
                         x + 8, 135, width - 16, 17, C_MUTED, C_PANEL);
        drawSettingsText("ChatGPT", nullptr, x + 8, 153, width - 16, 18, C_WHITE, C_PANEL);
        drawSettingsText("ESP32-S3 MAIN NODE", nullptr, x + 8, 171, width - 16, 17, C_CYAN, C_PANEL);
        drawSettingsBackRow(x + 8, width - 16, 190, 18, backSelected);
        drawSettingsHint("CLICK: BACK", "کلیک: بازگشت");
        return;
    }

    if (section == 0) {
        // Display category: Backlight, Color Theme, then an explicit Back row.
        const uint8_t level = Backlight::getBrightness();
        const uint8_t percent = static_cast<uint8_t>(
            (static_cast<uint16_t>(level) * 100U + 127U) / 255U);
        const bool available = Backlight::isAvailable();
        const bool brightnessSelected = settingsItemSelection == 0;
        const bool editingBrightness = settingsItemEditMode && brightnessSelected;
        const bool themeSelected = settingsItemSelection == 1;
        const int16_t rowX = x + 8;
        const int16_t rowW = width - 16;
        const int16_t sliderY = 117;
        const int16_t sliderX = x + 20;
        const int16_t sliderW = width - 40;
        const int16_t fillW = static_cast<int16_t>(
            (static_cast<uint32_t>(sliderW) * level + 127U) / 255U);

        const uint16_t backlightBg = brightnessSelected ? C_PANEL2 : C_PANEL;
        tft.fillRoundRect(rowX, 79, rowW, 62, 9, backlightBg);
        tft.drawRoundRect(rowX, 79, rowW, 62, 9,
                          editingBrightness ? C_CYAN : (brightnessSelected ? C_CYAN_DARK : C_BORDER));
        drawSettingsText("BACKLIGHT", "نور پس‌زمینه", rowX + 8, 81,
                         rowW - 84, 19, brightnessSelected ? C_WHITE : C_MUTED, backlightBg);
        char percentText[12];
        if (available) snprintf(percentText, sizeof(percentText), "%u%%", percent);
        else snprintf(percentText, sizeof(percentText), "N/A");
        drawSettingsText(percentText, nullptr, rowX + rowW - 72, 81,
                         62, 19, available ? C_CYAN : C_ORANGE, backlightBg);
        tft.fillRoundRect(sliderX, sliderY, sliderW, 7, 3, C_BG2);
        if (available && fillW > 0) tft.fillRoundRect(sliderX, sliderY, fillW, 7, 3, C_CYAN);
        if (available) {
            const int16_t thumbX = static_cast<int16_t>(sliderX + (fillW > 0 ? fillW : 1));
            tft.fillCircle(thumbX, sliderY + 3, 5, editingBrightness ? C_WHITE : C_CYAN);
            tft.drawCircle(thumbX, sliderY + 3, 5, C_PANEL);
        }
        drawSettingsText("0", nullptr, sliderX - 1, 126, 16, 11, C_MUTED, backlightBg);
        drawSettingsText("100", nullptr, sliderX + sliderW - 22, 126, 24, 11, C_MUTED, backlightBg);

        const uint16_t themeBg = themeSelected ? C_PANEL2 : C_PANEL;
        tft.fillRoundRect(rowX, 146, rowW, 31, 8, themeBg);
        tft.drawRoundRect(rowX, 146, rowW, 31, 8,
                          themeSelected && settingsItemEditMode ? C_CYAN : C_BORDER);
        drawSettingsText("COLOR THEME", "رنگ‌بندی", rowX + 8, 151,
                         rowW - 100, 19, themeSelected ? C_WHITE : C_MUTED, themeBg);
        drawSettingsText(darkModeEnabled ? "DARK" : "LIGHT",
                         darkModeEnabled ? "تیره" : "روشن",
                         rowX + rowW - 94, 151, 86, 19,
                         themeSelected ? C_CYAN : C_MUTED, themeBg);

        drawSettingsBackRow(rowX, rowW, 183, 25, backSelected);
        if (!available) {
            drawSettingsHint("BACKLIGHT PWM NOT AVAILABLE", "کنترل نور در دسترس نیست");
        } else if (settingsItemEditMode) {
            drawSettingsHint("HOLD + TURN: ADJUST   RELEASE: DONE",
                             "فشار و چرخش: تنظیم   رها کردن: پایان");
        } else if (backSelected) {
            drawSettingsHint("CLICK: BACK", "کلیک: بازگشت");
        } else {
            drawSettingsHint("TURN: SELECT   HOLD + TURN: ADJUST",
                             "چرخش: انتخاب   فشار و چرخش: تنظیم");
        }
        return;
    }

    const char* labels[7] = {"", "", "", "", "", "", ""};
    const char* labelsFa[7] = {"", "", "", "", "", "", ""};
    const char* valuesFa[7] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    char values[7][24] = {{0}, {0}, {0}, {0}, {0}, {0}, {0}};

    switch (section) {
        case 1:
            labels[0] = "TRANSITIONS"; labelsFa[0] = "انیمیشن گذار";
            snprintf(values[0], sizeof(values[0]), "%s", animationMode == 0 ? "OFF" : (animationMode == 1 ? "SMOOTH" : "FAST"));
            valuesFa[0] = animationMode == 0 ? "خاموش" : (animationMode == 1 ? "روان" : "سریع");
            labels[1] = "BACK"; labelsFa[1] = "بازگشت";
            break;
        case 2:
            labels[0] = "MENU LAYOUT"; labelsFa[0] = "چیدمان منو";
            snprintf(values[0], sizeof(values[0]), "%s", menuLayout == 0 ? "GRID" : (menuLayout == 1 ? "LIST" : "SIDEBAR"));
            valuesFa[0] = menuLayout == 0 ? "شبکه‌ای" : (menuLayout == 1 ? "فهرستی" : "نوار کناری");
            labels[1] = "MENU CONTENT"; labelsFa[1] = "محتوای منو";
            snprintf(values[1], sizeof(values[1]), "%s", menuContentMode == 0 ? "ICONS ONLY" : (menuContentMode == 1 ? "NAMES ONLY" : "ICON + NAME"));
            valuesFa[1] = menuContentMode == 0 ? "فقط آیکون" : (menuContentMode == 1 ? "فقط نام" : "آیکون و نام");
            labels[2] = "BACK"; labelsFa[2] = "بازگشت";
            break;
        case 3: // Language & fonts
            labels[0] = "INTERFACE LANGUAGE"; labelsFa[0] = "زبان رابط";
            snprintf(values[0], sizeof(values[0]), "%s", uiLanguage == 0 ? "ENGLISH" : "PERSIAN");
            valuesFa[0] = uiLanguage == 0 ? "انگلیسی" : "فارسی";
            labels[1] = "PERSIAN FONT"; labelsFa[1] = "فونت فارسی";
            snprintf(values[1], sizeof(values[1]), "%s", persianFontName());
            valuesFa[1] = persianFontStyle == 1 ? "وزیرمتن" : (persianFontStyle == 2 ? "امیری" : "نوتو سنس");
            labels[2] = "PERSIAN TEXT SIZE"; labelsFa[2] = "اندازه نوشته فارسی";
            snprintf(values[2], sizeof(values[2]), "%s", persianTextSize == 0 ? "12 PX" : "16 PX");
            valuesFa[2] = persianTextSize == 0 ? "۱۲ پیکسل" : "۱۶ پیکسل";
            labels[3] = "MENU FONT SIZE"; labelsFa[3] = "اندازه فونت منو";
            snprintf(values[3], sizeof(values[3]), "%s", englishFontName());
            valuesFa[3] = englishMenuFont == 0 ? "فونت ۲" : (englishMenuFont == 1 ? "فونت ۴" : "فونت ۶");
            labels[4] = "ENGLISH FONT"; labelsFa[4] = "فونت انگلیسی";
            snprintf(values[4], sizeof(values[4]), "%s", englishFontFamilyName());
            valuesFa[4] = englishFontFamily == 1 ? "DM Sans" : "اصلی";
            labels[5] = "MENU LABEL SIZE"; labelsFa[5] = "اندازه نوشته منو";
            snprintf(values[5], sizeof(values[5]), "%s", menuFontSize == 0 ? "COMPACT" : "STANDARD");
            valuesFa[5] = menuFontSize == 0 ? "کوچک" : "استاندارد";
            labels[6] = "BACK"; labelsFa[6] = "بازگشت";
            break;
        case 5: { // Clock
            uint8_t clockHour = 0;
            uint8_t clockMinute = 0;
            const bool clockOk = InternalClock::getHourMinute(clockHour, clockMinute);
            labels[0] = "HOUR"; labelsFa[0] = "ساعت";
            if (clockOk) snprintf(values[0], sizeof(values[0]), "%02u", static_cast<unsigned>(clockHour));
            else snprintf(values[0], sizeof(values[0]), "--");
            labels[1] = "MINUTE"; labelsFa[1] = "دقیقه";
            if (clockOk) snprintf(values[1], sizeof(values[1]), "%02u", static_cast<unsigned>(clockMinute));
            else snprintf(values[1], sizeof(values[1]), "--");
            labels[2] = "WI-FI SYNC"; labelsFa[2] = "همگام‌سازی وای‌فای";
            if (!InternalClock::autoSyncEnabled()) {
                snprintf(values[2], sizeof(values[2]), "OFF"); valuesFa[2] = "خاموش";
            } else if (InternalClock::wasSynced()) {
                snprintf(values[2], sizeof(values[2]), "ON - SYNCED"); valuesFa[2] = "روشن - همگام";
            } else {
                snprintf(values[2], sizeof(values[2]), "ON"); valuesFa[2] = "روشن";
            }
            labels[3] = "UTC OFFSET"; labelsFa[3] = "اختلاف با UTC";
            {
                const int16_t off = InternalClock::utcOffsetMinutes();
                const int16_t absOff = static_cast<int16_t>(off < 0 ? -off : off);
                snprintf(values[3], sizeof(values[3]), "UTC%c%d:%02d", off < 0 ? '-' : '+',
                         static_cast<int>(absOff / 60), static_cast<int>(absOff % 60));
            }
            labels[4] = "BACK"; labelsFa[4] = "بازگشت";
            break;
        }
    }

    int16_t firstY = 90;
    int16_t rowH = 48;
    int16_t rowGap = 8;
    if (count == 3) { firstY = 84; rowH = 36; rowGap = 5; }
    if (count >= 7) { firstY = 78; rowH = 18; rowGap = 1; }
    else if (count >= 5) { firstY = 78; rowH = 20; rowGap = 2; }

    for (uint8_t i = 0; i < count; ++i) {
        const int16_t y = firstY + static_cast<int16_t>(i) * (rowH + rowGap);
        const bool selected = settingsItemSelection == i;
        if (i == count - 1U) {
            drawSettingsBackRow(x + 8, width - 16, y, rowH, selected);
            continue;
        }
        const uint16_t bg = selected ? C_PANEL2 : C_PANEL;
        tft.fillRoundRect(x + 8, y, width - 16, rowH, 7, bg);
        tft.drawRoundRect(x + 8, y, width - 16, rowH, 7,
                          selected && settingsItemEditMode ? C_CYAN : (selected ? C_CYAN_DARK : C_BORDER));
        if (count >= 5) {
            drawSettingsText(labels[i], labelsFa[i], x + 12, y + 2,
                             (width / 2) - 18, rowH - 4, C_MUTED, bg);
            drawSettingsText(values[i], valuesFa[i], x + (width / 2) + 2, y + 2,
                             (width / 2) - 14, rowH - 4,
                             selected ? C_WHITE : C_CYAN, bg);
        } else {
            drawSettingsText(labels[i], labelsFa[i], x + 15, y + 2,
                             width - 30, rowH / 2, C_MUTED, bg);
            drawSettingsText(values[i], valuesFa[i], x + 15, y + rowH / 2,
                             width - 30, rowH / 2 - 1,
                             selected ? C_WHITE : C_CYAN, bg);
        }
    }

    if (settingsItemEditMode) {
        drawSettingsHint("HOLD + TURN: ADJUST   RELEASE: DONE",
                         "فشار و چرخش: تغییر   رها کردن: پایان");
    } else if (backSelected) {
        drawSettingsHint("CLICK: BACK", "کلیک: بازگشت");
    } else {
        drawSettingsHint("TURN: SELECT   HOLD + TURN: ADJUST",
                         "چرخش: انتخاب   فشار و چرخش: تغییر");
    }
}

constexpr int16_t COMPACT_TEXT_X = COMPACT_INFO_X + 12;
constexpr int16_t COMPACT_TEXT_W = 304 - COMPACT_TEXT_X;

void drawCompactTrackFields(const AudioHubState::PlaybackInfo& info, bool onlyIfOverflow) {
    drawTrackField(trackTitleText(info, TextVariant::Compact), COMPACT_TEXT_X, 66, COMPACT_TEXT_W, 20,
                   C_WHITE, 1, C_PANEL, 60, 28, onlyIfOverflow, true, 96);
    drawTrackField(trackArtistText(info, TextVariant::Compact), COMPACT_TEXT_X, 96, COMPACT_TEXT_W, 20,
                   C_CYAN, 1, C_PANEL, 90, 28, onlyIfOverflow, true, 96);
}

void drawCompactStateLabel(const AudioHubState::PlaybackInfo& info) {
    drawTextBox(playbackStateText(info, true), COMPACT_INFO_X + 10, 121, COMPACT_TEXT_W + 2, 18,
                playbackStateColor(info, C_RED), C_PANEL, TextAlign::Start, 1, 96);
}

void drawCompactConnectionRow(const AudioHubState::PlaybackInfo& info) {
    drawStatusPill(COMPACT_CARD_X, COMPACT_PILL_Y, COMPACT_CARD_W, COMPACT_PILL_H);
    drawPhoneStatusRow(COMPACT_CARD_X, COMPACT_CARD_W, COMPACT_PILL_Y, COMPACT_PILL_H, info);
}

void drawHomeCompact(const AudioHubState::PlaybackInfo& info) {
    // Clearing the compact card invalidates any remembered marquee pixels first.
    invalidateTextCache();
    fillBackdropGlassRoundRect(COMPACT_CARD_X, COMPACT_CARD_Y, COMPACT_CARD_W, COMPACT_CARD_H,
                               PLAYER_CARD_R, C_PANEL, 96);
    tft.drawRoundRect(COMPACT_CARD_X, COMPACT_CARD_Y, COMPACT_CARD_W, COMPACT_CARD_H, PLAYER_CARD_R, C_CYAN_DARK);
    drawAlbumArtAt(COMPACT_COVER_X, COMPACT_COVER_Y, COMPACT_COVER_SIZE, false);
    tft.fillRoundRect(COMPACT_INFO_X, 60, 3, 80, 1, C_CYAN_DARK);

    drawCompactTrackFields(info, false);
    drawCompactStateLabel(info);
    drawCompactProgress(info, true);
    drawStatusPill(COMPACT_CARD_X, COMPACT_PILL_Y, COMPACT_CARD_W, COMPACT_PILL_H);
    drawCompactConnectionRow(info);
}

void drawPageContent(const AudioHubState::PlaybackInfo& info) {
    switch (activePage) {
        case DisplayEngine::Page::Home:
        case DisplayEngine::Page::NowPlaying:
            // With the grid/list overlay open the page underneath is left untouched.
            if (isLeftRailActive()) drawHomeCompact(info);
            else if (!sidebarOpen) drawHomeFull(info);
            break;
        case DisplayEngine::Page::Details: drawDetails(info); break;
        case DisplayEngine::Page::RgbLighting: drawRgbLightingPage(); break;
        case DisplayEngine::Page::Equalizer:
        case DisplayEngine::Page::Visualizer:
        case DisplayEngine::Page::DisplayStudio:
        case DisplayEngine::Page::InputSelector:
        case DisplayEngine::Page::PcLauncher: drawModulePlaceholder(); break;
        case DisplayEngine::Page::Settings: drawSettingsPage(); break;
    }
}

template <typename Canvas>
void drawMiniMenuIcon(Canvas& canvas, uint8_t index, int16_t cx, int16_t cy, uint16_t color);

// Scale the existing 24px icon set to 16px for the narrower rail. Grid/List
// icons continue to use their original full-size drawing path.
template <typename Canvas>
struct ScaledIconCanvas {
    Canvas& c;
    int16_t cx, cy, num, den;
    int16_t len(int16_t v) const {
        return static_cast<int16_t>((v * num + (v >= 0 ? den / 2 : -den / 2)) / den);
    }
    int16_t sx(int16_t x) const { return static_cast<int16_t>(cx + len(static_cast<int16_t>(x - cx))); }
    int16_t sy(int16_t y) const { return static_cast<int16_t>(cy + len(static_cast<int16_t>(y - cy))); }
    static int16_t atLeast(int16_t v, int16_t minimum) { return v < minimum ? minimum : v; }
    void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color) {
        c.drawLine(sx(x0), sy(y0), sx(x1), sy(y1), color);
    }
    void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) {
        c.drawFastHLine(sx(x), sy(y), atLeast(static_cast<int16_t>(sx(x + w) - sx(x)), 1), color);
    }
    void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) {
        c.drawFastVLine(sx(x), sy(y), atLeast(static_cast<int16_t>(sy(y + h) - sy(y)), 1), color);
    }
    void drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t radius, uint16_t color) {
        c.drawRoundRect(sx(x), sy(y), atLeast(static_cast<int16_t>(sx(x + w) - sx(x)), 3),
                        atLeast(static_cast<int16_t>(sy(y + h) - sy(y)), 3), len(radius), color);
    }
    void drawCircle(int16_t x, int16_t y, int16_t radius, uint16_t color) {
        c.drawCircle(sx(x), sy(y), atLeast(len(radius), 1), color);
    }
    void fillCircle(int16_t x, int16_t y, int16_t radius, uint16_t color) {
        c.fillCircle(sx(x), sy(y), atLeast(len(radius), 1), color);
    }
    void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                      int16_t x2, int16_t y2, uint16_t color) {
        c.fillTriangle(sx(x0), sy(y0), sx(x1), sy(y1), sx(x2), sy(y2), color);
    }
};

uint8_t menuIconId(uint8_t index) {
    return index < MENU_COUNT ? MENU_ICON_IDS[index] : 9;
}

void drawMenuIcon(uint8_t index, int16_t cx, int16_t cy, uint16_t color) {
    drawMiniMenuIcon(tft, menuIconId(index), cx, cy, color);
}

template <typename Canvas>
void drawMiniMenuIcon(Canvas& canvas, uint8_t index, int16_t cx, int16_t cy, uint16_t color) {
    // Shared 24px icon geometry; ScaledIconCanvas fits it into the 40px rail item.
    switch (index) {
        case 0: // Home
            canvas.drawLine(cx - 11, cy, cx, cy - 10, color);
            canvas.drawLine(cx, cy - 10, cx + 11, cy, color);
            canvas.drawRoundRect(cx - 9, cy - 1, 18, 13, 3, color);
            canvas.drawFastVLine(cx, cy + 3, 8, color);
            break;
        case 1: // Now Playing
            canvas.drawRoundRect(cx - 12, cy - 10, 24, 20, 4, color);
            canvas.fillTriangle(cx - 4, cy - 7, cx - 4, cy + 7, cx + 7, cy, color);
            break;
        case 2: // Details
            canvas.drawRoundRect(cx - 9, cy - 12, 18, 24, 3, color);
            canvas.drawFastHLine(cx - 6, cy - 6, 12, color);
            canvas.drawFastHLine(cx - 6, cy, 12, color);
            canvas.drawFastHLine(cx - 6, cy + 6, 10, color);
            break;
        case 3: // Equalizer
            for (int8_t i = 0; i < 4; ++i) {
                const int16_t x = cx - 10 + i * 7;
                canvas.drawFastVLine(x, cy - 11, 22, color);
                canvas.fillCircle(x, cy + ((i & 1) ? -4 : 4), 3, color);
            }
            break;
        case 4: // Visualizer
            canvas.drawFastVLine(cx - 12, cy - 5, 10, color);
            canvas.drawFastVLine(cx - 6, cy - 10, 20, color);
            canvas.drawFastVLine(cx, cy - 7, 14, color);
            canvas.drawFastVLine(cx + 6, cy - 12, 24, color);
            canvas.drawFastVLine(cx + 12, cy - 4, 8, color);
            break;
        case 5: // RGB Lighting
            canvas.drawCircle(cx, cy, 11, color);
            // Keep the RGB Lighting glyph monochrome like the rest of the
            // navigation icons. The RGB effect is configured on its own page.
            canvas.fillCircle(cx, cy - 11, 3, color);
            canvas.fillCircle(cx - 9, cy + 6, 3, color);
            canvas.fillCircle(cx + 9, cy + 6, 3, color);
            break;
        case 6: // Display
            canvas.drawRoundRect(cx - 12, cy - 10, 24, 18, 3, color);
            canvas.drawFastVLine(cx, cy + 8, 4, color);
            canvas.drawFastHLine(cx - 7, cy + 12, 14, color);
            break;
        case 7: // Inputs
            canvas.drawCircle(cx - 6, cy, 5, color);
            canvas.drawCircle(cx + 6, cy, 5, color);
            canvas.drawFastHLine(cx - 1, cy, 2, color);
            break;
        case 8: // PC Link
            canvas.drawRoundRect(cx - 12, cy - 10, 24, 18, 3, color);
            canvas.drawFastVLine(cx, cy + 8, 4, color);
            canvas.drawFastHLine(cx - 7, cy + 12, 14, color);
            break;
        default: // Settings
            canvas.drawCircle(cx, cy, 9, color);
            canvas.drawCircle(cx, cy, 3, color);
            for (uint8_t a = 0; a < 8; ++a) {
                const float angle = static_cast<float>(a) * 0.785398f;
                const int16_t x1 = cx + static_cast<int16_t>(cosf(angle) * 9.0f);
                const int16_t y1 = cy + static_cast<int16_t>(sinf(angle) * 9.0f);
                const int16_t x2 = cx + static_cast<int16_t>(cosf(angle) * 12.0f);
                const int16_t y2 = cy + static_cast<int16_t>(sinf(angle) * 12.0f);
                canvas.drawLine(x1, y1, x2, y2, color);
            }
            break;
    }
}

// Spotify-style rail item: no card for idle entries; the active entry gets a soft
// rounded highlight, a thin accent bar and accent-coloured icon + label.
// Draws on any canvas (the slide-in sprite, or the TFT when the sprite is missing).
template <typename Canvas>
void drawRailItemOn(Canvas& canvas, int16_t index, int16_t x, int16_t y, bool toSprite) {
    const bool selected = index == menuSelection;
    const uint16_t fill = leftRailSelectedSurface();
    const uint16_t accent = leftRailAccent();
    const uint16_t fg = selected ? accent : leftRailText();
    if (selected) {
        // Solid selection card: no album-wallpaper blending inside navigation.
        canvas.fillRoundRect(x, y, RAIL_ITEM_W, RAIL_ROW_H, 8, fill);
        canvas.fillRoundRect(x, y + 9, 3, RAIL_ROW_H - 18, 1, accent);
    }

    if (menuContentMode == 0 || menuContentMode == 2) {
        const int16_t iconY = menuContentMode == 0 ? y + RAIL_ROW_H / 2 : y + 11;
        const int16_t centerX = x + RAIL_ITEM_W / 2;
        ScaledIconCanvas<Canvas> scaled{canvas, centerX, iconY, 2, 3};
        drawMiniMenuIcon(scaled, menuIconId(static_cast<uint8_t>(index)), centerX, iconY, fg);
    }
    if (menuContentMode == 1 || menuContentMode == 2) {
        const char* label = railLabel(static_cast<uint8_t>(index));
        const int16_t labelX = x + 2;
        const int16_t labelW = RAIL_ITEM_W - 4;
        const int16_t labelY = menuContentMode == 1 ? y + 4 : y + 20;
        const int16_t labelH = menuContentMode == 1 ? RAIL_ROW_H - 8 : 12;
        if (uiLanguage == 1 && persianReady && containsNonAscii(label)) {
            char clean[120];
            sanitizePersian(label, clean, sizeof(clean));
            arabic.setFont(selectedPersianMenuFontForHeight(labelH));
            if (persianTextWidth(clean) > labelW) arabic.setFont(persianFontForPixels(10));
            arabic.setAlign(AR_ALIGN_CENTER);
            arabic.setDirection(ArabicBidi::DIR_RTL);
            arabic.setTextColor(fg);
            arabic.setLineSpacing(0);
            const int16_t lineHeight = arabic.lineHeight() > 0 ? arabic.lineHeight() : labelH;
            const int16_t textY = labelY + ((labelH - lineHeight) / 2);
            int16_t clipX = labelX;
            int16_t clipY = labelY;
            int16_t clipRight = static_cast<int16_t>(labelX + labelW);
            int16_t clipBottom = static_cast<int16_t>(labelY + labelH);
            if (!toSprite && uiClipActive) {
                if (clipX < uiClipX) clipX = uiClipX;
                if (clipY < uiClipY) clipY = uiClipY;
                if (clipRight > uiClipX + uiClipW) clipRight = static_cast<int16_t>(uiClipX + uiClipW);
                if (clipBottom > uiClipY + uiClipH) clipBottom = static_cast<int16_t>(uiClipY + uiClipH);
            }
            if (clipRight > clipX && clipBottom > clipY) {
                canvas.setViewport(clipX, clipY,
                                   static_cast<int16_t>(clipRight - clipX),
                                   static_cast<int16_t>(clipBottom - clipY), false);
                arabic.drawText(canvas, labelX + labelW / 2, textY, clean);
            }
            if (toSprite) canvas.setViewport(0, 0, LEFT_RAIL_W, SCREEN_H - HEADER_H - 1, false);
            else if (uiClipActive) canvas.setViewport(uiClipX, uiClipY, uiClipW, uiClipH, false);
            else canvas.setViewport(0, 0, SCREEN_W, SCREEN_H, false);
        } else {
            const uint8_t font = menuContentMode == 2 ? 0 : menuLabelFont(label, labelW, labelH);
            uiSetTextDatum(canvas, MC_DATUM);
            uiSetTextColor(canvas, fg, fill, true);
            canvas.setTextWrap(false);
            uiDrawString(canvas, label, labelX + labelW / 2,
                         labelY + labelH / 2, font);
            uiSetTextDatum(canvas, TL_DATUM);
        }
    }
}

void drawLeftRailItem(int16_t index, int16_t row, int16_t offsetX) {
    if (index < 0 || index >= MENU_COUNT) return;
    drawRailItemOn(tft, index, static_cast<int16_t>(offsetX + RAIL_ITEM_X),
                   static_cast<int16_t>(HEADER_H + 4 + row * RAIL_ROW_STEP), false);
}

void drawLeftRailSpriteItem(int16_t index, int16_t row) {
    if (index < 0 || index >= MENU_COUNT || !leftRailSpriteReady) return;
    drawRailItemOn(leftRailSprite, index, RAIL_ITEM_X,
                   static_cast<int16_t>(3 + row * RAIL_ROW_STEP), true);
}

void rebuildLeftRailSprite() {
    if (!leftRailSpriteReady) return;
    fillLeftRailSpriteSurface();
    leftRailSprite.drawFastVLine(LEFT_RAIL_W - 1, 0,
                                 SCREEN_H - HEADER_H - 1, C_BORDER);
    for (int16_t row = 0; row < LEFT_RAIL_VISIBLE_ROWS; ++row) {
        const int16_t index = menuScroll + row;
        if (index >= MENU_COUNT) break;
        drawLeftRailSpriteItem(index, row);
    }
    leftRailSpriteDirty = false;
}

void drawLeftRailFrame(int16_t offsetX) {
    const int16_t oldLeft = lastLeftRailDrawOffset;
    const int16_t oldRight = oldLeft + LEFT_RAIL_W;
    const int16_t newRight = offsetX + LEFT_RAIL_W;
    // Restore only the strip the rail just uncovered (the page backdrop on the
    // Music Player), not the whole rail area, so the slide never flashes.
    if (offsetX < oldLeft) {
        paintBackdrop(newRight, HEADER_H + 1, oldRight - newRight, SCREEN_H - HEADER_H - 1);
    } else if (offsetX > oldLeft) {
        paintBackdrop(oldLeft, HEADER_H + 1, offsetX - oldLeft, SCREEN_H - HEADER_H - 1);
    }

    if (leftRailSpriteReady) {
        if (leftRailSpriteDirty) rebuildLeftRailSprite();
        // Push a pre-rendered rail image while it slides. This avoids
        // rasterizing every icon and label on every animation frame.
        leftRailSprite.pushSprite(offsetX, HEADER_H + 1);
    } else {
        // Fallback path uses the same opaque theme surface as the sprite path.
        tft.fillRect(offsetX, HEADER_H + 1, LEFT_RAIL_W, SCREEN_H - HEADER_H - 1,
                     leftRailSurface());
        tft.drawFastVLine(offsetX + LEFT_RAIL_W - 1, HEADER_H + 2,
                          SCREEN_H - HEADER_H - 2, C_BORDER);
        invalidateTextCache();
        for (int16_t row = 0; row < LEFT_RAIL_VISIBLE_ROWS; ++row) {
            const int16_t index = menuScroll + row;
            if (index >= MENU_COUNT) break;
            drawLeftRailItem(index, row, offsetX);
        }
    }
    lastLeftRailDrawOffset = offsetX;
}

void drawGridMenuItem(int16_t index) {
    if (index < 0 || index >= MENU_COUNT) return;
    constexpr int16_t CARD_W = 96;
    constexpr int16_t CARD_H = 46;
    constexpr int16_t GAP_X = 7;
    constexpr int16_t GAP_Y = 1;
    constexpr int16_t START_X = 9;
    constexpr int16_t START_Y = 46;
    constexpr int16_t COLUMNS = 3;
    // Persian reads right-to-left, so the grid fills from the right edge.
    const int16_t rawCol = index % COLUMNS;
    const int16_t col = uiPersian() ? static_cast<int16_t>(COLUMNS - 1 - rawCol) : rawCol;
    const int16_t row = index / COLUMNS;
    const int16_t x = START_X + col * (CARD_W + GAP_X);
    const int16_t y = START_Y + row * (CARD_H + GAP_Y);
    const bool selected = index == menuSelection;
    const uint16_t edge = selected ? C_CYAN : C_BORDER;
    const uint16_t fg = selected ? C_WHITE : C_MUTED;
    const uint16_t fill = selected ? C_PANEL2 : C_BG;

    fillBackdropGlassRoundRect(x, y, CARD_W, CARD_H, 8, fill, selected ? 72 : 30);
    tft.drawRoundRect(x, y, CARD_W, CARD_H, 8, edge);
    if (selected) tft.drawRoundRect(x + 2, y + 2, CARD_W - 4, CARD_H - 4, 7, C_CYAN_DARK);

    if (menuContentMode == 0 || menuContentMode == 2) {
        const int16_t iconY = menuContentMode == 0 ? y + 23 : y + 12;
        drawMenuIcon(static_cast<uint8_t>(index), x + CARD_W / 2, iconY,
                      selected ? C_CYAN : C_MUTED);
    }
    if (menuContentMode == 1) {
        drawMenuLabel(static_cast<uint8_t>(index), x + 3, y + 4,
                      CARD_W - 6, CARD_H - 8, fg, fill);
    } else if (menuContentMode == 2) {
        drawMenuLabel(static_cast<uint8_t>(index), x + 3, y + 27,
                      CARD_W - 6, 17, fg, fill);
    }
}

void drawGridMenu() {
    invalidateTextCache();
    for (int16_t index = 0; index < MENU_COUNT; ++index) drawGridMenuItem(index);
}

void drawNavListItem(int16_t index, int16_t row) {
    if (index < 0 || index >= MENU_COUNT) return;
    constexpr int16_t ROW_H = 40;
    constexpr int16_t ROW_STEP = 43;
    constexpr int16_t X = 8;
    constexpr int16_t W = 304;
    constexpr int16_t Y0 = 52;
    const int16_t y = Y0 + row * ROW_STEP;
    const bool selected = index == menuSelection;
    const uint16_t fill = selected ? C_PANEL2 : C_BG2;
    const uint16_t fg = selected ? C_WHITE : C_MUTED;
    fillBackdropGlassRoundRect(X, y, W, ROW_H, 8, fill, selected ? 72 : 30);
    const bool rtl = uiPersian();
    if (selected) {
        tft.fillRoundRect(rtl ? X + W - 3 : X, y + 5, 3, ROW_H - 10, 1, C_CYAN);
        tft.drawRoundRect(X, y, W, ROW_H, 8, C_CYAN_DARK);
    }

    if (menuContentMode == 0 || menuContentMode == 2) {
        const int16_t iconX = menuContentMode == 0 ? X + W / 2 : (rtl ? X + W - 20 : X + 20);
        drawMiniMenuIcon(tft, menuIconId(static_cast<uint8_t>(index)), iconX, y + ROW_H / 2,
                         selected ? C_CYAN : C_MUTED);
    }
    if (menuContentMode == 1) {
        drawMenuLabel(static_cast<uint8_t>(index), X + 8, y + 3,
                      W - 16, ROW_H - 6, fg, fill);
    } else if (menuContentMode == 2) {
        drawMenuLabel(static_cast<uint8_t>(index), rtl ? X + 8 : X + 37, y + 3,
                      W - 45, ROW_H - 6, fg, fill);
    }
}

void drawNavList() {
    invalidateTextCache();
    for (int16_t row = 0; row < OVERLAY_VISIBLE_ROWS; ++row) {
        const int16_t index = menuScroll + row;
        if (index >= MENU_COUNT) break;
        drawNavListItem(index, row);
    }
}

void drawMenuPositionLabel() {
    const bool rtl = uiPersian();
    char pageLabel[16];
    snprintf(pageLabel, sizeof(pageLabel), "%d / %u", menuSelection + 1, MENU_COUNT);
    drawTextBox(pageLabel, rtl ? 10 : 261, 40, 50, 16, C_MUTED, C_BG2,
                rtl ? TextAlign::Left : TextAlign::Right, 1);
}

void drawSidebarOverlay() {
    invalidateTextCache();
    fillBackdropGlassRect(0, HEADER_H + 1, SCREEN_W, SCREEN_H - HEADER_H - 1, C_BG2, 42);
    drawTextBox(tr("NAVIGATION", "پیمایش"), uiPersian() ? 160 : 10, 40, 150, 16,
                C_CYAN, C_BG2, TextAlign::Start, 1);
    drawMenuPositionLabel();
    if (menuLayout == 1) drawNavList();
    else drawGridMenu();
}

void drawSidebarOverlayClipped(int16_t clipX, int16_t clipWidth) {
    if (clipWidth <= 0) return;
    if (clipX < 0) { clipWidth += clipX; clipX = 0; }
    if (clipX >= SCREEN_W || clipWidth <= 0) return;
    if (clipX + clipWidth > SCREEN_W) clipWidth = SCREEN_W - clipX;
    uiClipActive = true;
    uiClipX = clipX;
    uiClipY = HEADER_H + 1;
    uiClipW = clipWidth;
    uiClipH = SCREEN_H - HEADER_H - 1;
    tft.setViewport(uiClipX, uiClipY, uiClipW, uiClipH, false);
    drawSidebarOverlay();
    uiClipActive = false;
    uiClipX = uiClipY = uiClipW = uiClipH = 0;
    tft.setViewport(0, 0, SCREEN_W, SCREEN_H, false);
}

void drawSidebarOverlayClipped(int16_t revealWidth) {
    drawSidebarOverlayClipped(0, revealWidth);
}

void drawSidebar() {
    if (!sidebarOpen) return;
    if (menuLayout == 2) {
        drawLeftRailFrame(leftRailOffset);
        return;
    }
    if (sidebarAnimating) drawSidebarOverlayClipped(overlayRevealWidth);
    else drawSidebarOverlay();
}

void renderVolumeOverlay() {
    if (!volumeOverlayVisible || overlayVolume < 0) return;
    constexpr int16_t x = 224;
    constexpr int16_t y = 3;
    constexpr int16_t w = 92;
    constexpr int16_t h = 31;
    tft.fillRoundRect(x, y, w, h, 7, C_PANEL2);
    tft.drawRoundRect(x, y, w, h, 7, C_CYAN_DARK);

    char label[24];
    if (uiPersian()) snprintf(label, sizeof(label), "صدا %d", overlayVolume);
    else snprintf(label, sizeof(label), "VOL %d", overlayVolume);
    drawTextBox(label, x + 5, y + 2, w - 10, 13, C_WHITE, C_PANEL2, TextAlign::Center, 1);

    const int16_t barX = x + 7;
    const int16_t barW = w - 14;
    const int16_t fill = static_cast<int16_t>((overlayVolume * barW) / 150);
    tft.fillRoundRect(barX, y + 21, barW, 4, 2, C_BG);
    if (fill > 0) tft.fillRoundRect(barX, y + 21, fill, 4, 2, C_CYAN);
}

void renderProgressOnly() {
    if (activePage != DisplayEngine::Page::Home &&
        activePage != DisplayEngine::Page::NowPlaying) return;
    if (isLeftRailActive()) {
        if (millis() - lastCompactProgressAt >= 100) drawCompactProgress(lastInfo, false);
        return;
    }
    if (sidebarOpen) return;
    drawProgressWidget(lastInfo, FULL_TEXT_X, FULL_BAR_Y, FULL_TEXT_W, FULL_BAR_Y + 9,
                       C_PANEL, fullProgressCache, false);
}

void renderBody(bool clearFirst = true) {
    invalidateTextCache();

    // Grid/List navigation is an overlay. Draw only the menu panel so the
    // existing page remains underneath it during the slide transition.
    if (sidebarOpen && menuLayout != 2) {
        drawSidebar();
        return;
    }

    if (isLeftRailActive()) {
        if (clearFirst) {
            // Clear everything the rail is not covering yet (all of it when the
            // slide-in starts, so no piece of the old full-width layout lingers).
            int16_t clearX = static_cast<int16_t>(leftRailOffset + LEFT_RAIL_W);
            if (clearX < 0) clearX = 0;
            paintBackdrop(clearX, HEADER_H + 1, static_cast<int16_t>(SCREEN_W - clearX),
                          SCREEN_H - HEADER_H - 1);
        }
        drawPageContent(lastInfo);
        drawSidebar();
    } else {
        if (clearFirst) paintBackdrop(0, HEADER_H + 1, SCREEN_W, SCREEN_H - HEADER_H - 1);
        drawPageContent(lastInfo);
    }

}

void render() {
    leftRailSpriteDirty = true;
    invalidateTextCache();
    fullProgressCache = {-1, UINT32_MAX, UINT32_MAX};
    compactProgressCache = {-1, UINT32_MAX, UINT32_MAX};
    lastCompactProgressAt = 0;
    drawBackground();
    drawBrandHeader();
    // drawBackground() already painted the whole backdrop; do not push it twice.
    renderBody(!backdropActive());
}

void finishSidebarClose() {
    sidebarOpen = false;
    sidebarClosing = false;
    sidebarAnimating = false;
    leftRailOffset = -LEFT_RAIL_W;
    overlayRevealWidth = 0;
    lastLeftRailDrawOffset = -LEFT_RAIL_W;
    invalidateTextCache();
    renderBody();
    if (sidebarAutoClosePending) {
        sidebarAutoClosed = true;
        sidebarAutoClosePending = false;
    }
}

uint16_t selectedSidebarAnimationDuration() {
    if (animationMode == 2) return 170;
    return 360;
}

void beginSidebarClose() {
    if (!sidebarOpen || sidebarClosing) return;
    sidebarClosing = true;
    sidebarAnimating = animationMode != 0;
    sidebarAnimationAt = millis();
    sidebarAnimationDuration = selectedSidebarAnimationDuration();
    if (menuLayout == 2) {
        sidebarAnimationFrom = leftRailOffset;
        sidebarAnimationTo = -LEFT_RAIL_W;
        if (!sidebarAnimating || sidebarAnimationFrom == sidebarAnimationTo) finishSidebarClose();
    } else {
        sidebarAnimationFrom = overlayRevealWidth;
        sidebarAnimationTo = 0;
        if (!sidebarAnimating || sidebarAnimationFrom <= 0) finishSidebarClose();
    }
}

int16_t easedAnimationValue(int16_t from, int16_t to, uint32_t elapsed, uint16_t duration) {
    if (duration == 0 || elapsed >= duration) return to;
    const int64_t t = (static_cast<int64_t>(elapsed) * 1000LL) / duration;
    const int64_t eased = (t * t * (3000LL - 2LL * t)) / 1000000LL;
    return static_cast<int16_t>(from + ((static_cast<int64_t>(to - from) * eased) / 1000LL));
}

void serviceSidebarAnimation() {
    if (!sidebarAnimating) return;
    const uint32_t now = millis();
    const uint32_t elapsed = now - sidebarAnimationAt;
    if (elapsed < 16U) return;

    if (menuLayout == 2) {
        const int16_t previousOffset = leftRailOffset;
        leftRailOffset = easedAnimationValue(sidebarAnimationFrom, sidebarAnimationTo,
                                             elapsed, sidebarAnimationDuration);
        if (leftRailOffset != previousOffset) drawLeftRailFrame(leftRailOffset);
        const bool finished = elapsed >= sidebarAnimationDuration;
        if (finished && sidebarClosing) {
            finishSidebarClose();
            return;
        }
        if (finished) sidebarAnimating = false;
        return;
    }

    const int16_t previousWidth = overlayRevealWidth;
    overlayRevealWidth = easedAnimationValue(sidebarAnimationFrom, sidebarAnimationTo,
                                              elapsed, sidebarAnimationDuration);
    if (overlayRevealWidth != previousWidth) {
        if (sidebarClosing) {
            const int16_t newlyExposed = previousWidth - overlayRevealWidth;
            if (newlyExposed > 0) {
                paintBackdrop(overlayRevealWidth, HEADER_H + 1, newlyExposed,
                              SCREEN_H - HEADER_H - 1);
            }
        } else {
            drawSidebarOverlayClipped(previousWidth, overlayRevealWidth - previousWidth);
        }
    }

    if (elapsed >= sidebarAnimationDuration) {
        if (sidebarClosing) {
            finishSidebarClose();
            return;
        }
        overlayRevealWidth = SCREEN_W;
        sidebarAnimating = false;
    }
}

void beginSidebarOpen() {
    sidebarOpen = true;
    sidebarClosing = false;
    sidebarAutoClosePending = false;
    sidebarAutoClosed = false;
    sidebarAnimating = animationMode != 0;
    sidebarAnimationAt = millis();
    sidebarAnimationDuration = selectedSidebarAnimationDuration();
    menuSelection = menuIndexForPage(activePage);
    const int16_t visibleRows = menuLayout == 2 ? LEFT_RAIL_VISIBLE_ROWS :
                                (menuLayout == 1 ? OVERLAY_VISIBLE_ROWS : MENU_COUNT);
    menuScroll = menuSelection >= visibleRows ? menuSelection - visibleRows + 1 : 0;

    if (menuLayout == 2) {
        // Start fully outside the left edge and move toward x=0: left-to-right.
        leftRailSpriteDirty = true;
        leftRailOffset = sidebarAnimating ? -LEFT_RAIL_W : 0;
        lastLeftRailDrawOffset = -LEFT_RAIL_W;
        sidebarAnimationFrom = leftRailOffset;
        sidebarAnimationTo = 0;
        renderBody();
    } else {
        // Grid/List are revealed from x=0 toward SCREEN_W: left-to-right.
        overlayRevealWidth = sidebarAnimating ? 0 : SCREEN_W;
        sidebarAnimationFrom = overlayRevealWidth;
        sidebarAnimationTo = SCREEN_W;
        if (!sidebarAnimating) drawSidebarOverlay();
    }
}

bool redrawArtworkOnly() {
    const bool homePage = activePage == DisplayEngine::Page::Home || activePage == DisplayEngine::Page::NowPlaying;
    if (!homePage) return false;
    const bool rail = isLeftRailActive();
    if (sidebarOpen && !rail) return false; // grid/list overlay covers the page
    const int16_t x = rail ? COMPACT_COVER_X : COVER_X;
    const int16_t y = rail ? COMPACT_COVER_Y : COVER_Y;
    const int16_t size = rail ? COMPACT_COVER_SIZE : COVER_SIZE;
    const bool flushLeft = !rail;

    if (albumArtValid && backdropGeneration != albumArtGeneration &&
        !sidebarAnimating && !sidebarClosing) {
        // New cover: decode and build its backdrop off-screen first, then repaint
        // once so cover and current track metadata appear together (no double flash).
        drawAlbumArtAt(x, y, size, flushLeft, false);
        if (backdropRepaintPending) {
            backdropRepaintPending = false;
            render();
            return true;
        }
    }
    drawAlbumArtAt(x, y, size, flushLeft, true);
    return false;
}

void redrawDynamicText() {
    if ((activePage == DisplayEngine::Page::Home || activePage == DisplayEngine::Page::NowPlaying) && !sidebarOpen) {
        drawFullTrackText(lastInfo, false);
    }
}

void redrawCompactTrackText() {
    if (!isLeftRailActive() ||
        (activePage != DisplayEngine::Page::Home && activePage != DisplayEngine::Page::NowPlaying)) return;
    invalidateTextCache();
    // Repaint scrolling text fields at the same glass level as the compact card;
    // do not stamp opaque rectangles behind the title/artist while metadata changes.
    fillBackdropGlassRect(COMPACT_INFO_X + 8, 60, COMPACT_TEXT_W + 8, 28, C_PANEL, 96);
    fillBackdropGlassRect(COMPACT_INFO_X + 8, 90, COMPACT_TEXT_W + 8, 28, C_PANEL, 96);
    drawCompactTrackFields(lastInfo, false);
}

void redrawCompactStatus() {
    if (!isLeftRailActive() ||
        (activePage != DisplayEngine::Page::Home && activePage != DisplayEngine::Page::NowPlaying)) return;
    drawCompactStateLabel(lastInfo);
    drawCompactConnectionRow(lastInfo);
}

void updateMarqueeFields() {
    const bool homePage = activePage == DisplayEngine::Page::Home || activePage == DisplayEngine::Page::NowPlaying;
    if (homePage) {
        if (!sidebarOpen) drawFullTrackText(lastInfo, true);
        else if (isLeftRailActive()) drawCompactTrackFields(lastInfo, true);
    } else if (activePage == DisplayEngine::Page::Details && !(sidebarOpen && menuLayout != 2)) {
        // A grid/list overlay covers this page; never draw through it.
        DetailsValues values;
        buildDetailsValues(lastInfo, values);
        const DetailsGeometry geometry = detailsGeometry(contentPanelX(), contentPanelWidth());
        for (uint8_t i = 0; i < 7; ++i) {
            drawDetailsValue(values.value[i], geometry, static_cast<int16_t>(71 + i * 22), true, i < 4);
        }
    }
}

void drawCurrentPageHeaderTitle() {
    drawHeaderTitle();
}

bool sameMetadata(const AudioHubState::Metadata& a, const AudioHubState::Metadata& b) {
    return strncmp(a.title, b.title, sizeof(a.title)) == 0 &&
           strncmp(a.artist, b.artist, sizeof(a.artist)) == 0 &&
           strncmp(a.album, b.album, sizeof(a.album)) == 0 &&
           strncmp(a.genre, b.genre, sizeof(a.genre)) == 0 &&
           a.trackNumber == b.trackNumber && a.totalTracks == b.totalTracks;
}

void logPersianMetadataBytes(const char* field, const char* value) {
    if (value == nullptr || !containsNonAscii(value)) return;
    Serial.printf("[PERSIAN META] %s UTF-8:", field);
    for (size_t i = 0; value[i] != '\0'; ++i) {
        Serial.printf(" %02X", static_cast<unsigned int>(static_cast<uint8_t>(value[i])));
    }
    char cleaned[120];
    sanitizePersian(value, cleaned, sizeof(cleaned));
    Serial.printf(" | cleaned=%s\n", cleaned);
}


} // namespace

namespace DisplayEngine {

bool begin() {
    if (!AHConfig::ENABLE_TFT_DISPLAY) {
        Serial.println("[Display] Disabled in configuration.");
        return false;
    }

    Serial.println("[Display] Initializing Neon Glass UI...");
    settingsInsideSection = false;
    settingsItemEditMode = false;
    backlightSavePending = false;
    settingsSectionSelection = 0;
    settingsItemSelection = 0;
    rgbSelectedRow = 0;
    rgbLinkConnected = false;
    rgbStatusKnown = false;
    rgbHardwareReady = false;
    rgbCommandAccepted = false;
    rgbCommandResultKnown = false;
    rgbRemoteLedCount = 0;
    rgbProfilePending = false;
    rgbProfileInFlight = false;
    rgbSavePending = false;
    sidebarOpen = false;
    sidebarClosing = false;
    sidebarAnimating = false;
    lastLeftRailDrawOffset = -LEFT_RAIL_W;
    uiPreferencesReady = uiPreferences.begin("audiohub-ui", false);
    if (uiPreferencesReady) {
        menuLayout = uiPreferences.getUChar("layout", 0);
        if (menuLayout > 2) menuLayout = 0;
        const uint8_t legacyMenuMode = uiPreferences.getBool("icons", true) ? 2 : 1;
        menuContentMode = uiPreferences.getUChar("mview", legacyMenuMode);
        if (menuContentMode > 2) menuContentMode = 2;
        animationMode = uiPreferences.getUChar("anim", 1);
        if (animationMode > 2) animationMode = 1;
        uiLanguage = uiPreferences.getUChar("lang", 0);
        if (uiLanguage > 1) uiLanguage = 0;
        menuFontSize = uiPreferences.getUChar("mfont", 0);
        if (menuFontSize > 1) menuFontSize = 0;
        persianFontStyle = uiPreferences.getUChar("pfont", 0);
        if (persianFontStyle > 2) persianFontStyle = 0;
        englishMenuFont = uiPreferences.getUChar("efont", 0);
        if (englishMenuFont > 2) englishMenuFont = 0;
        englishFontFamily = uiPreferences.getUChar("efam", 0);
        if (englishFontFamily > 1) englishFontFamily = 0;
        persianTextSize = uiPreferences.getUChar("psz", 0);
        if (persianTextSize > 1) persianTextSize = 0;
        darkModeEnabled = uiPreferences.getBool("dark", true);
        rgbProfile.enabled = uiPreferences.getBool("rgb_on", false);
        rgbProfile.effect = uiPreferences.getUChar("rgb_fx", 0);
        if (rgbProfile.effect > 5) rgbProfile.effect = 0;
        rgbHueDegrees = uiPreferences.getUShort("rgb_hue", 198);
        rgbHueDegrees = static_cast<uint16_t>(rgbHueDegrees % 360U);
        rgbProfile.brightness = uiPreferences.getUChar("rgb_br", 35);
        if (rgbProfile.brightness > 100) rgbProfile.brightness = 35;
        rgbProfile.speed = uiPreferences.getUChar("rgb_sp", 5);
        if (rgbProfile.speed < 1 || rgbProfile.speed > 10) rgbProfile.speed = 5;
        rgbProfile.sensitivity = uiPreferences.getUChar("rgb_sn", 5);
        if (rgbProfile.sensitivity < 1 || rgbProfile.sensitivity > 10) rgbProfile.sensitivity = 5;
        if (Backlight::isAvailable()) {
            const uint8_t savedBrightness = uiPreferences.getUChar("bl", Backlight::DEFAULT_BRIGHTNESS);
            Backlight::setBrightness(savedBrightness);
        }
    }
    applyColorTheme();
    tft.init();
    tft.setRotation(AHConfig::TFT_ROTATION);
    tft.setTextWrap(false);
    tft.fillScreen(C_BG);

    leftRailSprite.setColorDepth(16);
    leftRailSpriteReady = leftRailSprite.createSprite(
        LEFT_RAIL_W, SCREEN_H - HEADER_H - 1) != nullptr;
    leftRailSpriteDirty = true;
    Serial.printf("[Display] Left rail sprite: %s (%u bytes)\n",
                  leftRailSpriteReady ? "READY" : "FALLBACK",
                  static_cast<unsigned>(LEFT_RAIL_W * (SCREEN_H - HEADER_H - 1) * 2));

    backdropPixels = allocCoverPixels(static_cast<size_t>(SCREEN_W) * SCREEN_H);
    Serial.printf("[Display] Backdrop buffer: %s (%u bytes)\n",
                  backdropPixels != nullptr ? "READY" : "UNAVAILABLE (flat background)",
                  static_cast<unsigned>(SCREEN_W * SCREEN_H * 2));

    persianReady = arabic.begin();
    if (persianReady) {
        arabic.setFont(selectedPersianFont());
        arabic.setAlign(AR_ALIGN_RIGHT);
        arabic.setDirection(ArabicBidi::DIR_AUTO);
        arabic.setLineSpacing(0);
    }

    TJpgDec.setJpgScale(1);
    TJpgDec.setSwapBytes(true);
    TJpgDec.setCallback(jpgOutput);

    lastInfo = AudioHubState::PlaybackInfo{};
    lastInfo.volumePercent = -1;
    haveInfo = true;
    displayReady = true;
    render();

    Serial.printf("[Display] Stage 6.9.12 UI ready | %ux%u | Persian=%s | CoverArt=JPEG\n",
                  static_cast<unsigned>(tft.width()),
                  static_cast<unsigned>(tft.height()),
                  persianReady ? "YES" : "ASCII fallback");
    return true;
}

void update(const AudioHubState::PlaybackInfo& info) {
    if (!displayReady) return;
    serviceBacklightPreferenceSave();
    serviceRgbPreferenceSave();
    if (colorTestActive) {
        lastInfo = info;
        haveInfo = true;
        return;
    }
    const bool metadataChanged = !haveInfo || !sameMetadata(info.metadata, lastInfo.metadata);
    const bool stateChanged = !haveInfo || info.playbackStatus != lastInfo.playbackStatus ||
        info.a2dpConnected != lastInfo.a2dpConnected || info.avrcConnected != lastInfo.avrcConnected ||
        info.audioSource != lastInfo.audioSource;
    const bool progressDue = millis() - lastProgressAt >= 16;
    const bool marqueeDue = millis() - lastMarqueeAt >= 24;
    const bool nowBarAnimationDue = millis() - lastNowBarAnimationAt >= 90;
    const bool volumeOverlayExpired = volumeOverlayVisible &&
        millis() - overlayStartedAt >= OVERLAY_LIFETIME_MS;
    const bool playbackOverlayExpired = playbackOverlayVisible &&
        millis() - overlayStartedAt >= OVERLAY_LIFETIME_MS;
    const bool sidebarExpired = sidebarOpen && !sidebarClosing &&
        millis() - lastSidebarActivityAt >= 60000UL;

    lastInfo = info;
    haveInfo = true;

    if (sidebarExpired) {
        sidebarAutoClosePending = true;
        lastSidebarActivityAt = millis();
        beginSidebarClose();
    }
    serviceSidebarAnimation();
    updateCoverAccentTransition();

    // Animate only the RGB preview strip; never redraw the full page for this.
    if (activePage == Page::RgbLighting && !sidebarOpen &&
        millis() - lastRgbPreviewAt >= 40U) {
        drawRgbPreviewBar();
    }

    // Expire transient feedback by restoring only its own header slot. The old
    // implementation repainted the entire body here, causing a visible page
    // flash and allowing stale overlay pixels/text to survive between layers.
    if (volumeOverlayExpired) {
        volumeOverlayVisible = false;
        drawHeaderTitle();
    }
    if (playbackOverlayExpired) {
        playbackOverlayVisible = false;
        drawNowBarBars(lastInfo);
    }

    if (metadataChanged || stateChanged) drawNowBar(info);
    if (metadataChanged) {
        // Log metadata bytes once per track update so stray Unicode marks can
        // be distinguished from glyphs introduced by the rendering library.
        logPersianMetadataBytes("TITLE", info.metadata.title);
        logPersianMetadataBytes("ARTIST", info.metadata.artist);
        // A new track must redraw the progress track from its new timeline.
        fullProgressCache = {-1, UINT32_MAX, UINT32_MAX};
        if (isLeftRailActive() && (activePage == DisplayEngine::Page::Home || activePage == DisplayEngine::Page::NowPlaying)) {
            redrawCompactTrackText();
        } else if (!sidebarOpen && (activePage == DisplayEngine::Page::Home || activePage == DisplayEngine::Page::NowPlaying)) {
            redrawDynamicText();
        } else if (activePage == DisplayEngine::Page::Details) {
            // Details has several changing fields; redraw only its body, not the TFT background/header.
            renderBody();
        }
    }

    if (activePage == Page::Home || activePage == Page::NowPlaying) {
        bool statusRedrawNeeded = false;
        if (phoneStatus.available && !phoneStatusFresh()) {
            phoneStatus.available = false;  // stale battery report
            statusRedrawNeeded = true;
        }
        uint8_t clockHour = 0;
        uint8_t clockMinute = 0;
        const int16_t clockNow = InternalClock::getHourMinute(clockHour, clockMinute)
            ? static_cast<int16_t>(clockHour * 60 + clockMinute) : static_cast<int16_t>(-1);
        if (clockNow != lastPhoneMinutePainted) statusRedrawNeeded = true;
        if (statusRedrawNeeded) {
            if (isLeftRailActive()) redrawCompactStatus();
            else if (!sidebarOpen) drawFullStatusRow(info);
        }
    }

    if (stateChanged) {
        if (isLeftRailActive() && (activePage == DisplayEngine::Page::Home || activePage == DisplayEngine::Page::NowPlaying)) {
            redrawCompactStatus();
        } else if ((activePage == DisplayEngine::Page::Home || activePage == DisplayEngine::Page::NowPlaying) && !sidebarOpen) {
            drawFullStateLabel(info);
            drawFullStatusRow(info);
        }
    }

    if (progressDue) {
        renderProgressOnly();
        lastProgressAt = millis();
    }
    if (marqueeDue) {
        lastMarqueeAt = millis();
        drawNowBarText(lastInfo);
        updateMarqueeFields();
    }
    if (nowBarAnimationDue) {
        lastNowBarAnimationAt = millis();
        drawNowBarBars(lastInfo);
    }
}

void redraw(const AudioHubState::PlaybackInfo& info) {
    if (!displayReady) return;
    colorTestActive = false;
    lastInfo = info;
    haveInfo = true;
    render();
}

bool isReady() { return displayReady; }

void toggleSidebar() {
    if (!displayReady) return;
    if (sidebarOpen && !sidebarClosing) {
        beginSidebarClose();
    } else if (!sidebarOpen) {
        beginSidebarOpen();
    }
    lastSidebarActivityAt = millis();
    sidebarAutoClosePending = false;
    sidebarAutoClosed = false;
}

bool isSidebarOpen() { return sidebarOpen && !sidebarClosing; }

void toggleMenuIcons() {
    menuContentMode = static_cast<uint8_t>((menuContentMode + 1U) % 3U);
    leftRailSpriteDirty = true;
    if (uiPreferencesReady) uiPreferences.putUChar("mview", menuContentMode);
    if (displayReady) {
        if (sidebarOpen && menuLayout == 2) drawLeftRailFrame(leftRailOffset);
        else if (sidebarOpen) drawSidebarOverlay();
        else renderBody();
    }
}

void refreshPage() {
    if (displayReady) renderBody();
}

void showColorTest() {
    if (!displayReady) return;
    colorTestActive = true;
    tft.fillScreen(0x0000);
    drawEnglish("RGB565 PANEL CHECK", 12, 10, 0xFFFF, 2, 0x0000);

    const uint16_t colors[8] = {
        0xF800, 0x07E0, 0x001F, 0x07FF,
        0xF81F, 0xFFE0, 0xFFFF, 0x0000
    };
    const char* labels[8] = {
        "RED", "GREEN", "BLUE", "CYAN",
        "MAGENTA", "YELLOW", "WHITE", "BLACK"
    };
    for (uint8_t i = 0; i < 8; ++i) {
        const int16_t col = i % 4;
        const int16_t row = i / 4;
        const int16_t x = 10 + col * 77;
        const int16_t y = 55 + row * 76;
        tft.fillRoundRect(x, y, 68, 52, 5, colors[i]);
        tft.drawRoundRect(x, y, 68, 52, 5, 0xFFFF);
        drawEnglish(labels[i], x + 2, y + 57, 0xFFFF, 1, 0x0000);
    }
    drawEnglish("TYPE: redraw  TO RETURN", 10, 222, 0x07FF, 1, 0x0000);
    Serial.println("[Display] RGB565 color test active. Type 'redraw' to restore the UI.");
}

void showJpegColorTest() {
    if (!displayReady) return;
    colorTestActive = true;
    tft.fillScreen(C_BG);
    drawEnglish("JPEG RGB565 PATH CHECK", 12, 12, C_WHITE, 2, C_BG);
    drawEnglish("8 COLOR 4:4:4 JPEG SAMPLE", 12, 34, C_MUTED, 1, C_BG);

    // Reset the album-art callback offsets so this sample is drawn at its
    // requested coordinates, independently from the previous cover geometry.
    jpgOffsetX = 0;
    jpgOffsetY = 0;
    TJpgDec.setJpgScale(1);
    tft.setViewport(0, 0, SCREEN_W, SCREEN_H, false);
    const uint8_t result = TJpgDec.drawJpg(96, 86, JPEG_COLOR_TEST,
                                           sizeof(JPEG_COLOR_TEST));
    tft.setViewport(0, 0, SCREEN_W, SCREEN_H, false);

    drawEnglish("RED GREEN BLUE CYAN", 82, 144, C_MUTED, 1, C_BG);
    drawEnglish("MAGENTA YELLOW WHITE BLACK", 58, 160, C_MUTED, 1, C_BG);
    drawEnglish("TYPE: redraw TO RETURN", 12, 222, C_CYAN, 1, C_BG);
    Serial.printf("[Display] JPEG color path test active | decodeResult=%u | bytes=%u\n",
                  static_cast<unsigned>(result),
                  static_cast<unsigned>(sizeof(JPEG_COLOR_TEST)));
}


void showPersianFontTest() {
    if (!displayReady || !persianReady) {
        Serial.println("[Display] Persian font preview unavailable: ArabicGFX is not ready.");
        return;
    }

    colorTestActive = true;
    tft.fillScreen(C_BG);
    drawEnglish("PERSIAN FONT GLYPH TEST", 10, 10, C_WHITE, 2, C_BG);
    drawEnglish("Sample: gaaf / ye / pe / che / zhe", 10, 31, C_MUTED, 1, C_BG);

    const char* sample = "گ چ پ ژ ی ک";
    const uint8_t previousStyle = persianFontStyle;
    const uint8_t previousSize = persianTextSize;
    const uint8_t styles[3] = {0, 1, 2};
    const char* names[3] = {"NOTO SANS", "VAZIRMATN", "AMIRI"};
    const int16_t rows[3] = {66, 119, 172};

    for (uint8_t i = 0; i < 3; ++i) {
        persianFontStyle = styles[i];
        persianTextSize = 1;
        drawEnglish(names[i], 10, rows[i] + 6, C_CYAN, 1, C_BG);
        arabic.setFont(persianFontForPixels(16));
        arabic.setAlign(AR_ALIGN_RIGHT);
        arabic.setDirection(ArabicBidi::DIR_RTL);
        arabic.setTextColor(C_WHITE, C_BG);
        arabic.setLineSpacing(0);
        tft.setViewport(145, rows[i], 165, 39, false);
        arabic.drawText(tft, 306, rows[i] + 4, sample);
        tft.setViewport(0, 0, SCREEN_W, SCREEN_H, false);
    }

    uint16_t shaped[32] = {};
    const uint16_t shapedCount = arabic.process(sample, shaped, 32);
    Serial.print("[PERSIAN SHAPER] ");
    for (uint16_t i = 0; i < shapedCount; ++i) {
        Serial.printf("U+%04X%s", static_cast<unsigned>(shaped[i]),
                      (i + 1U == shapedCount) ? "\n" : " ");
    }
    persianFontStyle = previousStyle;
    persianTextSize = previousSize;
    drawEnglish("TYPE: redraw TO RETURN", 10, 222, C_CYAN, 1, C_BG);
    Serial.println("[Display] Persian font test active. It logs shaped codepoints; verify گ چ پ ژ ی ک and type 'redraw' to return.");
}

void adjustSetting(int32_t steps) {
    if (!displayReady || steps == 0) return;
    if (Backlight::isAvailable()) {
        const int32_t next = static_cast<int32_t>(Backlight::getBrightness()) + steps * 8;
        Backlight::setBrightness(static_cast<uint8_t>(next < 0 ? 0 : (next > 255 ? 255 : next)));
        scheduleBacklightPreferenceSave();
    }
}

bool adjustDisplaySettingBySteps(int32_t steps) {
    if (steps == 0) return false;
    if (settingsItemSelection == 0 && Backlight::isAvailable()) {
        constexpr int32_t BRIGHTNESS_STEP = 5;
        const int32_t current = Backlight::getBrightness();
        const int32_t next = current + steps * BRIGHTNESS_STEP;
        const uint8_t level = static_cast<uint8_t>(
            next < 0 ? 0 : (next > 255 ? 255 : next));
        if (level != Backlight::getBrightness()) {
            Backlight::setBrightness(level);
            scheduleBacklightPreferenceSave();
        }
        return false;
    }
    if (settingsItemSelection == 1 && (steps % 2) != 0) {
        darkModeEnabled = !darkModeEnabled;
        applyColorTheme();
        coverAccentTransitionActive = false;
        leftRailSpriteDirty = true;
        if (uiPreferencesReady) uiPreferences.putBool("dark", darkModeEnabled);
        return true;
    }
    return false;
}

void moveSettingsSelection(int32_t steps) {
    if (!displayReady || sidebarOpen || steps == 0) return;
    if (activePage == Page::RgbLighting) {
        int32_t next = (static_cast<int32_t>(rgbSelectedRow) + steps) % 6;
        if (next < 0) next += 6;
        rgbSelectedRow = static_cast<int16_t>(next);
        settingsItemEditMode = false;
        drawRgbLightingPage();
        return;
    }
    if (activePage != Page::Settings) return;
    if (settingsInsideSection) {
        if (settingsItemEditMode) return;
        const uint8_t count = settingsOptionCount(static_cast<uint8_t>(settingsSectionSelection));
        if (count > 1) {
            int32_t next = (static_cast<int32_t>(settingsItemSelection) + steps) % count;
            if (next < 0) next += count;
            settingsItemSelection = static_cast<int16_t>(next);
        }
    } else {
        int32_t next = (static_cast<int32_t>(settingsSectionSelection) + steps) % 7;
        if (next < 0) next += 7;
        settingsSectionSelection = static_cast<int16_t>(next);
        settingsItemSelection = 0;
    }
    drawSettingsPage();
}

void handleSettingsGesture(int32_t steps) {
    if (!displayReady || sidebarOpen || steps == 0) return;
    if (activePage == Page::RgbLighting) {
        bool changed = false;
        switch (rgbSelectedRow) {
            case 0:
                if ((steps & 1) != 0) { rgbProfile.enabled = !rgbProfile.enabled; changed = true; }
                break;
            case 1: {
                int32_t next = (static_cast<int32_t>(rgbProfile.effect) + steps) % 6;
                if (next < 0) next += 6;
                if (rgbProfile.effect != static_cast<uint8_t>(next)) {
                    rgbProfile.effect = static_cast<uint8_t>(next); changed = true;
                }
                break;
            }
            case 2: {
                int32_t next = (static_cast<int32_t>(rgbHueDegrees) + steps * 4) % 360;
                if (next < 0) next += 360;
                if (rgbHueDegrees != static_cast<uint16_t>(next)) {
                    rgbHueDegrees = static_cast<uint16_t>(next); changed = true;
                }
                break;
            }
            case 3: {
                const int32_t next = static_cast<int32_t>(rgbProfile.brightness) + steps * 5;
                const uint8_t value = static_cast<uint8_t>(next < 0 ? 0 : (next > 100 ? 100 : next));
                if (value != rgbProfile.brightness) { rgbProfile.brightness = value; changed = true; }
                break;
            }
            case 4: {
                const int32_t next = static_cast<int32_t>(rgbProfile.speed) + steps;
                const uint8_t value = static_cast<uint8_t>(next < 1 ? 1 : (next > 10 ? 10 : next));
                if (value != rgbProfile.speed) { rgbProfile.speed = value; changed = true; }
                break;
            }
            case 5: {
                const int32_t next = static_cast<int32_t>(rgbProfile.sensitivity) + steps;
                const uint8_t value = static_cast<uint8_t>(next < 1 ? 1 : (next > 10 ? 10 : next));
                if (value != rgbProfile.sensitivity) { rgbProfile.sensitivity = value; changed = true; }
                break;
            }
            default: break;
        }
        if (changed) markRgbProfileChanged();
        settingsItemEditMode = changed;
        drawRgbLightingPage();
        return;
    }
    if (activePage != Page::Settings || !settingsInsideSection) return;

    const uint8_t section = static_cast<uint8_t>(settingsSectionSelection);
    const uint8_t count = settingsOptionCount(section);
    // Back is activated only by a short click. Holding and turning on it must
    // never navigate out of a category accidentally.
    if (settingsItemSelection < 0 || settingsItemSelection >= static_cast<int16_t>(count - 1U)) return;

    settingsItemEditMode = true;
    switch (section) {
        case 0: {
            const bool themeChanged = adjustDisplaySettingBySteps(steps);
            if (themeChanged) {
                // A theme swap changes every canvas/surface colour. Repaint the
                // complete frame once so no old-theme rectangles survive.
                render();
            } else {
                drawSettingsPage();
            }
            return;
        }
        case 1:
            animationMode = static_cast<uint8_t>((static_cast<int32_t>(animationMode) + steps % 3 + 3) % 3);
            if (uiPreferencesReady) uiPreferences.putUChar("anim", animationMode);
            break;
        case 2:
            if (settingsItemSelection == 0) {
                menuLayout = static_cast<uint8_t>((static_cast<int32_t>(menuLayout) + steps % 3 + 3) % 3);
                menuScroll = 0;
                if (uiPreferencesReady) uiPreferences.putUChar("layout", menuLayout);
            } else {
                menuContentMode = static_cast<uint8_t>((static_cast<int32_t>(menuContentMode) + steps % 3 + 3) % 3);
                if (uiPreferencesReady) uiPreferences.putUChar("mview", menuContentMode);
            }
            leftRailSpriteDirty = true;
            break;
        case 3: // Language & fonts
            if (settingsItemSelection == 0) {
                uiLanguage = static_cast<uint8_t>((static_cast<int32_t>(uiLanguage) + steps % 2 + 2) % 2);
                if (uiPreferencesReady) uiPreferences.putUChar("lang", uiLanguage);
            } else if (settingsItemSelection == 1) {
                persianFontStyle = static_cast<uint8_t>((static_cast<int32_t>(persianFontStyle) + steps % 3 + 3) % 3);
                if (uiPreferencesReady) uiPreferences.putUChar("pfont", persianFontStyle);
            } else if (settingsItemSelection == 2) {
                persianTextSize = static_cast<uint8_t>((static_cast<int32_t>(persianTextSize) + steps % 2 + 2) % 2);
                if (uiPreferencesReady) uiPreferences.putUChar("psz", persianTextSize);
            } else if (settingsItemSelection == 3) {
                englishMenuFont = static_cast<uint8_t>((static_cast<int32_t>(englishMenuFont) + steps % 3 + 3) % 3);
                if (uiPreferencesReady) uiPreferences.putUChar("efont", englishMenuFont);
            } else if (settingsItemSelection == 4) {
                englishFontFamily = static_cast<uint8_t>((static_cast<int32_t>(englishFontFamily) + steps % 2 + 2) % 2);
                if (uiPreferencesReady) uiPreferences.putUChar("efam", englishFontFamily);
            } else if (settingsItemSelection == 5) {
                menuFontSize = static_cast<uint8_t>((static_cast<int32_t>(menuFontSize) + steps % 2 + 2) % 2);
                if (uiPreferencesReady) uiPreferences.putUChar("mfont", menuFontSize);
            }
            leftRailSpriteDirty = true;
            invalidateTextCache();
            break;
        case 5: // Clock: hour, minute, Wi-Fi sync, UTC offset
            if (settingsItemSelection == 0) InternalClock::adjustHour(steps);
            else if (settingsItemSelection == 1) InternalClock::adjustMinute(steps);
            else if (settingsItemSelection == 2) {
                if ((steps & 1) != 0) InternalClock::setAutoSync(!InternalClock::autoSyncEnabled());
            } else if (settingsItemSelection == 3) InternalClock::adjustUtcOffset(steps);
            break;
        default:
            // Bluetooth and About pages only expose their Back row.
            settingsItemEditMode = false;
            return;
    }

    if (section == 3) {
        invalidateTextCache();
        render();
    } else {
        drawSettingsPage();
    }
}

void finishSettingsGesture() {
    if (!displayReady) return;
    if (activePage == Page::RgbLighting) {
        if (settingsItemEditMode) {
            settingsItemEditMode = false;
            drawRgbLightingPage();
        }
        return;
    }
    if (activePage != Page::Settings || !settingsInsideSection) return;
    if (!settingsItemEditMode) return;
    settingsItemEditMode = false;
    drawSettingsPage();
}

bool handleSettingsClick() {
    if (!displayReady || sidebarOpen) return false;
    if (activePage == Page::RgbLighting) {
        bool changed = false;
        switch (rgbSelectedRow) {
            case 0:
                rgbProfile.enabled = !rgbProfile.enabled;
                changed = true;
                break;
            case 1:
                rgbProfile.effect = static_cast<uint8_t>((rgbProfile.effect + 1U) % 6U);
                changed = true;
                break;
            case 2:
                rgbHueDegrees = static_cast<uint16_t>((rgbHueDegrees + 30U) % 360U);
                changed = true;
                break;
            default:
                // Brightness, speed and audio sensitivity are adjusted with hold+turn.
                settingsItemEditMode = !settingsItemEditMode;
                drawRgbLightingPage();
                return true;
        }
        if (changed) markRgbProfileChanged();
        settingsItemEditMode = false;
        drawRgbLightingPage();
        return true;
    }
    if (activePage != Page::Settings) return false;

    // A normal click opens the selected category from the Settings root.
    if (!settingsInsideSection) {
        settingsInsideSection = true;
        settingsItemSelection = 0;
        settingsItemEditMode = false;
        drawSettingsPage();
        return true;
    }

    const uint8_t section = static_cast<uint8_t>(settingsSectionSelection);
    const uint8_t count = settingsOptionCount(section);
    if (settingsItemSelection == static_cast<int16_t>(count - 1U)) {
        // Every category has an explicit, click-to-activate Back row.
        settingsInsideSection = false;
        settingsItemSelection = 0;
        settingsItemEditMode = false;
        drawSettingsPage();
        return true;
    }

    // Option values are changed only by hold+turn. A short click on an option
    // is intentionally consumed so it can never open the main sidebar.
    settingsItemEditMode = false;
    return true;
}

void moveMenuSelection(int32_t steps) {
    if (!displayReady || !sidebarOpen || sidebarClosing || steps == 0) return;
    const int16_t previousSelection = menuSelection;
    const int16_t previousScroll = menuScroll;
    int32_t next = static_cast<int32_t>(menuSelection) + steps;
    while (next < 0) next += MENU_COUNT;
    next %= MENU_COUNT;
    menuSelection = static_cast<int16_t>(next);

    const int16_t visibleRows = menuLayout == 2 ? LEFT_RAIL_VISIBLE_ROWS :
                                (menuLayout == 1 ? OVERLAY_VISIBLE_ROWS : MENU_COUNT);
    if (menuSelection < menuScroll) menuScroll = menuSelection;
    else if (menuSelection >= menuScroll + visibleRows) menuScroll = menuSelection - visibleRows + 1;

    lastSidebarActivityAt = millis();
    if (menuScroll != previousScroll || sidebarAnimating) {
        if (menuLayout == 2) {
            leftRailSpriteDirty = true;
            drawLeftRailFrame(leftRailOffset);
        }
        else if (!sidebarAnimating) drawSidebarOverlay();
        else drawSidebarOverlayClipped(overlayRevealWidth);
    } else {
        invalidateTextCache();
        if (menuLayout == 2) {
            leftRailSpriteDirty = true;
            drawLeftRailFrame(leftRailOffset);
        } else if (menuLayout == 1) {
            drawNavListItem(previousSelection, previousSelection - menuScroll);
            drawNavListItem(menuSelection, menuSelection - menuScroll);
            drawMenuPositionLabel();
        } else {
            drawGridMenuItem(previousSelection);
            drawGridMenuItem(menuSelection);
            drawMenuPositionLabel();
        }
    }
}

void activateMenuSelection() {
    if (!displayReady || !sidebarOpen || sidebarClosing) return;
    if (menuSelection < 0 || menuSelection >= MENU_COUNT) return;
    activePage = MENU_PAGES[menuSelection];
    settingsInsideSection = false;
    settingsItemEditMode = false;
    settingsSectionSelection = 0;
    settingsItemSelection = 0;
    rgbSelectedRow = 0;
    settingsItemEditMode = false;
    drawCurrentPageHeaderTitle();
    lastSidebarActivityAt = millis();
    beginSidebarClose();
}

bool consumeSidebarAutoClose() {
    const bool closed = sidebarAutoClosed;
    sidebarAutoClosed = false;
    return closed;
}

Page currentPage() { return activePage; }

bool consumeRgbConfiguration(RgbLightingConfig& config) {
    if (!rgbHardwareReady || !rgbProfilePending || rgbProfileInFlight) return false;
    config = currentRgbProfile();
    rgbProfilePending = false;
    rgbProfileInFlight = true;
    return true;
}

bool isRgbHardwareReady() {
    return rgbLinkConnected && rgbStatusKnown && rgbHardwareReady;
}

void setRgbHardwareStatus(bool linkConnected, bool statusKnown, bool hardwareReady,
                          uint16_t ledCount, const RgbLightingConfig& remoteConfig) {
    const bool oldLinkConnected = rgbLinkConnected;
    const bool oldStatusKnown = rgbStatusKnown;
    const bool oldHardwareReady = rgbHardwareReady;
    const uint16_t oldLedCount = rgbRemoteLedCount;
    const bool oldPending = rgbProfilePending;
    const bool oldResultKnown = rgbCommandResultKnown;
    const bool oldAccepted = rgbCommandAccepted;

    rgbLinkConnected = linkConnected;
    rgbStatusKnown = linkConnected && statusKnown;
    rgbHardwareReady = rgbStatusKnown && hardwareReady;
    rgbRemoteLedCount = rgbHardwareReady ? ledCount : 0;

    if (!rgbStatusKnown || !rgbHardwareReady) {
        if (rgbProfileInFlight) {
            rgbProfileInFlight = false;
            rgbProfilePending = true;
        }
        rgbCommandResultKnown = false;
    } else {
        const bool profileMatches = sameRgbProfile(currentRgbProfile(), remoteConfig);
        if (profileMatches) {
            const bool wasWaiting = rgbProfilePending || rgbProfileInFlight;
            rgbProfilePending = false;
            rgbProfileInFlight = false;
            if (wasWaiting) {
                // A successful status readback is also confirmation if the
                // command response itself was lost on the UART link.
                rgbCommandAccepted = true;
                rgbCommandResultKnown = true;
            }
        } else {
            rgbProfilePending = true;
            rgbProfileInFlight = false;
            rgbCommandAccepted = false;
            rgbCommandResultKnown = false;
        }
    }

    const bool changed = oldLinkConnected != rgbLinkConnected ||
        oldStatusKnown != rgbStatusKnown || oldHardwareReady != rgbHardwareReady ||
        oldLedCount != rgbRemoteLedCount || oldPending != rgbProfilePending ||
        oldResultKnown != rgbCommandResultKnown || oldAccepted != rgbCommandAccepted;
    if (changed && displayReady && activePage == Page::RgbLighting && !sidebarOpen) {
        drawRgbLightingPage();
    }
}

void setRgbCommandResult(bool accepted) {
    rgbCommandAccepted = accepted;
    rgbCommandResultKnown = true;
    rgbProfilePending = false;
    rgbProfileInFlight = false;
    if (displayReady && activePage == Page::RgbLighting && !sidebarOpen) {
        drawRgbLightingPage();
    }
}


void getHostUiSettings(HostUiSettings& settings) {
    settings.darkTheme = darkModeEnabled;
    settings.englishFontFamily = englishFontFamily;
    settings.persianFontStyle = persianFontStyle;
    settings.englishMenuFont = englishMenuFont;
    settings.menuFontSize = menuFontSize;
}

bool setHostUiSettings(const HostUiSettings& settings) {
    if (settings.englishFontFamily > 1 || settings.persianFontStyle > 2 ||
        settings.englishMenuFont > 2 || settings.menuFontSize > 1) {
        return false;
    }

    const bool themeChanged = darkModeEnabled != settings.darkTheme;
    const bool fontChanged = englishFontFamily != settings.englishFontFamily ||
        persianFontStyle != settings.persianFontStyle ||
        englishMenuFont != settings.englishMenuFont ||
        menuFontSize != settings.menuFontSize;

    darkModeEnabled = settings.darkTheme;
    englishFontFamily = settings.englishFontFamily;
    persianFontStyle = settings.persianFontStyle;
    englishMenuFont = settings.englishMenuFont;
    menuFontSize = settings.menuFontSize;

    if (uiPreferencesReady) {
        uiPreferences.putBool("dark", darkModeEnabled);
        uiPreferences.putUChar("efam", englishFontFamily);
        uiPreferences.putUChar("pfont", persianFontStyle);
        uiPreferences.putUChar("efont", englishMenuFont);
        uiPreferences.putUChar("mfont", menuFontSize);
    }

    if (themeChanged) {
        applyColorTheme();
        coverAccentTransitionActive = false;
        leftRailSpriteDirty = true;
    }
    if (fontChanged) {
        invalidateTextCache();
        leftRailSpriteDirty = true;
    }
    if ((themeChanged || fontChanged) && displayReady) render();
    return true;
}

void getHostRgbProfile(RgbLightingConfig& config, uint16_t& hueDegrees) {
    config = currentRgbProfile();
    hueDegrees = rgbHueDegrees;
}

bool setHostRgbProfile(const RgbLightingConfig& config, uint16_t hueDegrees) {
    if (config.effect > 5 || config.brightness > 100 ||
        config.speed < 1 || config.speed > 10 ||
        config.sensitivity < 1 || config.sensitivity > 10 ||
        hueDegrees > 359) {
        return false;
    }
    RgbLightingConfig next = config;
    const RgbLightingConfig current = currentRgbProfile();
    next.red = current.red;
    next.green = current.green;
    next.blue = current.blue;
    const bool changed = !sameRgbProfile(current, next) ||
                         rgbHueDegrees != hueDegrees;
    if (!changed) return true;

    rgbProfile.enabled = next.enabled;
    rgbProfile.effect = next.effect;
    rgbProfile.brightness = next.brightness;
    rgbProfile.speed = next.speed;
    rgbProfile.sensitivity = next.sensitivity;
    rgbHueDegrees = hueDegrees;
    markRgbProfileChanged();
    if (displayReady && activePage == Page::RgbLighting && !sidebarOpen) {
        drawRgbLightingPage();
    }
    return true;
}

uint16_t getRgbLedCount() { return rgbRemoteLedCount; }

void setHostBacklightBrightness(uint8_t brightness) {
    if (!Backlight::isAvailable()) return;
    Backlight::setBrightness(brightness);
    scheduleBacklightPreferenceSave();
}

uint8_t getHostBacklightBrightness() { return Backlight::getBrightness(); }

void setPhoneStatus(const PhoneStatus& status) {
    phoneStatus = status;
    if (phoneStatus.batteryPercent > 100 || phoneStatus.hour > 23 || phoneStatus.minute > 59) {
        phoneStatus.available = false;
    }
    if (phoneStatus.available && phoneStatus.receivedAtMs == 0) {
        phoneStatus.receivedAtMs = millis();
    }
    lastPhoneMinutePainted = -1;
    if (displayReady && (activePage == Page::Home || activePage == Page::NowPlaying)) {
        if (isLeftRailActive()) redrawCompactStatus();
        else if (!sidebarOpen) drawFullStatusRow(lastInfo);
    }
}

void setPhoneBatteryLevel(uint8_t steps) {
    PhoneStatus next{};
    if (steps <= 5) {
        next.available = true;
        next.batteryPercent = static_cast<uint8_t>(steps * 20U);  // 0 and 1 both show 1 (red) step
        next.receivedAtMs = millis();
    }
    // The classic node repeats this value every few seconds; only redraw on change.
    if (phoneStatus.available == next.available &&
        (!next.available || phoneStatus.batteryPercent == next.batteryPercent)) {
        if (next.available) phoneStatus.receivedAtMs = next.receivedAtMs;
        return;
    }
    setPhoneStatus(next);
}

void showVolumeOverlay(int16_t volumePercent) {
    if (!displayReady) return;
    if (playbackOverlayVisible) {
        playbackOverlayVisible = false;
        drawNowBarBars(lastInfo);
    }
    overlayVolume = volumePercent < 0 ? 0 : (volumePercent > 150 ? 150 : volumePercent);
    volumeOverlayVisible = true;
    overlayStartedAt = millis();
    renderVolumeOverlay();
}

void showPlaybackOverlay(uint8_t command) {
    if (!displayReady) return;
    if (volumeOverlayVisible) {
        volumeOverlayVisible = false;
        drawHeaderTitle();
    }
    playbackOverlayCommand = command;
    playbackOverlayVisible = command == 3 || command == 5 || command == 6;
    overlayStartedAt = millis();
    drawNowBarBars(lastInfo);
}

void setAlbumArt(const uint8_t* jpegData, uint32_t length, uint32_t generation,
                 const AudioHubState::PlaybackInfo* currentInfo) {
    if (!displayReady) return;
    // CoverArt can finish in the same main-loop pass that delivered new AVRCP
    // metadata, before the next 16 ms display tick. Sync that snapshot before a
    // backdrop-triggered full render so the previous track cannot be painted
    // over the new cover and then cached as the current text state.
    const bool snapshotMetadataChanged = currentInfo != nullptr &&
        (!haveInfo || !sameMetadata(currentInfo->metadata, lastInfo.metadata));
    if (currentInfo != nullptr) {
        lastInfo = *currentInfo;
        haveInfo = true;
    }
    if (albumArt == jpegData && albumArtLength == length && albumArtGeneration == generation) {
        if (snapshotMetadataChanged) {
            drawNowBar(lastInfo);
            if (activePage == Page::Details) renderBody();
            else if (activePage == Page::Home || activePage == Page::NowPlaying) {
                if (isLeftRailActive()) redrawCompactTrackText();
                else if (!sidebarOpen) redrawDynamicText();
            }
        }
        return;
    }
    albumArt = jpegData;
    albumArtLength = length;
    albumArtGeneration = generation;
    albumArtValid = jpegData != nullptr && length > 4;
    if (!albumArtValid && backdropGridValid && !lastInfo.a2dpConnected) {
        // Phone gone: drop the blurred backdrop. Between tracks (still connected) it
        // is kept so the page does not flicker flat -> blurred on every skip.
        backdropGridValid = false;
        backdropGeneration = UINT32_MAX;
        if (pageUsesBackdrop()) backdropRepaintPending = true;
    }
    const bool fullPageRendered = redrawArtworkOnly();
    if (snapshotMetadataChanged && !fullPageRendered) {
        drawNowBar(lastInfo);
        if (activePage == Page::Details) renderBody();
        else if (activePage == Page::Home || activePage == Page::NowPlaying) {
            if (isLeftRailActive()) redrawCompactTrackText();
            else if (!sidebarOpen) redrawDynamicText();
        }
    }
}

} // namespace DisplayEngine
