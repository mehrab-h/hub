#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "audio_state.h"

namespace DisplayEngine {

struct RgbLightingConfig {
    bool enabled = false;
    uint8_t effect = 0;
    uint8_t brightness = 35;
    uint8_t speed = 5;
    uint8_t red = 32;
    uint8_t green = 180;
    uint8_t blue = 255;
    uint8_t sensitivity = 5;
};

struct HostUiSettings {
    bool darkTheme = true;
    uint8_t englishFontFamily = 0; // 0=Original, 1=DM Sans
    uint8_t persianFontStyle = 0;  // 0=Noto Sans Arabic, 1=Vazirmatn, 2=Amiri
    uint8_t englishMenuFont = 0;   // 0=Font2, 1=Font4, 2=Font6
    uint8_t menuFontSize = 0;      // 0=Compact, 1=Standard
};

// Values supplied by a future phone companion over BLE. They remain hidden
// until a real phone update arrives; the firmware never invents battery/time.
struct PhoneStatus {
    bool available = false;
    uint8_t batteryPercent = 0;
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint32_t receivedAtMs = 0;
};

enum class Page : uint8_t {
    Home = 0,
    NowPlaying,
    Details,
    Equalizer,
    Visualizer,
    RgbLighting,
    DisplayStudio,
    InputSelector,
    PcLauncher,
    Settings
};

bool begin();
void update(const AudioHubState::PlaybackInfo& info);
void redraw(const AudioHubState::PlaybackInfo& info);
bool isReady();

void toggleSidebar();
bool isSidebarOpen();
void moveMenuSelection(int32_t steps);
void activateMenuSelection();
bool consumeSidebarAutoClose();
Page currentPage();
void toggleMenuIcons();
void adjustSetting(int32_t steps);
void moveSettingsSelection(int32_t steps);
void handleSettingsGesture(int32_t steps);
void finishSettingsGesture();
bool handleSettingsClick();
void refreshPage();
void showColorTest();
void showJpegColorTest();
void showPersianFontTest();

// RGB page profile/state bridge. The S3 owns UI preferences; the Classic node
// reports whether a real WS2812 strip is configured and applies the profile.
bool consumeRgbConfiguration(RgbLightingConfig& config);
bool isRgbHardwareReady();
void setRgbHardwareStatus(bool linkConnected, bool statusKnown, bool hardwareReady,
                          uint16_t ledCount, const RgbLightingConfig& remoteConfig);
void setRgbCommandResult(bool accepted);
void getHostUiSettings(HostUiSettings& settings);
bool setHostUiSettings(const HostUiSettings& settings);
void getHostRgbProfile(RgbLightingConfig& config, uint16_t& hueDegrees);
bool setHostRgbProfile(const RgbLightingConfig& config, uint16_t hueDegrees);
uint16_t getRgbLedCount();
void setHostBacklightBrightness(uint8_t brightness);
uint8_t getHostBacklightBrightness();
void setPhoneStatus(const PhoneStatus& status);
// Phone battery from HFP: steps 0..5, or 0xFF when unknown/disconnected.
void setPhoneBatteryLevel(uint8_t steps);

void showVolumeOverlay(int16_t volumePercent);
void showPlaybackOverlay(uint8_t command);
void setAlbumArt(const uint8_t* jpegData, uint32_t length, uint32_t generation,
                 const AudioHubState::PlaybackInfo* currentInfo = nullptr);

} // namespace DisplayEngine
