#pragma once
// The game settings: the subset of osu!droid's Config (SharedPreferences) that the Vita port uses,
// under the same keys, ranges and defaults (res/xml/settings_*.xml, Config.java). Stored as
// "key=value" lines in ux0:data/osudroid/settings.cfg; unknown keys are kept, values out of range
// are clamped (Config's clamp table), a damaged file falls back to defaults.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "odv/platform/IFileSystem.h"

namespace odv::data {

struct Settings {
    // --- General
    std::string playerName = "Guest";  // the local profile's name (online login comes later)
    std::string language = "en";       // "language": the UI language (ui/I18n), e.g. "es", "pt-BR"
    int difficultyAlgorithm = 0;       // "difficultyAlgorithm": 0 osu!droid, 1 osu!standard
    int metronomeSwitch = 1;           // "metronomeswitch": metronome 0 off, 1 with Nightcore, 2 always
    int transferMode = 0;              // "transferMode": the import controls use 0 FTP (Wi-Fi), 1 USB
    int usbDevice = 0;                 // "usbDevice": USB transfer shares 0 the memory card, 1 an SD2Vita, 2 a PSVSD

    // --- Gameplay
    bool showFirstApproachCircle = false;   // "showfirstapproachcircle"
    int backgroundBrightness = 25;          // "bgbrightness" 0..100
    bool keepBackgroundAspectRatio = false; // "keepBackgroundAspectRatio"
    bool enableVideo = false;               // "enableVideo" (background video; MP4 only on the Vita)
    int playfieldSize = 100;                // "playfieldSize" 50..100
    int playfieldHorizontalPosition = 50;   // 0..100
    int playfieldVerticalPosition = 50;     // 0..100
    bool displayPlayfieldBorder = false;    // "displayPlayfieldBorder"
    bool hideInGameUI = false;              // "hideInGameUI"
    bool showLeaderboard = true;            // "showLeaderboard": the local scores during a play (R1)
    bool displayScoreStatistics = false;    // "displayScoreStatistics"
    bool useCustomColors = false;           // "useCustomColors"
    uint32_t comboColors[4] = {0xFF00CA00, 0xFF127CFF, 0xFFF21839, 0xFFFFC000};  // combo1..4 (ARGB, res/values/integer.xml)

    // --- Graphics
    std::string skin;                  // "skinPath": the folder name under Skins/, empty = default skin
    int spinnerStyle = 1;              // "spinnerstyle": 0 classic, 1 modern
    bool useBeatmapSkins = false;      // "skin": beatmap-folder images override the skin (BeatmapSkinManager)
    bool showFps = true;               // "fps"
    bool showCursor = true;            // "showcursor" (off upstream; on for the Vita's small screen)
    int cursorSize = 50;               // "cursorSize" 25..300 (CursorSprite base size = value / 100 x 2)
    bool particles = false;            // "particles" (cursor trail)
    bool dimHitObjects = true;         // "dimHitObjects"
    bool comboBurst = false;           // "comboburst"
    bool largeImages = false;          // "images" (the countdown)
    bool animateFollowCircle = true;   // "animateFollowCircle"
    bool animateComboText = true;      // "animateComboText"
    int shakeIntensity = 100;          // "shakeIntensity" 0..100
    bool snakingInSliders = true;      // "snakingInSliders"
    bool snakingOutSliders = true;     // "snakingOutSliders"
    bool noChangeDimInBreaks = false;  // "noChangeDimInBreaks"
    bool bursts = true;                // "bursts"
    bool hitLighting = false;          // "hitlighting"

    // --- Audio
    int bgmVolume = 100;               // "bgmvolume" 0..100
    int soundVolume = 100;             // "soundvolume" 0..100
    int offset = 0;                    // "offset" -750..750 ms
    bool shiftPitchInRateChange = false;  // "shiftPitchInRateChange"
    bool beatmapSounds = true;         // "beatmapSounds"
    bool musicPreview = true;          // "musicpreview"

    // --- Library
    bool deleteOsz = true;             // "deleteosz"
    bool forceRomanized = false;       // "forceromanized"

    // --- Input
    bool removeSliderLock = false;     // "removeSliderLock"
    bool fixFrameOffset = true;        // "fixFrameOffset"

    // --- Advanced
    bool safeBeatmapBg = false;        // "safebeatmapbg"

    // Keys this build does not know, kept so a newer file survives a round trip.
    std::map<std::string, std::string> unknown;

    bool load(IFileSystem& fs, const char* path);
    bool save(IFileSystem& fs, const char* path) const;

    std::string serialize() const;
    void parse(const std::string& text);  // missing keys keep their current value
    void clampAll();
};

} // namespace odv::data
