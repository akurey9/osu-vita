// osu!vita entry point.
//
// Startup loads the default skin, sounds and UI fonts from the VPK (app0:assets), then the
// library, scores and profiles from ux0:data/osudroid/, imports anything waiting in import/
// and scans Songs/ for new sets. After that the loop below just switches between screens:
// main menu, song select, mod menu, gameplay, results, settings, profiles and the beatmap
// downloader.
//
// Building without ODV_RENDERER_VITAGL gives a bare stub (black screen, Cross beeps), which is
// handy for checking the toolchain. START+L1 quits from anywhere.

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <psp2/power.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <atomic>
#include <deque>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "audio/Mixer.h"
#include "audio/MusicClock.h"
#include "beatmaps/BeatmapParser.h"
#include "content/BeatmapImporter.h"
#include "data/BeatmapLibrary.h"
#include "data/ScoreDatabase.h"
#include "data/Profiles.h"
#include "utils/Md5.h"
#include "game/GameplayAudio.h"
#include "game/GameplayClocks.h"
#include "game/GameplayRenderer.h"
#include "game/HudLeaderboard.h"
#include "game/GameplaySession.h"
#include "game/TouchRouter.h"
#include "game/OffsetCalibration.h"
#include "gfx/DrawList.h"
#include "gfx/Image.h"
#include "odv/core/Types.h"
#include "odv/platform/IClock.h"
#include "platform/Mutex.h"
#include "platform/vita/VitaAudioOutput.h"
#include "platform/vita/VitaVideoPlayer.h"
#include "platform/vita/VitaHttpClient.h"
#include "platform/vita/VitaFileSystem.h"
#include "platform/vita/VitaFallbackScreen.h"
#include "platform/vita/VitaInput.h"
#include "skin/Skin.h"
#include "skin/SkinTextureCache.h"
#include "skin/SkinTextures.h"
#include "data/BeatmapProperties.h"
#include "data/Settings.h"
#include "difficulty/DifficultyCalculator.h"
#include "difficulty/PerformanceCalculator.h"
#include "ui/MainMenuScene.h"
#include "ui/ModMenuScene.h"
#include "ui/I18n.h"
#include "ui/SettingsScene.h"
#include "ui/BeatmapListingScene.h"
#include "net/BeatmapMirror.h"
#include "ui/PauseMenu.h"
#include "ui/ProfileScene.h"
#include "platform/vita/VitaFtpServer.h"
#include "ui/ResultsScene.h"
#include "ui/SongSelectScene.h"
#include "ui/UiResources.h"

#ifdef ODV_RENDERER_VITAGL
#include "platform/vita/VitaGLRenderer.h"
#include "platform/vita/VitaTextInput.h"
#include "platform/vita/VitaUsbTransfer.h"
#include "ui/UsbScene.h"
#else
#include <psp2/display.h>
#endif

// Main thread stack (the VitaSDK default is 256 KiB). Hit sounds and the song-select preview are decoded on
// this thread, and stb_vorbis takes its scratch buffers with alloca.
extern "C" {
unsigned int sceUserMainThreadStackSize = 1 * 1024 * 1024;
}

namespace {

// System.nanoTime equivalent for the clock stack (process time is in microseconds).
int64_t vitaNanoTime() { return static_cast<int64_t>(sceKernelGetProcessTimeWide()) * 1000; }

// Menu music off the main thread. Reading a song from the memory card and opening its decoder (for MP3
// a scan of the whole file) took long enough to freeze song select and start the song late, worst the
// first time a file was read. A worker thread with a large stack (decoders use stack scratch) does it;
// the latest request wins. It can also parse the beatmap's timing points (the main menu's beat).
class MenuMusicLoader {
public:
    struct Request {
        std::string audioPath;   // empty: keep the current music, only load timing points
        int startMs = 0;         // < 0: 40% of the length (SongMenu without a preview time)
        std::string beatmapPath; // empty: no timing points
        std::string md5;
    };

    MenuMusicLoader(odv::IFileSystem& fs, odv::audio::MusicStream& music) : fs_(fs), music_(music) {
        sema_ = sceKernelCreateSema("odv_music_sema", 0, 0, 1 << 20, nullptr);
        thread_ = sceKernelCreateThread("odv_music_loader", reinterpret_cast<SceKernelThreadEntry>(&MenuMusicLoader::entry),
                                        0x10000100 + 10, 0x80000, 0, 0x20000 /* SCE_KERNEL_CPU_MASK_USER_1 */, nullptr);
        if (thread_ >= 0) {
            MenuMusicLoader* self = this;
            sceKernelStartThread(thread_, sizeof(self), &self);
        }
    }
    ~MenuMusicLoader() {
        {
            std::lock_guard<odv::Mutex> lock(m_);
            quit_ = true;
            pending_.reset();
        }
        sceKernelSignalSema(sema_, 1);
        if (thread_ >= 0) {
            sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
            sceKernelDeleteThread(thread_);
        }
        sceKernelDeleteSema(sema_);
    }

    void request(Request r) {
        if (thread_ < 0) {  // no worker: load inline
            run(r);
            return;
        }
        {
            std::lock_guard<odv::Mutex> lock(m_);
            pending_ = std::move(r);
            ++generation_;
        }
        sceKernelSignalSema(sema_, 1);
    }

    // Drops a pending request and waits for the one in progress (before gameplay takes the music).
    void cancelAndWait() {
        {
            std::lock_guard<odv::Mutex> lock(m_);
            pending_.reset();
            ++generation_;
        }
        while (busy()) sceKernelDelayThread(1000);
    }

    bool busy() const {
        std::lock_guard<odv::Mutex> lock(m_);
        return working_ || pending_.has_value();
    }

    // Timing points of the last finished request that asked for them.
    std::optional<std::vector<odv::TimingControlPoint>> takeTimingPoints() {
        std::lock_guard<odv::Mutex> lock(m_);
        auto t = std::move(timing_);
        timing_.reset();
        return t;
    }

private:
    odv::IFileSystem& fs_;
    odv::audio::MusicStream& music_;
    SceUID sema_ = -1, thread_ = -1;
    mutable odv::Mutex m_;
    std::optional<Request> pending_;
    uint64_t generation_ = 0;
    bool working_ = false, quit_ = false;
    std::optional<std::vector<odv::TimingControlPoint>> timing_;

    static int entry(unsigned int, void* argp) {
        (*static_cast<MenuMusicLoader**>(argp))->loop();
        return 0;
    }

    void loop() {
        for (;;) {
            sceKernelWaitSema(sema_, 1, nullptr);
            Request r;
            {
                std::lock_guard<odv::Mutex> lock(m_);
                if (quit_) return;
                if (!pending_) continue;
                r = std::move(*pending_);
                pending_.reset();
                working_ = true;
            }
            try {
                run(r);  // an exception (out of memory) must not escape the thread
            } catch (...) {
                music_.stop();
            }
            std::lock_guard<odv::Mutex> lock(m_);
            working_ = false;
        }
    }

    bool superseded(uint64_t generation) {
        std::lock_guard<odv::Mutex> lock(m_);
        return generation != generation_ || quit_;
    }

    void run(const Request& r) {
        uint64_t generation;
        {
            std::lock_guard<odv::Mutex> lock(m_);
            generation = generation_;
        }
        if (!r.audioPath.empty()) {
            auto bytes = odv::readWholeFile(fs_, r.audioPath.c_str());
            if (superseded(generation)) return;
            music_.stop();
            if (bytes) {
                // SongMenu.playMusic: stop, preload, play, seek.
                music_.preLoad(std::make_shared<const std::vector<uint8_t>>(std::move(*bytes)));
                if (superseded(generation)) {
                    music_.stop();
                    return;
                }
                music_.play();
                if (r.startMs < 0) music_.jump(static_cast<int>(music_.getLength() * 0.4f));
                else if (r.startMs > 0) music_.jump(r.startMs);
            }
        }
        if (!r.beatmapPath.empty()) {
            std::vector<odv::TimingControlPoint> points;
            try {
                auto beatmap = odv::BeatmapParser(r.beatmapPath, r.md5).parse(false);
                if (beatmap) points = beatmap->controlPoints.timing.controlPoints;
            } catch (const std::exception&) {
            }
            if (superseded(generation)) return;
            std::lock_guard<odv::Mutex> lock(m_);
            timing_ = std::move(points);
        }
    }
};

#ifndef ODV_RENDERER_VITAGL
std::shared_ptr<const odv::audio::DecodedSound> makeBeep(int rate) {
    auto s = std::make_shared<odv::audio::DecodedSound>();
    s->sampleRate = rate;
    const int n = rate / 20;  // 50 ms
    s->frames.resize(static_cast<size_t>(n) * 2);
    for (int i = 0; i < n; ++i) {
        const float env = 1.f - static_cast<float>(i) / n;
        const float v = 0.4f * env * std::sin(2.f * 3.14159265f * 880.f * i / rate);
        s->frames[2 * i] = s->frames[2 * i + 1] = v;
    }
    return s;
}
#endif

// START + L1 quits from anywhere.
bool quitRequested(const odv::InputFrame& f) {
    const uint32_t both = static_cast<uint32_t>(odv::Button::Start) | static_cast<uint32_t>(odv::Button::L);
    return (f.buttonsHeld & both) == both;
}

bool pressed(const odv::InputFrame& f, odv::Button b) { return (f.buttonsPressed & static_cast<uint32_t>(b)) != 0; }

// START or L1 pressed on its own (not the start of the START + L1 quit).
bool pressedAlone(const odv::InputFrame& f, odv::Button b) {
    const odv::Button other = b == odv::Button::Start ? odv::Button::L : odv::Button::Start;
    return pressed(f, b) && !(f.buttonsHeld & static_cast<uint32_t>(other));
}

#ifdef ODV_RENDERER_VITAGL

constexpr const char* kAssetRoot = "app0:assets/";
constexpr const char* kLogPath = "ux0:data/osudroid/log.txt";
constexpr const char* kSettingsPath = "ux0:data/osudroid/settings.cfg";

// Startup log: each step with the process time, so a hang or crash on hardware shows where it stopped.
// The log file is written by a background thread: the main thread only queues lines. Appending used to
// open, write and close the file on the memory card inside the frame, which could stall a frame for tens
// of milliseconds (the gameplay FPS line every 10 s was a regular hitch).
class LogWriter {
public:
    static LogWriter& instance() {
        static LogWriter writer;
        return writer;
    }

    void push(std::string line) {
        if (thread_ < 0) {  // no thread: write here
            if (!paused_.load()) write({std::move(line)});
            return;
        }
        {
            std::lock_guard<odv::Mutex> lock(m_);
            lines_.push_back(std::move(line));
        }
        sceKernelSignalSema(sema_, 1);
    }

    // While paused (USB transfer: the computer owns the storage) lines are kept, and written on resume.
    void setPaused(bool paused) {
        paused_.store(paused);
        if (!paused && thread_ >= 0) sceKernelSignalSema(sema_, 1);
    }

    // Waits (up to a second) until everything queued is on the card: before a fatal screen or exit.
    void flush() {
        for (int i = 0; i < 200; ++i) {
            {
                std::lock_guard<odv::Mutex> lock(m_);
                if (lines_.empty() && !writing_) return;
            }
            sceKernelDelayThread(5000);
        }
    }

private:
    SceUID sema_ = -1, thread_ = -1;
    odv::Mutex m_;
    std::vector<std::string> lines_;
    bool writing_ = false;
    std::atomic<bool> paused_{false};

    LogWriter() {
        sema_ = sceKernelCreateSema("odv_log_sema", 0, 0, 1 << 20, nullptr);
        // Core 1 at the lowest priority of the game's threads: it only ever waits for the card.
        thread_ = sceKernelCreateThread("odv_log", reinterpret_cast<SceKernelThreadEntry>(&LogWriter::entry), 0x10000100 + 40, 0x4000, 0,
                                        0x20000 /* SCE_KERNEL_CPU_MASK_USER_1 */, nullptr);
        if (thread_ >= 0) {
            LogWriter* self = this;
            if (sceKernelStartThread(thread_, sizeof(self), &self) < 0) {
                sceKernelDeleteThread(thread_);
                thread_ = -1;
            }
        }
    }

    static int entry(unsigned int, void* argp) {
        LogWriter* self = *static_cast<LogWriter**>(argp);
        for (;;) {
            sceKernelWaitSema(self->sema_, 1, nullptr);
            if (self->paused_.load()) continue;
            std::vector<std::string> batch;
            {
                std::lock_guard<odv::Mutex> lock(self->m_);
                batch.swap(self->lines_);
                self->writing_ = !batch.empty();
            }
            if (batch.empty()) continue;
            write(batch);
            std::lock_guard<odv::Mutex> lock(self->m_);
            self->writing_ = false;
        }
        return 0;
    }

    static void write(const std::vector<std::string>& batch) {
        if (std::FILE* f = std::fopen(kLogPath, "a")) {
            for (const std::string& l : batch) std::fputs(l.c_str(), f);
            std::fclose(f);
        }
    }
};

void logLine(const std::string& text) {
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "[%8.3f s] ", static_cast<double>(sceKernelGetProcessTimeWide()) / 1e6);
    LogWriter::instance().push(stamp + text + "\n");
}

bool fileExists(const char* path) {
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0;
}

// vitaGL compiles its fixed-function shaders at run time with SceShaccCg, which it loads from one of these.
bool shaderCompilerPresent() {
    return fileExists("ur0:data/external/libshacccg.suprx") || fileExists("ur0:data/libshacccg.suprx");
}
constexpr const char* kPlayerName = "Guest";  // Config.getOnlineUsername's default

std::vector<odv::DirEntry> listDir(odv::IFileSystem& fs, const std::string& path) {
    std::vector<odv::DirEntry> entries;
    fs.listDir(
        path.c_str(),
        [](const odv::DirEntry& e, void* user) {
            static_cast<std::vector<odv::DirEntry>*>(user)->push_back(e);
            return true;
        },
        &entries);
    return entries;
}

bool endsWithIgnoreCase(const std::string& s, const char* suffix) {
    const size_t n = std::strlen(suffix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(s[s.size() - n + i])) != std::tolower(static_cast<unsigned char>(suffix[i])))
            return false;
    return true;
}

int64_t nowMillis() { return static_cast<int64_t>(std::time(nullptr)) * 1000; }

// Config offset (ms) saved by the calibration screen, 0 if none.
int savedOffsetMs(odv::IFileSystem& fs) {
    auto bytes = odv::readWholeFile(fs, "ux0:data/osudroid/calibration.txt");
    if (!bytes) return 0;
    const std::string text(bytes->begin(), bytes->end());
    const size_t eq = text.find('=');
    return eq == std::string::npos ? 0 : std::atoi(text.c_str() + eq + 1);
}

// One play of a beatmap: session, renderer, sounds, music and the gameplay clock stack.
struct Play {
    std::unique_ptr<odv::Beatmap> beatmap;
    odv::game::HudLeaderboard leaderboard;  // the beatmap's local scores during the play
    size_t libraryIndex = 0;
    std::unique_ptr<odv::game::GameplaySoundBank> sounds;
    std::shared_ptr<const std::vector<uint8_t>> audio;
    std::unique_ptr<odv::game::GameplaySession> session;
    std::unique_ptr<odv::game::GameplayRenderer> renderer;
    std::unique_ptr<odv::game::GameplayAudio> gameplayAudio;
    std::unique_ptr<odv::audio::MusicClock> track;
    std::unique_ptr<odv::FramedBeatmapClock> beatmapClock;
    std::unique_ptr<odv::GameplayFrameStabilityClock> clock;
    odv::game::TouchRouter router;  // fingers -> cursors 0..9
    odv::ModSet mods;
    odv::game::GameplayVisualConfig visual;  // the settings this play started with
    std::shared_ptr<odv::Replay> replay;     // set while watching a replay (kept across retries)
    std::unique_ptr<odv::VitaVideoPlayer> video;  // the beatmap's background video, when enabled and playable
    int videoStartMs = 0;
    std::string setDirectory;  // the beatmap's folder (full path), for the video file
    int beatmapOffsetMs = 0;   // BeatmapOptions.offset of the set
    // The beatmap folder's images over the skin (Config.isUseCustomSkins), kept across retries; freed by
    // the host (it needs the render backend).
    std::unique_ptr<odv::skin::SkinTextureCache> beatmapSkin;

    void teardown() {  // dependency order: clocks reference the track and each other
        video.reset();
        clock.reset();
        beatmapClock.reset();
        track.reset();
        gameplayAudio.reset();
        renderer.reset();
        session.reset();
        router.reset();
    }
};

// The gameplay presentation settings (Config getters GameScene and the game objects read).
odv::game::GameplayVisualConfig visualConfigFrom(const odv::data::Settings& s) {
    odv::game::GameplayVisualConfig v;
    v.snakingInSliders = s.snakingInSliders;
    v.snakingOutSliders = s.snakingOutSliders;
    v.burstEffects = s.bursts;
    v.hitLighting = s.hitLighting;
    v.dimHitObjects = s.dimHitObjects;
    v.animateComboText = s.animateComboText;
    v.animateFollowCircle = s.animateFollowCircle;
    v.showFirstApproachCircle = s.showFirstApproachCircle;
    v.showCursor = s.showCursor;
    v.useParticles = s.particles;
    v.showCountdown = s.largeImages;
    v.backgroundBrightness = static_cast<float>(s.backgroundBrightness) / 100.f;
    v.noChangeDimInBreaks = s.noChangeDimInBreaks;
    v.showHud = !s.hideInGameUI;
    v.cursorSize = static_cast<float>(s.cursorSize) / 100.f;
    v.keepBackgroundAspectRatio = s.keepBackgroundAspectRatio;
    v.shakeIntensity = static_cast<float>(s.shakeIntensity) / 100.f;
    v.spinnerStyle = s.spinnerStyle;
    v.comboBurst = s.comboBurst;
    v.playfieldSize = static_cast<float>(s.playfieldSize) / 100.f;
    v.playfieldHorizontalPosition = static_cast<float>(s.playfieldHorizontalPosition) / 100.f;
    v.playfieldVerticalPosition = static_cast<float>(s.playfieldVerticalPosition) / 100.f;
    v.displayPlayfieldBorder = s.displayPlayfieldBorder;
    if (s.useCustomColors)
        for (uint32_t c : s.comboColors)
            v.customComboColors.push_back(odv::gfx::Rgba8{static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8),
                                                          static_cast<uint8_t>(c), 255});
    return v;
}

// A saved score's pp with the droid algorithm (the profile totals), from its beatmap file and mods:
// nullopt when the beatmap cannot be read, 0 when the calculators cannot handle the score.
std::optional<double> scorePerformance(const odv::data::BeatmapLibrary& library, const odv::data::BeatmapInfo& info,
                                       const odv::data::ScoreInfo& score) {
    auto parse = [&]() { return odv::BeatmapParser(library.beatmapPath(info), info.md5).parse(true, odv::GameMode::Droid); };
    decltype(parse()) beatmap;
    try {
        beatmap = parse();
    } catch (const std::exception&) {
        return std::nullopt;
    }
    if (!beatmap) return std::nullopt;
    try {
        odv::StatisticV2 stat = odv::data::toStatistic(score, &beatmap->difficulty);
        const auto attributes = odv::DroidDifficultyCalculator().calculate(*beatmap, stat.mods);
        odv::DroidPerformanceCalculationParameters dp;
        dp.maxCombo = score.maxCombo;
        dp.countGreat = score.hit300;
        dp.countOk = score.hit100;
        dp.countMeh = score.hit50;
        dp.countMiss = score.misses;
        dp.totalScore = stat.getTotalScoreWithMultiplier();
        const double pp = odv::DroidPerformanceCalculator(attributes).calculate(&dp).total;
        return std::isfinite(pp) && pp >= 0 ? pp : 0.0;
    } catch (const std::exception&) {
        return 0.0;
    }
}

// ScoringScene's statistics text (Config.isDisplayScoreStatistics): star rating and pp with the chosen
// difficulty algorithm, then the hit error and unstable rate. The atlas has no "★", so "stars" is spelled out.
std::string scoreStatisticsText(Play& play, odv::StatisticV2& stat, const odv::data::BeatmapInfo& info,
                                const odv::data::BeatmapLibrary& library, const odv::data::Settings& settings) {
    std::string text;
    char line[160];
    try {
        odv::PerformanceCalculationParameters p;
        p.maxCombo = stat.getScoreMaxCombo();
        p.countGreat = stat.hit300();
        p.countOk = stat.hit100();
        p.countMeh = stat.hit50();
        p.countMiss = stat.misses();
        if (settings.difficultyAlgorithm == 1) {
            auto standard = odv::BeatmapParser(library.beatmapPath(info), info.md5).parse(true, odv::GameMode::Standard);
            if (standard) {
                const auto attributes = odv::StandardDifficultyCalculator().calculate(*standard, play.mods);
                const auto performance = odv::StandardPerformanceCalculator(attributes).calculate(&p);
                const auto maximum = odv::StandardPerformanceCalculator(attributes).calculate();
                std::snprintf(line, sizeof(line), "%.2f stars | %.2f/%.2fpp", attributes.starRating, performance.total, maximum.total);
                text = line;
            }
        } else if (play.beatmap) {
            const auto attributes = odv::DroidDifficultyCalculator().calculate(*play.beatmap, play.mods);
            odv::DroidPerformanceCalculationParameters dp;
            static_cast<odv::PerformanceCalculationParameters&>(dp) = p;
            dp.totalScore = stat.getTotalScoreWithMultiplier();
            const auto performance = odv::DroidPerformanceCalculator(attributes).calculate(&dp);
            const auto maximum = odv::DroidPerformanceCalculator(attributes).calculate();
            std::snprintf(line, sizeof(line), "%.2f stars | %.2f/%.2fdpp", attributes.starRating, performance.total, maximum.total);
            text = line;
        }
    } catch (const std::exception&) {
        // Mods the calculators do not support yet: leave the line out.
    }
    if (stat.getUnstableRate() > 0) {
        if (!text.empty()) text += "\n";
        std::snprintf(line, sizeof(line), "Error: %.2fms - %.2fms avg\nUnstable Rate: %.2f", stat.getNegativeHitError(),
                      stat.getPositiveHitError(), stat.getUnstableRate());
        text += line;
    }
    return text;
}

// osu!droid's flashlight_cursor (UiResources), for the Flashlight mod; set once the UI resources load.
odv::gfx::TextureRegion g_flashlightTexture;

void restartPlay(Play& play, odv::audio::Mixer& mixer, const odv::skin::Skin& skin, const odv::skin::SkinTextureCache& textures,
                 const odv::data::Settings& settings, const odv::gfx::TextureRegion& background) {
    const odv::game::VirtualResolution vr = odv::game::virtualResolution(960, 544);
    odv::game::GameplayConfig cfg;
    cfg.resWidth = vr.width;  // osu!droid's virtual screen; the frame is scaled by 0.75 when drawn
    cfg.resHeight = vr.height;
    cfg.recordReplay = !play.mods.has(odv::ModId::Autoplay) && !play.replay;
    cfg.fixFrameOffset = settings.fixFrameOffset;
    cfg.removeSliderLock = settings.removeSliderLock;
    const odv::ModSet mods = play.mods;

    play.teardown();
    play.leaderboard.restart();
    play.session = std::make_unique<odv::game::GameplaySession>(*play.beatmap, mods, cfg);
    play.session->statistics().playerName = settings.playerName;
    // Watching a replay (GameScene with a replay path): the session plays its cursor data back.
    if (play.replay) {
        play.session->playReplay(*play.replay);
        if (play.replay->stat) play.session->statistics().playerName = play.replay->stat->playerName;
    }
    play.visual = visualConfigFrom(settings);
    const odv::skin::SkinTextureCache& playTextures = play.beatmapSkin ? *play.beatmapSkin : textures;
    play.renderer = std::make_unique<odv::game::GameplayRenderer>(*play.session, skin, playTextures, play.visual);
    play.renderer->setFlashlightTexture(g_flashlightTexture);
    // Config.isSafeBeatmapBg: "menu-background" instead of the beatmap's.
    play.renderer->setBackground(settings.safeBeatmapBg ? textures.texture("menu-background") : background);
    play.sounds->beatmapSoundsEnabled = settings.beatmapSounds;
    play.gameplayAudio = std::make_unique<odv::game::GameplayAudio>(*play.session, skin, *play.sounds, mixer);
    play.gameplayAudio->comboBurst = settings.comboBurst;
    play.gameplayAudio->setMetronomeSwitch(settings.metronomeSwitch);

    // The background video (Config "enableVideo"): MP4 through SceAvPlayer at normal speed only (it cannot
    // change rate); AVI/MKV/WMV through ffmpeg at any speed (it follows the gameplay clock).
    const odv::BeatmapEvents& events = play.beatmap->events;
    const bool normalSpeed = std::fabs(play.session->speedMultiplier() - 1.f) < 1e-3f && !mods.has(odv::ModId::WindUp) &&
                             !mods.has(odv::ModId::WindDown);
    if (events.videoFilename && !settings.enableVideo) {
        logLine("video: off in Settings (" + *events.videoFilename + ")");
    } else if (events.videoFilename && play.setDirectory.empty()) {
        logLine("video: no beatmap folder for " + *events.videoFilename);
    }
    if (settings.enableVideo && events.videoFilename && !play.setDirectory.empty()) {
        std::string path = play.setDirectory + "/" + *events.videoFilename;
        {
            // The file the map names may differ in case, or be missing (sets downloaded without their video).
            SceIoStat st;
            if (sceIoGetstat(path.c_str(), &st) < 0) {
                auto lower = [](std::string t) {
                    for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    return t;
                };
                const std::string wanted = lower(*events.videoFilename);
                std::string sameName, onlyVideo;
                int videos = 0;
                if (const SceUID dir = sceIoDopen(play.setDirectory.c_str()); dir >= 0) {
                    SceIoDirent e;
                    while (sceIoDread(dir, &e) > 0) {
                        if (SCE_S_ISDIR(e.d_stat.st_mode)) continue;
                        const std::string name = e.d_name;
                        if (lower(name) == wanted) sameName = name;
                        if (odv::VitaVideoPlayer::supported(name)) {
                            ++videos;
                            onlyVideo = name;
                        }
                    }
                    sceIoDclose(dir);
                }
                const std::string found = !sameName.empty() ? sameName : videos == 1 ? onlyVideo : std::string();
                if (!found.empty()) {
                    odv::videoLog("video: " + *events.videoFilename + " is not there; using " + found);
                    path = play.setDirectory + "/" + found;
                } else {
                    odv::videoLog("video: " + *events.videoFilename + " is not in the beatmap folder (downloaded without video?)");
                }
            }
        }
        odv::videoLog("video: opening " + path + " (starts at " + std::to_string(events.videoStartTime) + " ms)");
        if (!odv::VitaVideoPlayer::supported(path)) {
            logLine("video: " + path + ": this format cannot play on the Vita (FLV and others have no decoder)");
        } else if (!normalSpeed && !odv::VitaVideoPlayer::followsSpeed(path)) {
            logLine("video: " + path + ": MP4 videos only play at normal speed");
        } else {
            auto video = std::make_unique<odv::VitaVideoPlayer>();
            if (video->open(path)) {
                play.video = std::move(video);
                play.videoStartMs = events.videoStartTime;
            } else {
                odv::videoLog("video: could not open it; the background image shows");
            }
        }
    }
    odv::game::GameplayRenderer* r = play.renderer.get();
    odv::game::GameplayAudio* a = play.gameplayAudio.get();
    play.session->onJudgement = [r, a](const odv::game::JudgementEvent& e) {
        r->onJudgement(e);
        a->onJudgement(e);
    };

    mixer.music().stop();
    // Config.isShiftPitchInRateChange: rate mods change the pitch with the tempo.
    if (play.audio) mixer.music().preLoad(play.audio, play.session->speedMultiplier(), settings.shiftPitchInRateChange);
    play.track = std::make_unique<odv::audio::MusicClock>(mixer.music());
    play.beatmapClock = std::make_unique<odv::FramedBeatmapClock>(true, true, play.track.get());
    play.beatmapClock->setUserGlobalOffset(static_cast<float>(settings.offset) / 1000.f);
    play.beatmapClock->setUserBeatmapOffset(static_cast<float>(play.beatmapOffsetMs) / 1000.f);  // the set's own offset
    play.clock = std::make_unique<odv::GameplayFrameStabilityClock>(*play.beatmapClock);

    // GameScene: start max(2 s, preempt) before the first object, earlier for an audio lead-in.
    const auto& objects = play.session->playableBeatmap().hitObjects.objects;
    const float first = static_cast<float>(objects.front()->startTime / 1000);
    const float preempt = static_cast<float>(objects.front()->timePreempt / 1000);
    const float skipTarget = first - std::max(2.f, preempt);
    float start = std::min(0.f, skipTarget);
    const float leadIn = static_cast<float>(play.session->playableBeatmap().general.audioLeadIn) / 1000.f;
    if (leadIn > 0) start = std::min(start, first - leadIn);
    play.clock->gameplayStartTime = skipTarget;
    play.clock->seek(start);
    play.clock->start();
}

// Front-panel fingers become cursor events in virtual coordinates (960x544 / 0.75).
void feedTouches(Play& play, const odv::InputFrame& frame, float clockSeconds, float toVirtual) {
    // Every finger change of every touch sample since the last frame (frame.touchEvents), each with the
    // process time the panel took it: the base of the frame times given to GameplaySession::frame. A tap
    // that began and ended between two frames still arrives as a down and an up. The TouchRouter turns
    // fingers into cursors (see game/TouchRouter.h) and every event reaches the session at once.
    const auto sink = [&](int slot, odv::game::CursorAction action, float x, float y, int64_t ms) {
        play.session->touch(slot, action, x, y, ms, clockSeconds);
    };
    for (int i = 0; i < frame.touchEventCount; ++i) {
        const odv::TouchEvent& t = frame.touchEvents[i];
        if (t.panel != odv::TouchPanel::Front) continue;
        // Virtual screen -> playfield (the inverse of a smaller playfield's zoom).
        const odv::Vector2 pf = odv::game::screenToPlayfield(play.visual, static_cast<float>(play.session->config().resWidth),
                                                             static_cast<float>(play.session->config().resHeight),
                                                             {t.screen.x * toVirtual, t.screen.y * toVirtual});
        const auto kind = t.kind == odv::TouchEvent::Kind::Down ? odv::game::TouchRouter::Kind::Down
                          : t.kind == odv::TouchEvent::Kind::Up ? odv::game::TouchRouter::Kind::Up
                                                                : odv::game::TouchRouter::Kind::Move;
        play.router.event(t.id, kind, pf.x, pf.y, static_cast<int64_t>(t.timestampMicros / 1000), sink);
    }
}

// The first front-panel finger as a single pointer for the UI scenes.
struct UiPointer {
    int32_t id = -1;
    enum class Event { None, Down, Move, Up } event = Event::None;
    odv::Vector2 position;

    void update(const odv::InputFrame& frame, float toVirtual) {
        event = Event::None;
        for (int i = 0; i < frame.touchCount; ++i) {
            const auto& t = frame.touches[i];
            if (t.panel != odv::TouchPanel::Front) continue;
            const odv::Vector2 p{t.screen.x * toVirtual, t.screen.y * toVirtual};
            if (id == -1 && t.down) {
                id = t.id;
                position = p;
                event = Event::Down;
                return;
            }
            if (t.id != id) continue;
            position = p;
            event = t.down ? Event::Move : Event::Up;
            if (!t.down) id = -1;
            return;
        }
    }
};

// A background thread for slow jobs the main thread must not wait on: beatmap star ratings (a whole set
// froze song select for seconds) and background image decoding. Jobs run in order; urgent ones can go to
// the front. Jobs must not touch state the main thread owns: they post results that the main thread takes.
class TaskWorker {
public:
    // `priority`: added to the default user priority (lower runs first); `cpuMask`: the cores it may use.
    explicit TaskWorker(const char* name = "odv_worker", int priority = 20, int cpuMask = 0x20000 /* SCE_KERNEL_CPU_MASK_USER_1 */) {
        sema_ = sceKernelCreateSema("odv_worker_sema", 0, 0, 1 << 20, nullptr);
        thread_ = sceKernelCreateThread(name, reinterpret_cast<SceKernelThreadEntry>(&TaskWorker::entry), 0x10000100 + priority,
                                        0x80000, 0, cpuMask, nullptr);
        if (thread_ >= 0) {
            TaskWorker* self = this;
            sceKernelStartThread(thread_, sizeof(self), &self);
        }
    }
    ~TaskWorker() {
        {
            std::lock_guard<odv::Mutex> lock(m_);
            quit_ = true;
            jobs_.clear();
        }
        sceKernelSignalSema(sema_, 1);
        if (thread_ >= 0) {
            sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
            sceKernelDeleteThread(thread_);
        }
        sceKernelDeleteSema(sema_);
    }
    void post(std::function<void()> job, bool urgent = false) {
        if (thread_ < 0) {  // no thread: run it here
            job();
            return;
        }
        {
            std::lock_guard<odv::Mutex> lock(m_);
            if (urgent) jobs_.push_front(std::move(job));
            else jobs_.push_back(std::move(job));
        }
        sceKernelSignalSema(sema_, 1);
    }
    bool idle() {
        std::lock_guard<odv::Mutex> lock(m_);
        return jobs_.empty() && !working_;
    }
    // Waits for the job in progress, if any (not the queued ones), for at most `maxMs`.
    void waitCurrent(int maxMs) {
        for (int waited = 0; waited < maxMs; waited += 2) {
            {
                std::lock_guard<odv::Mutex> lock(m_);
                if (!working_) return;
            }
            sceKernelDelayThread(2000);
        }
    }
    void waitIdle() {
        for (;;) {
            {
                std::lock_guard<odv::Mutex> lock(m_);
                if (jobs_.empty() && !working_) return;
            }
            sceKernelDelayThread(1000);
        }
    }

private:
    SceUID sema_ = -1, thread_ = -1;
    odv::Mutex m_;
    std::deque<std::function<void()>> jobs_;
    bool working_ = false, quit_ = false;

    static int entry(unsigned int, void* argp) {
        (*static_cast<TaskWorker**>(argp))->loop();
        return 0;
    }
    void loop() {
        for (;;) {
            sceKernelWaitSema(sema_, 1, nullptr);
            std::function<void()> job;
            {
                std::lock_guard<odv::Mutex> lock(m_);
                if (quit_) return;
                if (jobs_.empty()) continue;
                job = std::move(jobs_.front());
                jobs_.pop_front();
                working_ = true;
            }
            try {
                job();
            } catch (...) {
            }
            std::lock_guard<odv::Mutex> lock(m_);
            working_ = false;
        }
    }
};

// L1 and R1 in menus where both together mean "scan": L or R alone act when released, unless the other
// shoulder button joined in meanwhile (then L1 + R1 acted once, when both were down).
struct ShoulderInput {
    enum class Event { None, L, R, Both };
    bool l = false, r = false, bothUsed = false;
    Event update(const odv::InputFrame& f) {
        const bool L = (f.buttonsHeld & static_cast<uint32_t>(odv::Button::L)) != 0;
        const bool R = (f.buttonsHeld & static_cast<uint32_t>(odv::Button::R)) != 0;
        Event e = Event::None;
        // START held: L1 belongs to the START + L1 quit.
        if (f.buttonsHeld & static_cast<uint32_t>(odv::Button::Start)) bothUsed = true;
        if (L && R) {
            if (!bothUsed) e = Event::Both;
            bothUsed = true;
        } else if (!L && l && !R && !bothUsed) {
            e = Event::L;
        } else if (!R && r && !L && !bothUsed) {
            e = Event::R;
        }
        l = L;
        r = R;
        if (!L && !R) bothUsed = false;
        return e;
    }
};

// A short-lived thread running `body` (loading screens only): startThread, then joinThread.
SceUID startThread(const char* name, int cpuMask, std::function<void()>* body) {
    const SceUID t = sceKernelCreateThread(name, reinterpret_cast<SceKernelThreadEntry>(+[](unsigned int, void* argp) -> int {
        try {
            (**static_cast<std::function<void()>**>(argp))();
        } catch (...) {
        }
        return 0;
    }), 0x10000100 + 10, 0x40000, 0, cpuMask, nullptr);
    if (t < 0) return t;
    if (sceKernelStartThread(t, sizeof(body), &body) < 0) {
        sceKernelDeleteThread(t);
        return -1;
    }
    return t;
}
void joinThread(SceUID t) {
    if (t < 0) return;
    sceKernelWaitThreadEnd(t, nullptr, nullptr);
    sceKernelDeleteThread(t);
}

// Runs job(0..count-1) on this thread and two helpers on the other user cores, each taking the next
// index (skin image decodes: about three times faster than one core). Loading screens only.
void parallelFor(size_t count, const std::function<void(size_t)>& job) {
    std::atomic<size_t> next{0};
    std::function<void()> run = [&]() {
        for (;;) {
            const size_t i = next.fetch_add(1);
            if (i >= count) return;
            try {
                job(i);
            } catch (...) {
            }
        }
    };
    SceUID helpers[2] = {-1, -1};
    if (count > 1) helpers[0] = startThread("odv_decode1", 0x20000, &run);
    if (count > 2) helpers[1] = startThread("odv_decode2", 0x40000, &run);
    run();
    for (SceUID t : helpers) joinThread(t);
}

// An image's pixel size from its header (PNG IHDR, or a JPEG SOF marker within the first 64 KiB), without
// decoding it: the skin loader's memory estimate.
std::optional<std::pair<int, int>> imageHeaderSize(odv::IFileSystem& fs, const std::string& path) {
    auto in = fs.openRead(path.c_str());
    if (!in) return std::nullopt;
    // 32 bytes hold a PNG's size; only a JPEG needs more (its SOF marker follows the EXIF/JFIF blocks).
    std::vector<uint8_t> b(32);
    int64_t n = in->read(b.data(), b.size());
    if (n < 24) return std::nullopt;
    if (b[0] == 0xFF && b[1] == 0xD8) {
        b.resize(65536);
        const int64_t more = in->read(b.data() + n, b.size() - static_cast<size_t>(n));
        if (more > 0) n += more;
    }
    b.resize(static_cast<size_t>(n));
    if (b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') {
        const int w = (b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19];
        const int h = (b[20] << 24) | (b[21] << 16) | (b[22] << 8) | b[23];
        if (w > 0 && h > 0) return std::make_pair(w, h);
        return std::nullopt;
    }
    if (b[0] == 0xFF && b[1] == 0xD8) {
        size_t i = 2;
        while (i + 9 < b.size()) {
            if (b[i] != 0xFF) {
                ++i;
                continue;
            }
            const uint8_t m = b[i + 1];
            if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
                const int h = (b[i + 5] << 8) | b[i + 6], w = (b[i + 7] << 8) | b[i + 8];
                if (w > 0 && h > 0) return std::make_pair(w, h);
                return std::nullopt;
            }
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
                i += 2;
                continue;
            }
            i += 2 + ((b[i + 2] << 8) | b[i + 3]);
        }
    }
    return std::nullopt;
}

// Beatmap backgrounds. They are drawn at most screen-sized, so they are kept at the Vita's own 960x544 (a
// 1920x1080 JPEG took a large decode and ~4 MB of texture). The first decode of each is saved to
// cache/backgrounds/ as raw RGB, so the next time it is a plain ~1.5 MB read instead of a JPEG decode.
constexpr int kBackgroundWidth = 960, kBackgroundHeight = 544;
constexpr size_t kBackgroundCacheFiles = 200;  // at most ~300 MB on the memory card

std::string backgroundCacheDir() { return std::string(odv::paths::kCache) + "backgrounds/"; }

std::string backgroundCachePath(odv::IFileSystem& fs, const std::string& path) {
    auto in = fs.openRead(path.c_str());
    if (!in) return {};
    const std::string key = path + "|" + std::to_string(in->size());  // a replaced file has another size
    odv::Md5 md5;
    md5.update(key.data(), key.size());
    return backgroundCacheDir() + md5.hexDigest() + ".rgb";
}

// A decoded background, and the cache file to write for it (written after the image is handed over).
struct DecodedBackgroundFile {
    odv::gfx::Image image;
    std::string cachePath;
    std::vector<uint8_t> cacheBytes;
};

DecodedBackgroundFile decodeBackgroundFile(odv::IFileSystem& fs, const std::string& path) {
    DecodedBackgroundFile out;
    if (path.empty()) return out;
    const std::string cachePath = backgroundCachePath(fs, path);
    if (cachePath.empty()) return out;
    // "ODVB", width, height (uint16 each), then RGB rows.
    if (auto cached = odv::readWholeFile(fs, cachePath.c_str())) {
        const std::vector<uint8_t>& c = *cached;
        if (c.size() > 8 && c[0] == 'O' && c[1] == 'D' && c[2] == 'V' && c[3] == 'B') {
            const int w = c[4] | (c[5] << 8), h = c[6] | (c[7] << 8);
            if (w > 0 && h > 0 && c.size() == 8 + static_cast<size_t>(w) * h * 3) {
                out.image.width = w;
                out.image.height = h;
                out.image.rgba.resize(static_cast<size_t>(w) * h * 4);
                const uint8_t* src = c.data() + 8;
                uint8_t* dst = out.image.rgba.data();
                for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i, src += 3, dst += 4) {
                    dst[0] = src[0];
                    dst[1] = src[1];
                    dst[2] = src[2];
                    dst[3] = 255;
                }
                return out;
            }
        }
    }
    auto bytes = odv::readWholeFile(fs, path.c_str());
    if (!bytes) return out;
    try {
        odv::gfx::Image decoded = odv::gfx::decodeImage(*bytes);
        bytes.reset();
        out.image = odv::gfx::downscaleToFit(std::move(decoded), kBackgroundWidth, kBackgroundHeight);
    } catch (const std::exception&) {
        return out;
    }
    const int w = out.image.width, h = out.image.height;
    if (w <= 0 || h <= 0 || w > 65535 || h > 65535) return out;
    out.cachePath = cachePath;
    out.cacheBytes.resize(8 + static_cast<size_t>(w) * h * 3);
    uint8_t* c = out.cacheBytes.data();
    c[0] = 'O';
    c[1] = 'D';
    c[2] = 'V';
    c[3] = 'B';
    c[4] = static_cast<uint8_t>(w & 255);
    c[5] = static_cast<uint8_t>(w >> 8);
    c[6] = static_cast<uint8_t>(h & 255);
    c[7] = static_cast<uint8_t>(h >> 8);
    const uint8_t* src = out.image.rgba.data();
    uint8_t* dst = c + 8;
    for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i, src += 4, dst += 3) {
        dst[0] = src[0];
        dst[1] = src[1];
        dst[2] = src[2];
    }
    return out;
}

// Saves a background's cache file (on the image thread, after the image went to the screen).
void writeBackgroundCache(odv::IFileSystem& fs, const DecodedBackgroundFile& d) {
    if (d.cachePath.empty() || d.cacheBytes.empty()) return;
    static bool checked = false;
    const std::string dir = backgroundCacheDir();
    if (!checked) {
        checked = true;
        fs.makeDirs(dir.c_str());
        // Over the limit: the surplus goes (they are only a cache).
        std::vector<std::string> files;
        fs.listDir(
            dir.c_str(),
            [](const odv::DirEntry& e, void* user) {
                if (!e.isDir) static_cast<std::vector<std::string>*>(user)->push_back(e.name);
                return true;
            },
            &files);
        for (size_t i = kBackgroundCacheFiles; i < files.size(); ++i) fs.remove((dir + files[i]).c_str());
    }
    const std::string tmp = d.cachePath + ".tmp";
    if (odv::writeWholeFile(fs, tmp.c_str(), d.cacheBytes) == odv::Status::Ok) {
        fs.remove(d.cachePath.c_str());
        fs.rename(tmp.c_str(), d.cachePath.c_str());
    } else {
        fs.remove(tmp.c_str());
    }
}

odv::gfx::Image decodeBackground(odv::IFileSystem& fs, const std::string& path) {
    DecodedBackgroundFile d = decodeBackgroundFile(fs, path);
    writeBackgroundCache(fs, d);
    return std::move(d.image);
}

odv::gfx::TextureRegion loadTexture(odv::IFileSystem& fs, odv::IRenderBackend& backend, const std::string& path) {
    odv::gfx::TextureRegion r;
    const odv::gfx::Image image = decodeBackground(fs, path);
    if (image.width <= 0) return r;
    r.texture = backend.createTexture(image);
    r.width = image.width;
    r.height = image.height;
    return r;
}

#endif

} // namespace

int main(int, char**) {
    odv::setNanoTimeSource(vitaNanoTime);
    scePowerSetArmClockFrequency(444);
    scePowerSetGpuClockFrequency(222);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    // The main thread (input, gameplay, rendering) keeps the first core to itself: the audio thread
    // (third core), the video decoder, loaders, workers and the network (second and third cores) never
    // preempt a frame.
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), 0x10000 /* SCE_KERNEL_CPU_MASK_USER_0 */);

    odv::VitaFileSystem fs;
    fs.ensureLayout();
#ifdef ODV_RENDERER_VITAGL
    if (std::FILE* f = std::fopen(kLogPath, "w")) std::fclose(f);  // a fresh log each run
    logLine("osu!vita starting (data folder ready)");
    odv::setVideoLogger([](const std::string& text) {
        logLine(text);
        LogWriter::instance().flush();  // on the card at once: if the video brings the game down, the log says where
    });
#endif

    odv::VitaInput input;
    input.init(false);
#ifdef ODV_RENDERER_VITAGL
    logLine("input ready");
#endif

    constexpr int kRate = 48000;
    // 512 frames (~10.7 ms) per buffer. 256 left too little headroom once the locks became real and music is
    // decoded on the audio thread (crackles). The music clock subtracts the output latency (two buffers).
    constexpr int kGrain = 512;
    odv::audio::Mixer mixer(kRate);
    odv::VitaAudioOutput output;
    if (output.start(kRate, kGrain, [&mixer](int16_t* out, size_t frames) { mixer.renderS16(out, frames); }) ==
        odv::Status::Ok) {
        mixer.setOutputLatency(output.latencySeconds());
    }
#ifdef ODV_RENDERER_VITAGL
    logLine("audio output started");
#endif

    odv::InputFrame frame;

#ifdef ODV_RENDERER_VITAGL
    auto fatal = [&](const std::string& title, const std::vector<std::string>& lines) {
        for (const std::string& l : lines) logLine(title + ": " + l);
        LogWriter::instance().flush();
        odv::VitaFallbackScreen::showAndWait(input, title, lines);
        output.stop();
        sceKernelExitProcess(0);
    };
    if (!shaderCompilerPresent()) {
        fatal("The runtime shader compiler is missing",
              {"vitaGL needs libshacccg.suprx to draw anything. It is not included with homebrew: extract it from your "
               "console with ShaRKBR33D (or a similar tool), which puts it at ur0:data/external/libshacccg.suprx "
               "(ur0:data/libshacccg.suprx also works).",
               "Then start osu!vita again."});
        return 0;
    }
    logLine("shader compiler found; starting vitaGL");
    try {
    odv::VitaGLRenderer renderer;
    if (renderer.init() != odv::Status::Ok) {
        fatal("Graphics could not start", {"vglInit failed (vitaGL could not initialise the GPU or its memory pools).",
                                            "Details: ux0:data/osudroid/log.txt"});
        return 0;
    }
    logLine(renderer.downscaled() ? "vitaGL ready (framebuffer clamped to the display maximum)" : "vitaGL ready");
    logLine(renderer.memoryReport());
    // A blank first frame before loading anything: vitaGL's splash stays until the first scene starts,
    // so this separates "the GPU never draws" from "loading hangs" in the log.
    for (int i = 0; i < 2; ++i) {
        logLine("first frame " + std::to_string(i + 1) + ": clear");
        renderer.beginFrame(odv::gfx::Rgba8{0x14, 0x14, 0x1C, 255});
        logLine("first frame " + std::to_string(i + 1) + ": swap");
        renderer.endFrame();
    }
    logLine("first frames shown");
    odv::gfx::DrawList list;
    const odv::game::VirtualResolution vr = odv::game::virtualResolution(960, 544);
    const float toVirtual = 1.f / vr.scaleToScreen;

    // Drawn over every frame once set (the FPS counter).
    std::function<void(odv::gfx::SpriteBatch&)> overlay;
    auto present = [&](const auto& drawScene, odv::gfx::Rgba8 clear) {
        list.clear();
        odv::gfx::SpriteBatch batch(list);
        batch.pushTransform(odv::gfx::Affine::scaling(vr.scaleToScreen, vr.scaleToScreen));
        drawScene(batch);
        if (overlay) overlay(batch);
        renderer.beginFrame(clear);
        renderer.submit(list);
        renderer.endFrame();
    };

    // --- UI fonts first, so loading can show progress.
    odv::ui::UiResources ui;
    const bool fontsLoaded =
        ui.load([&fs](const std::string& relative) { return odv::readWholeFile(fs, (std::string(kAssetRoot) + relative).c_str()); },
                renderer, [](const std::string& step) { logLine(step); });
    logLine(fontsLoaded ? "UI fonts loaded" : "UI fonts missing");
    g_flashlightTexture = ui.texture("flashlight_cursor");
    // The splash: osu!'s grey artwork behind the loading progress (assets/splash.jpg).
    odv::gfx::TextureRegion splash = loadTexture(fs, renderer, std::string(kAssetRoot) + "splash.jpg");
    auto showLoading = [&](const std::string& step, float fraction) {
        logLine(step);
        present([&](odv::gfx::SpriteBatch& b) {
            if (splash.valid()) b.drawQuad(splash, 0, 0, 1280, 725);
            // A slim progress bar at the bottom (untextured, so it shows even if textures fail) and the step.
            const float x = 390, y = 664, w = 500, h = 6;
            const float back[12] = {x, y, x + w, y, x + w, y + h, x, y, x + w, y + h, x, y + h};
            b.drawTriangles(back, 6, odv::gfx::Rgba8{0x30, 0x30, 0x36, 220});
            const float fw = w * std::clamp(fraction, 0.f, 1.f);
            const float bar[12] = {x, y, x + fw, y, x + fw, y + h, x, y, x + fw, y + h, x, y + h};
            b.drawTriangles(bar, 6, odv::gfx::Rgba8{0xFF, 0xFF, 0xFF, 230});
            if (fontsLoaded) {
                const odv::gfx::BitmapFont& small = ui.xs();
                const std::string text = small.ellipsize(step, 1000);
                small.draw(b, text, 640 - small.measure(text).width / 2, 680, odv::gfx::Rgba8{0xB0, 0xB0, 0xB0, 255});
            }
        }, odv::gfx::Rgba8{0x14, 0x14, 0x14, 255});
    };
    showLoading("Reading the skin...", 0.05f);

    // --- Settings (ux0:data/osudroid/settings.cfg). A first run takes the offset the calibration screen
    // used to save on its own.
    odv::data::Settings settings;
    if (!settings.load(fs, kSettingsPath)) {
        settings.offset = std::clamp(savedOffsetMs(fs), -750, 750);
        settings.save(fs, kSettingsPath);
    }
    logLine("settings loaded (skin \"" + settings.skin + "\")");
    // The UI language (assets/lang/<code>.json).
    const odv::i18n::Reader langReader = [&fs](const std::string& relative) -> std::optional<std::string> {
        auto bytes = odv::readWholeFile(fs, (std::string(kAssetRoot) + relative).c_str());
        if (!bytes) return std::nullopt;
        return std::string(bytes->begin(), bytes->end());
    };
    odv::i18n::setLanguage(settings.language, langReader);
    // The language's extra characters (CJK, Thai, Arabic, Greek) from assets/fonts/<code>/.
    const auto uiReader = [&fs](const std::string& relative) { return odv::readWholeFile(fs, (std::string(kAssetRoot) + relative).c_str()); };
    if (fontsLoaded) ui.setLanguage(odv::i18n::currentLanguage(), uiReader, renderer);
    auto applyGlobalSettings = [&]() {
        mixer.setSoundVolume(static_cast<float>(settings.soundVolume) / 100.f);
        mixer.music().setConfigVolume(static_cast<float>(settings.bgmVolume) / 100.f);
        mixer.music().setVolume(static_cast<float>(settings.bgmVolume) / 100.f);
        odv::data::MetadataDisplay::forceRomanized = settings.forceRomanized;
    };
    applyGlobalSettings();
    odv::data::MetadataDisplay::canDisplay = [&ui, fontsLoaded](const std::string& s) {
        return !fontsLoaded || (ui.mainFont().covers(s) && ui.smallFont().covers(s));
    };

    // --- Skins: .osk archives in import/ become folders under Skins/ (MainActivity's skin import).
    for (const auto& e : listDir(fs, odv::paths::kImport)) {
        if (e.isDir || !endsWithIgnoreCase(e.name, ".osk")) continue;
        showLoading("Importing skin " + std::string(e.name) + "...", 0.05f);
        odv::content::importBeatmapset(fs, std::string(odv::paths::kImport) + e.name, odv::paths::kSkins, true);
    }
    auto listSkins = [&]() {
        std::vector<std::string> names;
        for (const auto& e : listDir(fs, odv::paths::kSkins))
            if (e.isDir) names.emplace_back(e.name);
        std::sort(names.begin(), names.end());
        return names;
    };

    // --- The skin: the chosen folder over the default skin from the VPK (SkinConverter + ResourceManager).
    std::vector<std::string> gfxNames, sfxNames;
    for (const auto& e : listDir(fs, std::string(kAssetRoot) + "gfx"))
        if (!e.isDir) gfxNames.emplace_back(e.name);
    for (const auto& e : listDir(fs, std::string(kAssetRoot) + "sfx"))
        if (!e.isDir) sfxNames.emplace_back(e.name);
    odv::skin::Skin skin;
    odv::skin::SkinTextureCache textures;
    odv::game::GameplaySoundBank skinSounds;
    auto readSkinAsset = [&fs](const odv::skin::AssetEntry& entry) {
        if (entry.source == odv::skin::AssetSource::SkinFile) return odv::readWholeFile(fs, entry.path.c_str());
        return odv::readWholeFile(fs, (std::string(kAssetRoot) + entry.path).c_str());
    };
    // Menu-only sounds the Vita does not use yet are left out to save memory.
    auto wantedSound = [](const std::string& name) {
        return name != "welcome" && name != "welcome_piano" && name != "seeya" && name != "applause" &&
               name != "heartbeat";
    };
    std::function<void(const std::string&)> loadSkin;
    loadSkin = [&](const std::string& name) {
        // Free the old skin first, and draw a few frames so vitaGL's garbage collector really releases its
        // pages before the new ones are made (otherwise both skins are in memory at once).
        textures.unload(renderer);
        skinSounds = odv::game::GameplaySoundBank{};
        for (int i = 0; i < 3; ++i) showLoading("Changing the skin...", 0.05f);
        logLine("skin load start: " + std::to_string(renderer.freeMemory() / (1024 * 1024)) + " MiB free for vitaGL");
        try {
        std::vector<odv::skin::SkinFile> files;
        std::optional<std::string> jsonText, iniText;
        if (!name.empty()) {
            const std::string dir = std::string(odv::paths::kSkins) + name;
            for (const auto& e : listDir(fs, dir)) {
                if (e.isDir) continue;
                odv::skin::SkinFile f;
                f.name = e.name;
                f.path = dir + "/" + e.name;
                f.size = static_cast<uint64_t>(e.size);
                if (endsWithIgnoreCase(f.name, "skin.json") && f.name.size() == 9) {
                    if (auto b = odv::readWholeFile(fs, f.path.c_str())) jsonText = std::string(b->begin(), b->end());
                } else if (endsWithIgnoreCase(f.name, "skin.ini") && f.name.size() == 8) {
                    if (auto b = odv::readWholeFile(fs, f.path.c_str())) iniText = std::string(b->begin(), b->end());
                }
                files.push_back(std::move(f));
            }
        }
        skin.load(odv::skin::resolveSkinJson(jsonText, iniText));
        odv::skin::SkinResolveOptions opt;
        opt.isDefaultSkin = files.empty();
        opt.convertedFromSkinIni = !jsonText && iniText;
        opt.isBlankImage = [&fs](const odv::skin::SkinFile& f) {
            auto b = odv::readWholeFile(fs, f.path.c_str());
            if (!b) return true;
            try {
                return odv::gfx::isBlankImage(odv::gfx::decodeImage(*b));
            } catch (const std::exception&) {
                return true;
            }
        };
        odv::skin::SkinResources res = odv::skin::resolveSkinResources(files, gfxNames, sfxNames, opt);
        // Transparent placeholders for the modern spinner's images: where the skin has no classic spinner of
        // its own either, the Modern setting still shows a spinner, with the default skin's images.
        {
            static const char* const kModern[] = {"spinner-top", "spinner-bottom", "spinner-middle", "spinner-middle2",
                                                  "spinner-glow"};
            auto blankSkinFile = [&](const std::string& texName) {
                const odv::skin::AssetEntry* e = res.texture(texName);
                if (!e) return false;
                if (e->source == odv::skin::AssetSource::Transparent) return true;
                if (e->source != odv::skin::AssetSource::SkinFile) return false;
                const auto bytes = odv::readWholeFile(fs, e->path.c_str());
                if (!bytes) return false;
                try {
                    return odv::gfx::isBlankImage(odv::gfx::decodeImage(*bytes));
                } catch (...) {
                    return false;
                }
            };
            auto ownClassic = [&](const char* texName) {
                const odv::skin::AssetEntry* e = res.texture(texName);
                return e && e->source == odv::skin::AssetSource::SkinFile && !blankSkinFile(texName);
            };
            if (blankSkinFile("spinner-top") && blankSkinFile("spinner-bottom") && !ownClassic("spinner-circle") &&
                !ownClassic("spinner-background")) {
                for (const char* texName : kModern) {
                    if (texName == std::string("spinner-top") || texName == std::string("spinner-bottom") || blankSkinFile(texName))
                        res.textures[texName] = odv::skin::AssetEntry{odv::skin::AssetSource::Default,
                                                                      std::string("gfx/") + texName + ".png"};
                }
                logLine("skin \"" + name + "\": blank modern spinner images, the default skin's are used");
            }
        }
        showLoading("Loading skin textures (" + std::to_string(res.textures.size()) + ")...", 0.1f);
        // Memory: textures at the screen's scale (0.75 of the virtual 1280 width, nothing visible is lost),
        // packed in batches of at most 24 MiB of decoded pixels.
        odv::skin::SkinTextureCache::LoadOptions textureOptions;
        textureOptions.scale = 0.75f;
        // Gameplay sprites (up to 512 px) keep their full resolution when the skin fits in the memory there is:
        // estimated from the image headers. A skin too large for it is stored at 0.75 throughout, as before
        // (a big HD skin at full resolution left too little memory for the rest, e.g. HTTPS downloads).
        {
            uint64_t fullBytes = 0;
            for (const auto& [texName, entry] : res.textures) {
                if (entry.source == odv::skin::AssetSource::Transparent) continue;
                const std::string path = entry.source == odv::skin::AssetSource::SkinFile ? entry.path
                                                                                       : std::string(kAssetRoot) + entry.path;
                const auto size = imageHeaderSize(fs, path);
                if (!size) continue;
                const int w = std::min(size->first, odv::skin::SkinTextureCache::kMaxTextureSide);
                const int h = std::min(size->second, odv::skin::SkinTextureCache::kMaxTextureSide);
                const bool small = size->first <= 512 && size->second <= 512;
                fullBytes += static_cast<uint64_t>(w) * h * 4 * (small ? 16 : 9) / 16;
            }
            const uint64_t budget = std::min<uint64_t>(static_cast<uint64_t>(renderer.freeMemory()) / 2, 72ull * 1024 * 1024);
            textureOptions.fullResolutionSide = fullBytes <= budget ? 512 : 0;
            logLine("skin \"" + name + "\": about " + std::to_string(fullBytes / (1024 * 1024)) + " MiB at full sprite resolution, budget " +
                    std::to_string(budget / (1024 * 1024)) + " MiB: " +
                    (textureOptions.fullResolutionSide ? "full resolution sprites" : "stored at 0.75"));
        }
        textureOptions.batchBytes = 24u * 1024 * 1024;
        textureOptions.parallelFor = parallelFor;
        // The sounds decode on their own thread meanwhile (they touch no textures).
        std::function<void()> soundJob = [&]() { skinSounds.loadSkinSounds(res, readSkinAsset, wantedSound); };
        const SceUID soundThread = startThread("odv_skin_sounds", 0x20000, &soundJob);
        if (soundThread < 0) soundJob();
        try {
            textures.load(res, readSkinAsset, renderer, textureOptions);
        } catch (...) {
            joinThread(soundThread);
            throw;
        }
        logLine("skin \"" + name + "\": " + std::to_string(textures.loadedCount()) + " textures, " +
                std::to_string(textures.failedCount()) + " failed, " + std::to_string(renderer.textureBytesInUse() / (1024 * 1024)) +
                " MiB on the GPU, " + std::to_string(renderer.freeMemory() / (1024 * 1024)) + " MiB free");
        showLoading("Loading sounds (" + std::to_string(res.sounds.size()) + ")...", 0.5f);
        joinThread(soundThread);
        logLine("sounds: " + std::to_string(skinSounds.skinSoundCount()) + " decoded");
        } catch (const std::exception& e) {
            // A skin that cannot be loaded (out of memory, damaged files): back to the default skin.
            logLine("skin \"" + name + "\" failed: " + e.what());
            if (!name.empty()) {
                settings.skin.clear();
                loadSkin("");
            }
        }
    };
    {
        const auto installed = listSkins();
        if (!settings.skin.empty() && std::find(installed.begin(), installed.end(), settings.skin) == installed.end())
            settings.skin.clear();  // the folder is gone: back to the default skin
    }
    loadSkin(settings.skin);
    std::string loadedSkin = settings.skin;
    // vitaGL builds a GXM shader variant (and a blend-patched fragment program) the first time each
    // texture/blend/depth combination is drawn, which stalled the first song for several frames. Draw every
    // combination gameplay uses once now, as near-invisible 2 px quads in a loading frame.
    {
        const odv::gfx::TextureRegion warm = textures.texture("hitcircle");
        present([&](odv::gfx::SpriteBatch& b) {
            const odv::gfx::Rgba8 faint{255, 255, 255, 1};
            const float tri[6] = {0, 0, 2, 0, 0, 2};
            for (const bool test : {false, true})
                for (const bool write : {false, true}) {
                    b.setDepth(odv::gfx::DepthState{test, write});
                    for (const auto blend : {odv::gfx::BlendMode::Alpha, odv::gfx::BlendMode::Premultiplied,
                                             odv::gfx::BlendMode::Additive}) {
                        b.setBlend(blend);
                        if (warm.valid()) b.drawQuad(warm, 0, 0, 2, 2, faint);
                        b.drawTriangles(tri, 3, faint);
                    }
                }
            b.setDepth(odv::gfx::DepthState{});
            b.setBlend(odv::gfx::BlendMode::Alpha);
        }, odv::gfx::Rgba8{0x14, 0x14, 0x1C, 255});
        logLine("shader variants warmed");
    }
    odv::audio::SoundEffect uiSound(mixer);
    auto playUiSound = [&](const std::string& name) {
        if (auto s = skinSounds.sound(name)) {
            uiSound.prepare(s);
            uiSound.play();
        }
    };
    auto showMessage = [&](const std::string& text) {
        present([&](odv::gfx::SpriteBatch& b) {
            const odv::gfx::BitmapFont& font = ui.mainFont();
            const auto m = font.measure(text);
            font.draw(b, font.ellipsize(text, 1240), 640 - std::min(m.width, 1240.f) / 2, 362 - m.height / 2);
        }, odv::gfx::Rgba8{0, 0, 0, 255});
    };

    // --- Library: load, import archives, scan.
    showLoading("Loading the beatmap library...", 0.8f);
    odv::data::BeatmapLibrary library;
    library.load(fs, odv::paths::kLibrary);
    // Profiles: each keeps its own scores (profile 0 has the scores.json osu!vita always used).
    odv::data::ProfileStore profiles;
    if (!profiles.load(fs)) {
        profiles.rename(0, settings.playerName);
        profiles.save(fs);
    }
    fs.makeDirs(odv::data::kProfilePictures);
    settings.playerName = profiles.active().name;
    odv::data::ScoreDatabase scores;
    scores.load(fs, odv::data::ProfileStore::scoresPath(profiles.activeId()));
    std::set<std::string> forced;
    const auto archives = odv::content::findBeatmapArchives(fs, {odv::paths::kImport, odv::paths::kSongs});
    for (size_t i = 0; i < archives.size(); ++i) {
        showMessage("Importing " + std::to_string(i + 1) + "/" + std::to_string(archives.size()) + "...");
        const odv::content::ImportResult r = odv::content::importBeatmapset(fs, archives[i], odv::paths::kSongs, settings.deleteOsz);
        if (r.ok) forced.insert(r.folder);
    }
    library.scan(fs, nowMillis(), forced, [&](const std::string& dir) { showMessage("Loading " + dir + "..."); });
    library.save(fs, odv::paths::kLibrary);
    logLine("library: " + std::to_string(library.beatmaps().size()) + " beatmaps; entering song select");

    // --- Scenes.
    enum class Screen { MainMenu, SongSelect, ModMenu, Gameplay, Results, Calibration, Settings, BeatmapListing, Profiles, Usb } screen =
        Screen::MainMenu;
    MenuMusicLoader musicLoader(fs, mixer.music());
    odv::ui::MainMenuScene mainMenu(textures, ui, "");  // no version box on the title screen
    bool exitRequested = false;
    bool menuMusicStarted = false;
    // Per-set favourite and offset (BeatmapPropertiesFragment).
    const std::string propertiesPath = std::string(odv::paths::kRoot) + "properties.json";
    odv::data::BeatmapProperties properties;
    properties.load(fs, propertiesPath);
    // Background jobs: star ratings and background decoding (see TaskWorker).
    std::atomic<bool> gameplayActive{false};
    odv::Mutex workerResultsMutex;
    std::vector<std::pair<size_t, odv::data::BeatmapInfo>> difficultyResults;  // library index, calculated copy
    std::set<size_t> difficultyPending;
    // Decoded backgrounds waiting for upload: path, pixels (empty image: skipped or failed), was a prefetch.
    struct DecodedBackground {
        std::string path;
        odv::gfx::Image image;
        bool skipped = false;
    };
    std::vector<DecodedBackground> decodedBackgrounds;
    std::atomic<int> prefetchGeneration{0};  // a selection change makes older prefetches pointless
    // The beatmap downloader's network side: an HTTPS client, results handed to the main thread.
    odv::VitaHttpClient http;
    bool httpReady = false;
    std::string httpError;
    odv::Mutex mainJobsMutex;
    std::vector<std::function<void()>> mainJobs;  // run on the main thread at the start of a frame
    auto postMain = [&](std::function<void()> job) {
        std::lock_guard<odv::Mutex> lock(mainJobsMutex);
        mainJobs.push_back(std::move(job));
    };
    std::atomic<bool> downloadCancel{false};
    // Bumped by every new search (and when the downloader closes): cover images still queued for an older
    // result list are skipped, so a new search or sort never waits behind them.
    std::atomic<int> listingGeneration{0};
    TaskWorker worker;          // declared after what its jobs write to, so it stops first
    // Backgrounds only, on core 2 (the star ratings, the music loader and the network use core 1, the main
    // thread core 0) at a higher priority than the other jobs: a background decode used to share a core,
    // time-sliced, with long star rating jobs. Only the audio thread (core 2, higher still) comes first.
    TaskWorker imageWorker{"odv_images", 5, 0x40000 /* SCE_KERNEL_CPU_MASK_USER_2 */};
    TaskWorker netWorker;       // mirror searches, cover images, previews
    TaskWorker downloadWorker;  // one beatmap download at a time (BeatmapDownloader)
    auto requestDifficulty = [&](size_t index, bool urgent) {
        if (index >= library.beatmaps().size() || difficultyPending.count(index)) return;
        if (!library.beatmaps()[index].needsDifficultyCalculation()) return;
        difficultyPending.insert(index);
        odv::data::BeatmapInfo copy = library.beatmaps()[index];
        worker.post([&, index, copy]() mutable {
            // Not while a map is played: the CPU belongs to gameplay then.
            while (gameplayActive.load()) sceKernelDelayThread(50000);
            library.calculateDifficulty(copy);  // reads only the beatmap file and the songs folder name
            std::lock_guard<odv::Mutex> lock(workerResultsMutex);
            difficultyResults.emplace_back(index, std::move(copy));
        }, urgent);
    };
    // Rebuilt when the skin changes (they keep texture regions).
    // Song select is laid out on a 1024x580 virtual screen (upstream's virtual height on a 2.2:1 phone is
    // about 580) and drawn 1.25x larger, so it is as big on the Vita's 5" screen as on a phone and keeps
    // its proportions. Touches are scaled back.
    constexpr float kSongSelectScale = 1.35f;
    constexpr int kSongSelectWidth = 948, kSongSelectHeight = 537;
    odv::ui::ProfilePanelData profilePanel;  // the active profile, for song select's panel
    auto songSelect = std::make_unique<odv::ui::SongSelectScene>(library, scores, skin, textures, ui, kSongSelectWidth,
                                                                 kSongSelectHeight);
    songSelect->setDifficultyRequest([&](size_t index) { requestDifficulty(index, true); });
    songSelect->setProperties(&properties);
    auto drawSongSelect = [&](odv::gfx::SpriteBatch& b) {
        b.pushTransform(odv::gfx::Affine::scaling(kSongSelectScale, kSongSelectScale));
        songSelect->draw(b);
        b.popTransform();
    };
    // Every rating still missing is calculated in the background meanwhile, as upstream does at import.
    for (size_t i = 0; i < library.beatmaps().size(); ++i) requestDifficulty(i, false);
    odv::ModSet enabledMods;  // ModMenu.enabledMods
    auto modMenu = std::make_unique<odv::ui::ModMenuScene>(enabledMods, textures, ui);
    std::unique_ptr<odv::ui::PauseMenu> pauseMenu;
    // The fail wind-down (GameScene.gameover): 1/60 s ticks lowering the music frequency by 300.
    bool failing = false;
    int failTicks = 0;
    float failAccumulator = 0, failFrequency = 0, initialFrequency = 0;
    std::unique_ptr<odv::ui::ResultsScene> results;
    odv::gfx::TextureRegion background;  // the selected beatmap's, shared by all scenes
    std::string backgroundPath;
    std::optional<odv::ui::SongSelectScene::MusicRequest> lastMusic;

    Play play;
    UiPointer pointer;
    uint64_t lastMicros = sceKernelGetProcessTimeWide();

    std::string playingAudioPath;  // the song the music stream plays (or is loading)
    std::string menuSongMd5;       // the main menu's song: song select opens on its beatmap
    auto playPreview = [&](const odv::ui::SongSelectScene::MusicRequest& m) {
        // SongMenu.playMusic: stop, preload, play, seek to the preview time (40% of the length without one),
        // on the loader thread so song select keeps running while the file is read. Nothing when music
        // preview is off (Config.isPlayMusicPreview).
        lastMusic = m;
        // The same song is already playing (the main menu's, carried into song select): it keeps going.
        if (m.audioPath == playingAudioPath &&
            (musicLoader.busy() || mixer.music().getStatus() == odv::audio::PlaybackStatus::Playing))
            return;
        if (!settings.musicPreview) return;
        playingAudioPath = m.audioPath;
        musicLoader.request({m.audioPath, m.previewTime >= 0 ? m.previewTime : -1, "", ""});
    };
    // The selected beatmap's background. Song select decodes it on the worker (setBackgroundAsync, picked
    // up by takeDecodedBackground); gameplay needs it at once (setBackground).
    std::string wantedBackground;
    // The last few backgrounds stay uploaded (most recent last), so going back to a beatmap is instant.
    // The cache owns the textures; `background` points at one of them.
    std::vector<std::pair<std::string, odv::gfx::TextureRegion>> backgroundCache;
    constexpr size_t kBackgroundCacheSize = 8;  // at most 8 x 960x544 RGBA, about 16 MB
    std::set<std::string> backgroundPending;   // being decoded
    auto cachedBackground = [&](const std::string& path) -> std::optional<odv::gfx::TextureRegion> {
        for (size_t i = 0; i < backgroundCache.size(); ++i) {
            if (backgroundCache[i].first != path) continue;
            auto entry = backgroundCache[i];
            backgroundCache.erase(backgroundCache.begin() + static_cast<std::ptrdiff_t>(i));
            backgroundCache.push_back(entry);
            return entry.second;
        }
        return std::nullopt;
    };
    auto cacheBackground = [&](const std::string& path, odv::gfx::TextureRegion region) {
        backgroundCache.emplace_back(path, region);
        while (backgroundCache.size() > kBackgroundCacheSize) {
            // The oldest goes, but never the one on screen.
            size_t victim = 0;
            while (victim < backgroundCache.size() && backgroundCache[victim].first == backgroundPath &&
                   backgroundCache[victim].second.texture == background.texture)
                ++victim;
            if (victim >= backgroundCache.size()) break;
            if (backgroundCache[victim].second.valid()) renderer.destroyTexture(backgroundCache[victim].second.texture);
            backgroundCache.erase(backgroundCache.begin() + static_cast<std::ptrdiff_t>(victim));
        }
    };
    auto useBackground = [&](const std::string& path, odv::gfx::TextureRegion region) {
        background = region;
        backgroundPath = path;
    };
    auto setBackground = [&](const std::string& path) {
        wantedBackground = path;
        if (path == backgroundPath && background.valid()) return;
        if (auto cached = cachedBackground(path)) {
            useBackground(path, *cached);
            return;
        }
        const odv::gfx::TextureRegion region = loadTexture(fs, renderer, path);
        cacheBackground(path, region);
        useBackground(path, region);
    };
    // Song select: decoded on its own thread (not behind star rating jobs); returns true when a cached
    // texture could be used at once.
    auto setBackgroundAsync = [&](const std::string& path) {
        wantedBackground = path;
        if (path == backgroundPath && background.valid()) return true;
        if (auto cached = cachedBackground(path)) {
            useBackground(path, *cached);
            return true;
        }
        // Older prefetches are dropped; this one goes first (even if a prefetch of it is queued: that one
        // may be dropped now).
        ++prefetchGeneration;
        backgroundPending.insert(path);
        imageWorker.post([&, path]() {
            DecodedBackgroundFile file = decodeBackgroundFile(fs, path);
            {
                std::lock_guard<odv::Mutex> lock(workerResultsMutex);
                decodedBackgrounds.push_back({path, std::move(file.image), false});
            }
            writeBackgroundCache(fs, file);
        }, true);
        return false;
    };
    // Song select: the neighbouring sets' backgrounds are decoded ahead of time (after the selected one),
    // so moving to the next or previous set shows its background at once.
    auto prefetchBackgrounds = [&](const std::vector<std::string>& paths) {
        const int generation = prefetchGeneration.load();
        for (const std::string& path : paths) {
            if (path.empty() || backgroundPending.count(path)) continue;
            bool cached = false;
            for (const auto& entry : backgroundCache) cached = cached || entry.first == path;
            if (cached) continue;
            backgroundPending.insert(path);
            imageWorker.post([&, path, generation]() {
                DecodedBackground d{path, {}, true};
                DecodedBackgroundFile file;
                if (prefetchGeneration.load() == generation) {
                    file = decodeBackgroundFile(fs, path);
                    d.image = std::move(file.image);
                    d.skipped = false;
                }
                {
                    std::lock_guard<odv::Mutex> lock(workerResultsMutex);
                    decodedBackgrounds.push_back(std::move(d));
                }
                writeBackgroundCache(fs, file);
            });
        }
    };
    // Main thread, once per frame: upload a decoded background that is still wanted; returns whether
    // the background changed.
    auto takeDecodedBackground = [&]() {
        std::vector<DecodedBackground> got;
        {
            std::lock_guard<odv::Mutex> lock(workerResultsMutex);
            got.swap(decodedBackgrounds);
        }
        // The wanted background goes up first; of the prefetched ones, one upload a frame at most (each
        // upload copies ~2 MB on this thread), the rest wait for the next frames.
        std::stable_partition(got.begin(), got.end(), [&](const DecodedBackground& d) { return d.path == wantedBackground; });
        bool changed = false;
        int prefetchUploads = 0;
        std::vector<DecodedBackground> later;
        for (DecodedBackground& d : got) {
            if (d.skipped) {
                backgroundPending.erase(d.path);
                continue;
            }
            bool cached = false;
            for (const auto& entry : backgroundCache) cached = cached || entry.first == d.path;
            if (cached) {
                backgroundPending.erase(d.path);
                continue;
            }
            const bool wanted = d.path == wantedBackground;
            if (!wanted && prefetchUploads >= 1) {
                later.push_back(std::move(d));
                continue;
            }
            if (!wanted) ++prefetchUploads;
            backgroundPending.erase(d.path);
            odv::gfx::TextureRegion region;
            if (d.image.width > 0) {
                region.texture = renderer.createTexture(d.image);
                region.width = d.image.width;
                region.height = d.image.height;
            }
            std::vector<uint8_t>().swap(d.image.rgba);
            cacheBackground(d.path, region);  // kept even if the selection moved on: it may come back
            if (!wanted) continue;
            useBackground(d.path, region);
            changed = true;
        }
        if (!later.empty()) {
            std::lock_guard<odv::Mutex> lock(workerResultsMutex);
            decodedBackgrounds.insert(decodedBackgrounds.begin(), std::make_move_iterator(later.begin()),
                                      std::make_move_iterator(later.end()));
        }
        return changed;
    };
    // Main thread, once per frame: star ratings the worker finished go into the library.
    auto takeDifficultyResults = [&]() {
        std::vector<std::pair<size_t, odv::data::BeatmapInfo>> got;
        {
            std::lock_guard<odv::Mutex> lock(workerResultsMutex);
            got.swap(difficultyResults);
        }
        if (got.empty()) return false;
        for (auto& [index, info] : got) {
            difficultyPending.erase(index);
            // The library may have been rescanned meanwhile: only the same beatmap is updated.
            if (index < library.beatmaps().size() && library.beatmaps()[index].md5 == info.md5)
                library.beatmap(index) = std::move(info);
        }
        return true;
    };
    // MainScene's music: a random beatmap's song from the start, with its timing points for the logo.
    // The main menu's playlist (LibraryManager.shuffleLibrary): one beatmap per set, shuffled once; the
    // music player's previous / next walk it, and a song that ends goes on to the next.
    std::vector<size_t> menuPlaylist;
    size_t menuPlaylistPos = 0;
    size_t menuPlaylistLibrarySize = static_cast<size_t>(-1);
    bool menuMusicStopped = false;  // the player's Stop: no song starts by itself until Play / previous / next
    bool menuSongWasPlaying = false;  // last frame's status, to tell a song's end from a skip or a stop
    auto refreshMenuPlaylist = [&]() {
        const auto& all = library.beatmaps();
        if (all.size() == menuPlaylistLibrarySize) return;
        menuPlaylistLibrarySize = all.size();
        menuPlaylist.clear();
        std::set<std::string> sets;
        for (size_t i = 0; i < all.size(); ++i)
            if (sets.insert(all[i].setDirectory).second) menuPlaylist.push_back(i);
        for (size_t i = menuPlaylist.size(); i > 1; --i) std::swap(menuPlaylist[i - 1], menuPlaylist[static_cast<size_t>(std::rand()) % i]);
        menuPlaylistPos = 0;
        // Keep the song that is playing where it is in the new order.
        for (size_t i = 0; i < menuPlaylist.size(); ++i)
            if (all[menuPlaylist[i]].md5 == menuSongMd5) menuPlaylistPos = i;
    };
    // The set of `md5` becomes the playlist's current entry (a song carried back from song select).
    auto syncMenuPlaylist = [&](const std::string& md5) {
        refreshMenuPlaylist();
        const auto& all = library.beatmaps();
        for (size_t i = 0; i < all.size(); ++i) {
            if (all[i].md5 != md5) continue;
            for (size_t j = 0; j < menuPlaylist.size(); ++j)
                if (all[menuPlaylist[j]].setDirectory == all[i].setDirectory) menuPlaylistPos = j;
            return;
        }
    };
    // beatmapInfo.getArtistText() + " - " + getTitleText(), looked up once per song.
    std::string nowPlayingMd5, nowPlayingCache;
    auto nowPlayingText = [&](const std::string& md5) -> const std::string& {
        if (md5 == nowPlayingMd5) return nowPlayingCache;
        nowPlayingMd5 = md5;
        nowPlayingCache.clear();
        for (const odv::data::BeatmapInfo& b : library.beatmaps()) {
            if (b.md5 != md5) continue;
            nowPlayingCache = b.artistText() + " - " + b.titleText();
            break;
        }
        return nowPlayingCache;
    };
    // Plays the playlist's current song from the start (MainScene.loadBeatmapInfo + loadTimingPoints(true)).
    auto playMenuSong = [&]() {
        menuMusicStarted = true;
        menuMusicStopped = false;
        refreshMenuPlaylist();
        if (menuPlaylist.empty()) return;
        menuPlaylistPos %= menuPlaylist.size();
        const odv::data::BeatmapInfo& info = library.beatmaps()[menuPlaylist[menuPlaylistPos]];
        playingAudioPath = library.setPath(info.setDirectory) + "/" + info.audioFilename;
        menuSongMd5 = info.md5;
        musicLoader.request({playingAudioPath, 0, library.beatmapPath(info), info.md5});
    };
    // MainScene.musicControl.
    auto musicControl = [&](odv::ui::MainMenuScene::MusicAction action) {
        using MA = odv::ui::MainMenuScene::MusicAction;
        const odv::audio::PlaybackStatus status = mixer.music().getStatus();
        const bool active = status == odv::audio::PlaybackStatus::Playing || status == odv::audio::PlaybackStatus::Paused;
        switch (action) {
            case MA::Prev:
            case MA::Next:
                refreshMenuPlaylist();
                if (menuPlaylist.empty()) break;
                musicLoader.cancelAndWait();
                if (active) mixer.music().stop();
                menuSongWasPlaying = false;  // stopped for the skip, not ended
                menuPlaylistPos = action == MA::Next ? (menuPlaylistPos + 1) % menuPlaylist.size()
                                                     : (menuPlaylistPos + menuPlaylist.size() - 1) % menuPlaylist.size();
                playMenuSong();
                break;
            case MA::Play:
                if (status == odv::audio::PlaybackStatus::Paused) {
                    mixer.music().resume();
                    menuMusicStopped = false;
                } else if (status == odv::audio::PlaybackStatus::Stopped && !musicLoader.busy()) {
                    playMenuSong();  // a stopped song starts again from the beginning
                }
                break;
            case MA::Pause:
                if (status == odv::audio::PlaybackStatus::Playing) mixer.music().pause();
                break;
            case MA::Stop:
                musicLoader.cancelAndWait();
                if (active) mixer.music().stop();
                menuMusicStopped = true;
                menuSongWasPlaying = false;
                break;
        }
    };
    auto freeBeatmapSkin = [&]() {
        if (!play.beatmapSkin) return;
        play.teardown();  // the renderer points at it
        play.beatmapSkin->unload(renderer);
        play.beatmapSkin.reset();
    };
    // A play of library beatmap `index`: with the mod menu's mods, or watching `replay` (with its mods).
    Screen profilesReturn = Screen::MainMenu;  // where the profile screen goes back to
    int64_t watchedScoreId = -1;  // the saved score whose replay is about to play (left off the leaderboard)
    auto startGame = [&](size_t index, std::shared_ptr<odv::Replay> replay = nullptr,
                         std::optional<odv::ModSet> replayMods = std::nullopt) {
        musicLoader.cancelAndWait();  // gameplay takes the music stream
        const odv::data::BeatmapInfo& info = library.beatmaps()[index];
        showMessage("Loading " + info.fullBeatmapName() + "...");
        // Background jobs stop for the play: queued ones wait for it to end, and one already running (a
        // star rating, a pp calculation, a background decode) finishes now, during loading, instead of
        // competing with the first seconds of the map (for the CPU and the C heap's lock).
        gameplayActive.store(true);
        worker.waitCurrent(3000);
        imageWorker.waitCurrent(1000);
        // The background must be there when the play starts: take a finished decode, else load it now.
        takeDecodedBackground();
        {
            const std::string bg = info.backgroundFilename ? library.setPath(info.setDirectory) + "/" + *info.backgroundFilename
                                                           : std::string();
            if (bg != backgroundPath || (!bg.empty() && !background.valid())) setBackground(bg);
        }
        try {
            play.teardown();
            play.beatmap = odv::BeatmapParser(library.beatmapPath(info), info.md5).parse(true, odv::GameMode::Droid);
        } catch (const std::exception&) {
            play.beatmap.reset();
        }
        if (!play.beatmap || play.beatmap->hitObjects.empty()) return;
        play.libraryIndex = index;
        play.setDirectory = library.setPath(info.setDirectory);
        play.beatmapOffsetMs = properties.get(info.setDirectory).offset;
        // Beatmap skins (BeatmapSkinManager): the folder's images that name a skin texture override it.
        freeBeatmapSkin();
        if (settings.useBeatmapSkins) {
            std::vector<odv::skin::SkinFile> files;
            for (const auto& e : listDir(fs, play.setDirectory)) {
                if (e.isDir) continue;
                const std::string name = e.name;
                if (!endsWithIgnoreCase(name, ".png") && !endsWithIgnoreCase(name, ".jpg") && !endsWithIgnoreCase(name, ".jpeg"))
                    continue;
                odv::skin::SkinFile f;
                f.name = name;
                f.path = play.setDirectory + "/" + name;
                f.size = static_cast<uint64_t>(e.size);
                files.push_back(std::move(f));
            }
            if (!files.empty()) {
                odv::skin::SkinResolveOptions opt;
                const odv::skin::SkinResources all = odv::skin::resolveSkinResources(files, {}, {}, opt);
                odv::skin::SkinResources own;
                for (const auto& [name, entry] : all.textures)
                    if (entry.source == odv::skin::AssetSource::SkinFile && textures.has(name)) own.textures.emplace(name, entry);
                if (!own.textures.empty()) {
                    auto overlay = std::make_unique<odv::skin::SkinTextureCache>();
                    odv::skin::SkinTextureCache::LoadOptions o;
                    o.scale = 0.75f;
                    o.batchBytes = 16u * 1024 * 1024;
                    try {
                        overlay->load(own, readSkinAsset, renderer, o);
                        overlay->setFallback(&textures);
                        play.beatmapSkin = std::move(overlay);
                    } catch (const std::exception&) {
                        overlay->unload(renderer);
                    }
                }
            }
        }
        play.replay = std::move(replay);
        play.mods = play.replay && replayMods ? *replayMods : enabledMods;
        // Skin sounds plus this beatmap folder's samples (BeatmapSkinManager).
        play.sounds = std::make_unique<odv::game::GameplaySoundBank>(skinSounds);
        const std::string set = library.setPath(info.setDirectory);
        for (const auto& e : listDir(fs, set)) {
            // Memory: hit-sound samples are small. Skip anything over 2 MB (the song itself, storyboard
            // tracks) and names the bank would not keep, before reading them.
            if (e.isDir || e.size < 1024 || e.size > 2 * 1024 * 1024) continue;
            const std::string name = e.name;
            if (name == info.audioFilename || !play.sounds->acceptsBeatmapSoundName(name)) continue;
            if (auto bytes = odv::readWholeFile(fs, (set + "/" + name).c_str()))
                play.sounds->addBeatmapSound(name, std::make_shared<const std::vector<uint8_t>>(std::move(*bytes)));
        }
        play.audio.reset();
        if (auto bytes = odv::readWholeFile(fs, (set + "/" + info.audioFilename).c_str()))
            play.audio = std::make_shared<const std::vector<uint8_t>>(std::move(*bytes));
        // The in-game leaderboard: this beatmap's local scores, without the score being watched.
        {
            std::vector<odv::game::HudLeaderboard::Entry> board;
            for (const auto& s : scores.leaderboard(info.md5, play.beatmap->difficulty)) {
                if (play.replay && s.id == watchedScoreId) continue;
                board.push_back({s.playerName, s.effectiveScore(play.beatmap->difficulty), s.maxCombo, 0});
            }
            std::string name = settings.playerName;
            if (play.replay && play.replay->stat) name = play.replay->stat->playerName;
            play.leaderboard.setBoard(std::move(board), name);
            watchedScoreId = -1;
        }
        restartPlay(play, mixer, skin, textures, settings, background);
        screen = Screen::Gameplay;
    };
    // A saved score from the scoreboard on the results screen (ScoringScene with a replay path).
    std::optional<odv::data::ScoreInfo> viewedScore;
    auto libraryIndexOf = [&](const std::string& md5) -> std::optional<size_t> {
        for (size_t i = 0; i < library.beatmaps().size(); ++i)
            if (library.beatmaps()[i].md5 == md5) return i;
        return std::nullopt;
    };
    auto replayPathOf = [](const odv::data::ScoreInfo& s) { return std::string(odv::paths::kReplays) + s.replayFilename; };
    auto openScore = [&](const odv::data::ScoreInfo& score) {
        const auto index = libraryIndexOf(score.beatmapMD5);
        if (!index) return;
        const odv::data::BeatmapInfo& info = library.beatmaps()[*index];
        odv::BeatmapDifficulty difficulty;
        difficulty.gameplayCS = difficulty.difficultyCS = info.circleSize;
        difficulty.setAR(info.approachRate);
        difficulty.od = info.overallDifficulty;
        difficulty.hp = info.hpDrainRate;
        const odv::StatisticV2 stat = odv::data::toStatistic(score, &difficulty);
        results = std::make_unique<odv::ui::ResultsScene>(stat, info, false, skin, textures, ui);
        results->setBackground(background);
        results->setReplayAvailable(!score.replayFilename.empty() && fs.openRead(replayPathOf(score).c_str()) != nullptr);
        viewedScore = score;
        screen = Screen::Results;
    };
    // Plays back the viewed score's replay (or the replay just watched again).
    auto watchReplay = [&]() {
        if (viewedScore) {
            const auto index = libraryIndexOf(viewedScore->beatmapMD5);
            auto bytes = odv::readWholeFile(fs, replayPathOf(*viewedScore).c_str());
            if (!index || !bytes) {
                showMessage("The replay file is missing.");
                return;
            }
            auto replay = std::make_shared<odv::Replay>();
            try {
                replay->load(*bytes, viewedScore->replayFilename, true);
            } catch (const std::exception& e) {
                logLine(std::string("replay: ") + e.what());
                showMessage("The replay file is damaged.");
                return;
            }
            odv::ModSet mods = replay->stat ? replay->stat->mods : odv::data::toStatistic(*viewedScore).mods;
            results.reset();
            watchedScoreId = viewedScore->id;
            startGame(*index, replay, mods);
        } else if (play.replay) {
            const size_t index = play.libraryIndex;
            auto replay = play.replay;
            const odv::ModSet mods = play.mods;
            results.reset();
            startGame(index, replay, mods);
        }
    };
    auto backToSongSelect = [&]() {
        viewedScore.reset();
        pauseMenu.reset();
        if (failing || failTicks > 0) mixer.music().setFrequencyForcefully(initialFrequency);  // undo the wind-down
        failing = false;
        failTicks = 0;
        play.teardown();
        freeBeatmapSkin();
        results.reset();
        songSelect->reload();  // refreshes best marks
        songSelect->setBackground(background);
        // The preview starts again unless it is still playing (back from a score opened in song select).
        if (lastMusic && mixer.music().getStatus() != odv::audio::PlaybackStatus::Playing) playPreview(*lastMusic);
        screen = Screen::SongSelect;
    };

    // Calibration (from song select with SELECT).
    std::unique_ptr<odv::game::OffsetCalibration> calibration;
    std::unique_ptr<odv::audio::MusicClock> calibrationTrack;
    std::unique_ptr<odv::FramedBeatmapClock> calibrationClock;
    bool calibrationSaved = false;
    bool calibrationFromSettings = false;
    auto startCalibration = [&](bool fromSettings) {
        musicLoader.cancelAndWait();
        mixer.music().stop();
        calibration = std::make_unique<odv::game::OffsetCalibration>(120.f, 1.0, 16);
        mixer.music().preLoad(odv::game::makeMetronomeWav(120.f, 1.0, 60.0, kRate));
        calibrationTrack = std::make_unique<odv::audio::MusicClock>(mixer.music());
        calibrationClock = std::make_unique<odv::FramedBeatmapClock>(false, true, calibrationTrack.get());
        calibrationClock->start();
        calibrationSaved = false;
        calibrationFromSettings = fromSettings;
        screen = Screen::Calibration;
    };

    // Settings (MainMenu's Options).
    std::unique_ptr<odv::ui::SettingsScene> settingsScene;
    Screen settingsReturn = Screen::MainMenu;  // where Settings goes back to
    auto drawSettings = [&]() {
        present([&](odv::gfx::SpriteBatch& b) {
            if (settingsScene) settingsScene->draw(b);
        }, odv::gfx::Rgba8{0x16, 0x16, 0x20, 255});
    };
    // Called when the settings close: save them and apply what changed.
    auto applySettingsChanges = [&]() {
        settings.clampAll();
        settings.save(fs, kSettingsPath);
        applyGlobalSettings();
        if (settings.skin != loadedSkin) {
            loadSkin(settings.skin);
            loadedSkin = settings.skin;
            // The scenes keep texture regions of the old skin: rebuild them.
            songSelect = std::make_unique<odv::ui::SongSelectScene>(library, scores, skin, textures, ui, kSongSelectWidth,
                                                                    kSongSelectHeight);
            songSelect->setProfile(profilePanel);
            songSelect->setDifficultyRequest([&](size_t index) { requestDifficulty(index, true); });
    songSelect->setProperties(&properties);
            songSelect->setBackground(background);
            modMenu = std::make_unique<odv::ui::ModMenuScene>(enabledMods, textures, ui);
        }
        songSelect->setStarRatingAlgorithm(settings.difficultyAlgorithm == 1);
        songSelect->reload();  // romanized titles, star ratings
    };
    auto rescanLibrary = [&]() {
        // "Clear beatmap cache": every set folder is read again.
        std::set<std::string> all;
        for (const auto& e : listDir(fs, odv::paths::kSongs))
            if (e.isDir) all.insert(e.name);
        worker.waitIdle();  // no rating job may hold an index across the rescan
        takeDifficultyResults();
        difficultyPending.clear();
        library.scan(fs, nowMillis(), all, [&](const std::string& dir) { showMessage("Loading " + dir + "..."); });
        library.save(fs, odv::paths::kLibrary);
        songSelect->reload();
        for (size_t i = 0; i < library.beatmaps().size(); ++i) requestDifficulty(i, false);
    };
    songSelect->setStarRatingAlgorithm(settings.difficultyAlgorithm == 1);

    // --- The beatmap downloader (BeatmapListing).
    std::unique_ptr<odv::ui::BeatmapListingScene> listing;
    auto ensureHttp = [&]() {
        if (!httpReady) httpReady = http.init(std::string(kAssetRoot) + "cacert.pem", httpError);
        return httpReady;
    };
    auto closeListing = [&]() {
        if (!listing) return;
        ++listingGeneration;
        downloadCancel.store(true);
        for (const auto& [id, region] : listing->thumbnails())
            if (region.valid()) renderer.destroyTexture(region.texture);
        listing.reset();
        mixer.music().stop();      // a preview
        menuMusicStarted = false;  // the main menu picks a song again
    };
    auto handleListingRequests = [&]() {
        if (!listing) return;
        if (auto r = listing->takeSearchRequest()) {
            if (!ensureHttp()) {
                listing->setSearchError(r->generation, httpError);
            } else {
                const auto req = *r;
                if (!req.append) ++listingGeneration;
                // First in the queue: a search or a new sort is answered before any cover image.
                netWorker.post([&, req]() {
                    std::string error;
                    std::vector<odv::net::BeatmapSetModel> sets;
                    // Mirrors often fail the first request after a while (a 500 or 502 from a server waking up,
                    // or a dropped connection): each one is tried up to three times, with a short wait between,
                    // before the other mirror is asked. Client errors (4xx other than 429) are not retried.
                    auto attempt = [&](odv::net::Mirror mirror) {
                        for (int tryIndex = 0; tryIndex < 3; ++tryIndex) {
                            if (tryIndex > 0) sceKernelDelayThread(tryIndex == 1 ? 400000 : 1200000);
                            std::string body;
                            const odv::HttpResult res = http.getText(odv::net::searchUrl(mirror, req.query), body, 4u * 1024 * 1024);
                            if (res.ok()) {
                                try {
                                    sets = odv::net::parseSearchResponse(mirror, body);
                                    error.clear();
                                    return true;
                                } catch (const std::exception&) {
                                    error = "The mirror's answer could not be read";
                                }
                            } else {
                                error = res.error.empty() ? "The mirror did not answer" : res.error;
                                logLine(std::string("beatmap listing: ") + odv::net::mirrorName(mirror) + ": " + error);
                                const bool retryable = res.status == 0 || res.status == 429 || res.status >= 500;
                                if (!retryable) return false;
                            }
                        }
                        return false;
                    };
                    odv::net::Mirror used = req.mirror;
                    bool ok = attempt(req.mirror);
                    if (!ok) {
                        const odv::net::Mirror other = req.mirror == odv::net::Mirror::OsuDirect ? odv::net::Mirror::Catboy
                                                                                               : odv::net::Mirror::OsuDirect;
                        const std::string firstError = error;
                        if (attempt(other)) {
                            used = other;
                            ok = true;
                            logLine(std::string("beatmap listing: using ") + odv::net::mirrorName(other) + " instead");
                        } else {
                            error = firstError;
                        }
                    }
                    if (!ok) logLine("beatmap listing: " + error);
                    postMain([&, req, sets, error, used]() {
                        if (!listing) return;
                        if (error.empty()) {
                            if (used != req.mirror) listing->setMirror(used);
                            listing->setResults(req.generation, sets, req.append);
                        } else {
                            listing->setSearchError(req.generation, error);
                        }
                    });
                }, true);
            }
        }
        for (const auto& [id, url] : listing->takeThumbnailRequests()) {
            if (!httpReady) break;
            const int64_t setId = id;
            const std::string imageUrl = url;
            const int generation = listingGeneration.load();
            netWorker.post([&, setId, imageUrl, generation]() {
                if (generation != listingGeneration.load()) return;  // an older result list
                std::string body;
                if (!http.getText(imageUrl, body, 2u * 1024 * 1024).ok()) return;
                odv::gfx::Image image;
                try {
                    image = odv::gfx::downscaleToFit(odv::gfx::decodeImage(std::vector<uint8_t>(body.begin(), body.end())), 400, 140);
                } catch (const std::exception&) {
                    return;
                }
                auto shared = std::make_shared<odv::gfx::Image>(std::move(image));
                postMain([&, setId, shared]() {
                    if (!listing || shared->width <= 0) return;  // the listing closed: nothing to show it in
                    odv::gfx::TextureRegion region;
                    region.texture = renderer.createTexture(*shared);
                    region.width = shared->width;
                    region.height = shared->height;
                    listing->setThumbnail(setId, region);
                });
            });
        }
        if (auto p = listing->takePreviewRequest()) {
            if (p->beatmapId == 0 || !httpReady) {
                mixer.music().stop();
                listing->setPreviewPlaying(0);
            } else {
                const auto req = *p;
                netWorker.post([&, req]() {
                    std::string body;
                    if (!http.getText(req.url, body, 8u * 1024 * 1024).ok() || body.empty()) return;
                    auto bytes = std::make_shared<const std::vector<uint8_t>>(body.begin(), body.end());
                    postMain([&, req, bytes]() {
                        if (!listing) return;
                        musicLoader.cancelAndWait();
                        mixer.music().stop();
                        if (mixer.music().preLoad(bytes)) {
                            mixer.music().play();
                            listing->setPreviewPlaying(req.beatmapId);
                        }
                    });
                }, true);
            }
        }
        if (listing->takeCancelDownloadRequest()) downloadCancel.store(true);
        if (auto d = listing->takeDownloadRequest()) {
            if (!ensureHttp()) {
                listing->setDownloadState(odv::ui::BeatmapListingScene::DownloadPhase::Failed, 0, httpError);
            } else {
                downloadCancel.store(false);
                const auto req = *d;
                const bool deleteOsz = settings.deleteOsz;
                downloadWorker.post([&, req, deleteOsz]() {
                    using Phase = odv::ui::BeatmapListingScene::DownloadPhase;
                    auto report = [&](Phase phase, float progress, std::string text) {
                        postMain([&, phase, progress, text]() {
                            if (listing) listing->setDownloadState(phase, progress, text);
                        });
                    };
                    const std::string path = std::string(odv::paths::kImport) + req.filename;
                    const std::string part = path + ".part";
                    // A server error or a dropped connection (common on a mirror's first request) is retried twice,
                    // with a short wait, starting the file over.
                    odv::HttpResult res;
                    bool writeFailed = false;
                    for (int tryIndex = 0; tryIndex < 3; ++tryIndex) {
                        if (tryIndex > 0) {
                            report(Phase::Downloading, 0, "Retrying " + req.filename + "...");
                            sceKernelDelayThread(tryIndex == 1 ? 500000 : 1500000);
                        }
                        auto out = fs.openWrite(part.c_str(), true);
                        if (!out) {
                            report(Phase::Failed, 0, "Cannot write to " + std::string(odv::paths::kImport) + ".");
                            return;
                        }
                        uint64_t lastReport = 0;
                        writeFailed = false;
                        res = http.get(
                            req.url,
                            [&](const uint8_t* data, size_t size) {
                                if (out->write(data, size) != static_cast<int64_t>(size)) {
                                    writeFailed = true;
                                    return false;
                                }
                                return true;
                            },
                            [&](uint64_t got, std::optional<uint64_t> total) {
                                const uint64_t now = sceKernelGetProcessTimeWide();
                                if (now - lastReport < 200000) return;  // a few updates a second
                                lastReport = now;
                                const std::string totalText = total ? " / " + std::to_string(*total / 1048576) + " MB" : std::string();
                                char text[320];
                                std::snprintf(text, sizeof(text), "Downloading %s  %.1f MB%s", req.filename.c_str(), got / 1048576.0,
                                              totalText.c_str());
                                report(Phase::Downloading, total && *total > 0 ? static_cast<float>(got) / static_cast<float>(*total) : 0.f,
                                       text);
                            },
                            &downloadCancel);
                        out->flush();
                        out.reset();
                        const bool retryable = !res.ok() && !res.cancelled && !writeFailed &&
                                               (res.status == 0 || res.status == 429 || res.status >= 500);
                        if (!retryable) break;
                        logLine("download " + req.url + ": " + res.error + ", retrying");
                    }
                    if (!res.ok()) {
                        fs.remove(part.c_str());
                        logLine("download " + req.url + ": " + (writeFailed ? std::string("write failed") : res.error));
                        report(Phase::Failed, 0,
                               res.cancelled ? std::string("Download cancelled.")
                                             : writeFailed ? std::string("The memory card is full.") : "Download failed: " + res.error + ".");
                        return;
                    }
                    fs.remove(path.c_str());
                    fs.rename(part.c_str(), path.c_str());
                    // BeatmapDownloader.onDownloadEnd: extract (here, on this thread), then the library picks it up.
                    report(Phase::Importing, 1, "Importing " + req.filename + "...");
                    const odv::content::ImportResult imported = odv::content::importBeatmapset(fs, path, odv::paths::kSongs, deleteOsz);
                    if (!imported.ok) {
                        report(Phase::Failed, 0, "Import failed: " + imported.error + ".");
                        return;
                    }
                    const std::string folder = imported.folder;
                    const std::string title = req.set.artist + " - " + req.set.title;
                    postMain([&, folder, title]() {
                        worker.waitIdle();  // no rating job may hold an index across the change
                        takeDifficultyResults();
                        difficultyPending.clear();
                        library.scan(fs, nowMillis(), {folder});
                        library.save(fs, odv::paths::kLibrary);
                        songSelect->reload();
                        for (size_t i = 0; i < library.beatmaps().size(); ++i) requestDifficulty(i, false);
                        if (listing) listing->setDownloadState(odv::ui::BeatmapListingScene::DownloadPhase::Done, 1, "Imported " + title + ".");
                    });
                });
            }
        }
    };

    // --- Profiles (osu!vita): pictures, per-profile scores and pp, the profile screen and its FTP server.
    odv::VitaFtpServer ftp;
    std::string ftpError;
    int ftpChanges = 0;
    std::unique_ptr<odv::ui::ProfileScene> profileScene;
    std::map<int, std::pair<std::string, odv::gfx::TextureRegion>> avatars;  // profile id -> picture file, texture
    int ppGeneration = 0;  // bumped when the active profile changes: older pp results are dropped
    int ppPending = 0;
    auto saveScores = [&]() { scores.save(fs, odv::data::ProfileStore::scoresPath(profiles.activeId())); };
    auto freeAvatars = [&]() {
        for (auto& [id, entry] : avatars)
            if (entry.second.valid()) renderer.destroyTexture(entry.second.texture);
        avatars.clear();
    };
    auto avatarFor = [&](const odv::data::Profile& p) -> odv::gfx::TextureRegion {
        auto it = avatars.find(p.id);
        if (it != avatars.end() && it->second.first == p.picture) return it->second.second;
        if (it != avatars.end()) {
            if (it->second.second.valid()) renderer.destroyTexture(it->second.second.texture);
            avatars.erase(it);
        }
        odv::gfx::TextureRegion region;
        if (!p.picture.empty()) {
            if (auto bytes = odv::readWholeFile(fs, (std::string(odv::data::kProfilePictures) + p.picture).c_str())) {
                try {
                    const odv::gfx::Image img = odv::gfx::squareThumbnail(odv::gfx::decodeImage(*bytes), 256);
                    if (img.width > 0) {
                        region.texture = renderer.createTexture(img);
                        region.width = img.width;
                        region.height = img.height;
                    }
                } catch (const std::exception&) {
                }
            }
        }
        avatars[p.id] = {p.picture, region};
        return region;
    };
    auto refreshMainMenuProfile = [&]() {
        const odv::data::ProfileStats stats = odv::data::computeProfileStats(scores.all());
        const odv::data::Profile& p = profiles.active();
        mainMenu.setProfile(p.name, stats.pp, stats.accuracy, avatarFor(p));
        profilePanel = odv::ui::ProfilePanelData{p.name, stats.pp, stats.accuracy, avatarFor(p), true};
        songSelect->setProfile(profilePanel);
    };
    auto profileViews = [&]() {
        std::vector<odv::ui::ProfileScene::ProfileView> views;
        for (const odv::data::Profile& p : profiles.profiles()) {
            odv::ui::ProfileScene::ProfileView v;
            v.id = p.id;
            v.name = p.name;
            v.active = p.id == profiles.activeId();
            v.avatar = avatarFor(p);
            if (v.active) {
                v.stats = odv::data::computeProfileStats(scores.all());
            } else {
                odv::data::ScoreDatabase other;
                other.load(fs, odv::data::ProfileStore::scoresPath(p.id));
                v.stats = odv::data::computeProfileStats(other.all());
            }
            views.push_back(std::move(v));
        }
        return views;
    };
    // A score's pp, worked out on the worker (a difficulty calculation); the totals update when all are in.
    auto requestPp = [&](const odv::data::ScoreInfo& score, size_t libraryIndex) {
        if (libraryIndex >= library.beatmaps().size()) return;
        const odv::data::BeatmapInfo info = library.beatmaps()[libraryIndex];
        const int generation = ppGeneration;
        ++ppPending;
        worker.post([&, score, info, generation]() {
            while (gameplayActive.load()) sceKernelDelayThread(50000);  // the CPU belongs to gameplay
            const std::optional<double> pp = scorePerformance(library, info, score);
            const int64_t id = score.id;
            postMain([&, id, pp, generation]() {
                if (generation != ppGeneration) return;
                --ppPending;
                if (pp) scores.setPp(id, *pp);
                if (ppPending > 0) return;
                saveScores();
                refreshMainMenuProfile();
                if (profileScene) profileScene->setProfiles(profileViews());
            });
        });
    };
    auto requestPpById = [&](int64_t id, size_t libraryIndex) {
        for (const odv::data::ScoreInfo& s : scores.all())
            if (s.id == id) {
                requestPp(s, libraryIndex);
                return;
            }
    };
    // Scores saved before pp existed (or on another device) get theirs in the background.
    auto backfillPp = [&]() {
        std::map<std::string, size_t> byMd5;
        for (size_t i = 0; i < library.beatmaps().size(); ++i) byMd5[library.beatmaps()[i].md5] = i;
        for (const odv::data::ScoreInfo& s : scores.all()) {
            if (s.pp) continue;
            const auto it = byMd5.find(s.beatmapMD5);
            if (it != byMd5.end()) requestPp(s, it->second);
        }
    };
    auto switchProfile = [&](int id) {
        if (id == profiles.activeId() || !profiles.find(id)) return;
        saveScores();
        profiles.setActive(id);
        profiles.save(fs);
        scores.clear();
        scores.load(fs, odv::data::ProfileStore::scoresPath(id));
        settings.playerName = profiles.active().name;
        settings.save(fs, kSettingsPath);
        ++ppGeneration;
        ppPending = 0;
        songSelect->reload();  // scoreboards and grades
        backfillPp();
        refreshMainMenuProfile();
    };
    auto isImageName = [](const std::string& n) {
        return endsWithIgnoreCase(n, ".png") || endsWithIgnoreCase(n, ".jpg") || endsWithIgnoreCase(n, ".jpeg");
    };
    // The picker's choices: the Profile Pictures folder, then the Vita's photos and screenshots.
    auto scanPictures = [&]() {
        std::vector<odv::ui::ProfileScene::PictureView> out;
        for (const auto& e : listDir(fs, odv::data::kProfilePictures)) {
            if (e.isDir || !isImageName(e.name)) continue;
            out.push_back({std::string(odv::data::kProfilePictures) + e.name, e.name, false, {}});
        }
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.label < b.label; });
        const size_t own = out.size();
        std::function<void(const std::string&, int)> walk = [&](const std::string& dir, int depth) {
            for (const auto& e : listDir(fs, dir)) {
                if (out.size() >= own + 300) return;
                const std::string name = e.name;
                if (name == "." || name == "..") continue;
                if (e.isDir) {
                    if (depth < 3) walk(dir + name + "/", depth + 1);
                } else if (isImageName(name)) {
                    out.push_back({dir + name, name, true, {}});
                }
            }
        };
        walk("ux0:picture/", 0);
        return out;
    };
    auto freePickerThumbnails = [&]() {
        if (!profileScene) return;
        for (const auto& pic : profileScene->pictures())
            if (pic.thumbnail.valid()) renderer.destroyTexture(pic.thumbnail.texture);
    };
    auto openPicker = [&]() {
        freePickerThumbnails();
        profileScene->setPictures(scanPictures());
    };
    auto closePicker = [&]() {
        freePickerThumbnails();
        profileScene->setPictures({});
        profileScene->closePicker();
    };
    auto drawProfiles = [&]() {
        present([&](odv::gfx::SpriteBatch& b) { profileScene->draw(b); }, odv::gfx::Rgba8{0x16, 0x16, 0x20, 255});
    };
    auto askName = [&](const std::string& title, const std::string& initial) {
        renderer.setCommonDialogActive(true);
        auto text = odv::vitaAskText(title, initial, static_cast<int>(odv::data::ProfileStore::kMaxNameLength), drawProfiles);
        renderer.setCommonDialogActive(false);
        return text;
    };
    auto openProfiles = [&]() {
        profileScene = std::make_unique<odv::ui::ProfileScene>(ui);
        profileScene->setProfiles(profileViews());
        profileScene->setUsbMode(settings.transferMode == 1);
        ftpError.clear();
        if (settings.transferMode == 0 && !ftp.start(odv::data::kProfilePictures, ftpError)) logLine("ftp: " + ftpError);
        ftpChanges = ftp.changes();
    };
    auto closeProfiles = [&]() {
        ftp.stop();
        if (profileScene) {
            freePickerThumbnails();
            profileScene.reset();
        }
    };
    auto handleProfileRequests = [&]() {
        using Kind = odv::ui::ProfileScene::Request::Kind;
        for (const auto& r : profileScene->takeRequests()) {
            switch (r.kind) {
                case Kind::Activate:
                    switchProfile(r.profileId);
                    profileScene->showNotice("Now playing as " + profiles.active().name);
                    break;
                case Kind::Rename: {
                    const odv::data::Profile* p = profiles.find(r.profileId);
                    if (!p) break;
                    if (auto name = askName("Profile name", p->name)) {
                        profiles.rename(r.profileId, *name);
                        profiles.save(fs);
                        if (r.profileId == profiles.activeId()) {
                            settings.playerName = profiles.active().name;
                            settings.save(fs, kSettingsPath);
                        }
                    }
                    break;
                }
                case Kind::New: {
                    if (profiles.profiles().size() >= odv::data::ProfileStore::kMaxProfiles) {
                        profileScene->showNotice("There can be at most 16 profiles");
                        break;
                    }
                    auto name = askName("New profile name", "Player " + std::to_string(profiles.profiles().size() + 1));
                    if (!name) break;
                    if (auto id = profiles.add(*name)) {
                        fs.makeDirs((std::string(odv::paths::kRoot) + "profiles/" + std::to_string(*id) + "/").c_str());
                        profiles.save(fs);
                        profileScene->showNotice("Created " + profiles.find(*id)->name);
                    }
                    break;
                }
                case Kind::Delete: {
                    const int id = r.profileId;
                    const bool wasActive = id == profiles.activeId();
                    if (!profiles.remove(id)) break;
                    fs.remove(odv::data::ProfileStore::scoresPath(id).c_str());
                    if (auto it = avatars.find(id); it != avatars.end()) {
                        if (it->second.second.valid()) renderer.destroyTexture(it->second.second.texture);
                        avatars.erase(it);
                    }
                    profiles.save(fs);
                    if (wasActive) {
                        // Another profile is active now: its scores replace the deleted one's.
                        scores.clear();
                        scores.load(fs, odv::data::ProfileStore::scoresPath(profiles.activeId()));
                        settings.playerName = profiles.active().name;
                        settings.save(fs, kSettingsPath);
                        ++ppGeneration;
                        ppPending = 0;
                        songSelect->reload();
                        backfillPp();
                    }
                    profileScene->showNotice("Profile deleted");
                    break;
                }
                case Kind::OpenPicker: openPicker(); break;
                case Kind::SetPicture: {
                    std::string name = r.path.substr(r.path.rfind('/') + 1);
                    const std::string folder = odv::data::kProfilePictures;
                    if (r.path.compare(0, folder.size(), folder) != 0) {
                        // A photo or screenshot: copied into Profile Pictures (a free name if one is taken).
                        auto bytes = odv::readWholeFile(fs, r.path.c_str());
                        if (!bytes) {
                            profileScene->showNotice("The picture could not be read");
                            break;
                        }
                        const size_t dot = name.rfind('.');
                        const std::string stem = dot == std::string::npos ? name : name.substr(0, dot);
                        const std::string ext = dot == std::string::npos ? std::string() : name.substr(dot);
                        for (int n = 1; n < 1000; ++n) {
                            const std::string target = folder + name;
                            if (!fs.exists(target.c_str())) break;
                            auto existing = odv::readWholeFile(fs, target.c_str());
                            if (existing && *existing == *bytes) break;  // the same picture: reuse it
                            name = stem + "_" + std::to_string(n) + ext;
                        }
                        const std::string target = folder + name;
                        if (!fs.exists(target.c_str()) && odv::writeWholeFile(fs, target.c_str(), *bytes) != odv::Status::Ok) {
                            profileScene->showNotice("The memory card is full");
                            break;
                        }
                    }
                    profiles.setPicture(r.profileId, name);
                    profiles.save(fs);
                    closePicker();
                    break;
                }
                case Kind::RemovePicture:
                    profiles.setPicture(r.profileId, "");
                    profiles.save(fs);
                    closePicker();
                    break;
            }
            profileScene->setProfiles(profileViews());
            refreshMainMenuProfile();
        }
        // Picker thumbnails, decoded on the image thread.
        for (size_t index : profileScene->takeThumbnailRequests()) {
            const std::string path = profileScene->pictures()[index].path;
            imageWorker.post([&, index, path]() {
                odv::gfx::Image img;
                try {
                    if (auto bytes = odv::readWholeFile(fs, path.c_str())) img = odv::gfx::squareThumbnail(odv::gfx::decodeImage(*bytes), 200);
                } catch (const std::exception&) {
                }
                auto shared = std::make_shared<odv::gfx::Image>(std::move(img));
                postMain([&, index, path, shared]() {
                    if (shared->width <= 0 || !profileScene || !profileScene->pickerOpen()) return;
                    const auto& pics = profileScene->pictures();
                    if (index >= pics.size() || pics[index].path != path || pics[index].thumbnail.valid()) return;
                    odv::gfx::TextureRegion region;
                    region.texture = renderer.createTexture(*shared);
                    region.width = shared->width;
                    region.height = shared->height;
                    profileScene->setPictureThumbnail(index, region);
                });
            });
        }
        // Files arrived (or went) over FTP: show the folder as it is now.
        if (ftp.changes() != ftpChanges) {
            ftpChanges = ftp.changes();
            freeAvatars();
            profileScene->setProfiles(profileViews());
            refreshMainMenuProfile();
            if (profileScene->pickerOpen()) openPicker();
        }
        if (profileScene->usbMode()) {
            profileScene->setFtpStatus("USB: connect the Vita to a computer with a cable",
                                       "Tap Connect, copy pictures into the Profile Pictures folder, then disconnect.   {l} + {r} to Scan");
        } else if (ftp.running()) {
            std::string line2 = "Open this address in your PC's file manager or an FTP client and drag pictures in.   {l} + {r} to Scan";
            if (ftp.clients() > 0) line2 = std::to_string(ftp.clients()) + " connected.  " + ftp.lastEvent() + "   {l} + {r} to Scan";
            profileScene->setFtpStatus("FTP: " + ftp.address() + "   (the Profile Pictures folder)", line2);
        } else {
            profileScene->setFtpStatus("FTP is off: " + (ftpError.empty() ? std::string("not started") : ftpError),
                                       "{l} + {r} to Scan   (connect the Vita to Wi-Fi and open this screen again for FTP)");
        }
    };
    refreshMainMenuProfile();
    backfillPp();
    // The settings screen, with the profiles for General > Active Profile.
    auto profileNames = [&]() {
        std::vector<std::string> names;
        int active = 0;
        for (size_t i = 0; i < profiles.profiles().size(); ++i) {
            names.push_back(profiles.profiles()[i].name);
            if (profiles.profiles()[i].id == profiles.activeId()) active = static_cast<int>(i);
        }
        return std::make_pair(names, active);
    };
    auto makeSettingsScene = [&]() {
        auto scene = std::make_unique<odv::ui::SettingsScene>(settings, ui, listSkins());
        const auto [names, active] = profileNames();
        scene->setProfiles(names, active);
        return scene;
    };

    // --- Import: an FTP server on import/ (the downloader's "Import your own - Maps and Skins [FTP]"), and
    // L1 + R1 to scan: .osk files become skins, .osz files and new folders become beatmaps in the library.
    odv::VitaFtpServer importFtp;
    std::string importFtpError;
    ShoulderInput shoulders;
    bool settingsDirty = false;
    auto scanImports = [&]() -> std::string {
        int skinCount = 0, setCount = 0;
        for (const auto& e : listDir(fs, odv::paths::kImport)) {
            if (e.isDir || !endsWithIgnoreCase(e.name, ".osk")) continue;
            showMessage("Importing skin " + std::string(e.name) + "...");
            if (odv::content::importBeatmapset(fs, std::string(odv::paths::kImport) + e.name, odv::paths::kSkins, true).ok) ++skinCount;
        }
        std::set<std::string> forced;
        const auto archives = odv::content::findBeatmapArchives(fs, {odv::paths::kImport, odv::paths::kSongs});
        for (size_t i = 0; i < archives.size(); ++i) {
            showMessage("Importing " + std::to_string(i + 1) + "/" + std::to_string(archives.size()) + "...");
            const odv::content::ImportResult r = odv::content::importBeatmapset(fs, archives[i], odv::paths::kSongs, settings.deleteOsz);
            if (r.ok) {
                forced.insert(r.folder);
                ++setCount;
            }
        }
        worker.waitIdle();  // no rating job may hold an index across the rescan
        takeDifficultyResults();
        difficultyPending.clear();
        const size_t before = library.beatmaps().size();
        library.scan(fs, nowMillis(), forced, [&](const std::string& dir) { showMessage("Loading " + dir + "..."); });
        library.save(fs, odv::paths::kLibrary);
        songSelect->reload();
        for (size_t i = 0; i < library.beatmaps().size(); ++i) requestDifficulty(i, false);
        const size_t added = library.beatmaps().size() > before ? library.beatmaps().size() - before : 0;
        logLine("scan: " + std::to_string(setCount) + " archives, " + std::to_string(skinCount) + " skins, " + std::to_string(added) +
                " new beatmaps");
        return "Scanned: " + std::to_string(setCount) + " beatmap set" + (setCount == 1 ? "" : "s") + " and " + std::to_string(skinCount) +
               " skin" + (skinCount == 1 ? "" : "s") + " imported, " + std::to_string(added) + " new beatmap" + (added == 1 ? "" : "s") + ".";
    };
    auto updateImportFtpStatus = [&]() {
        if (!listing) return;
        if (listing->usbMode())
            listing->setImportFtp(false, "Copy .osz / .osk over USB   {l} + {r} to Scan");
        else if (importFtp.running())
            listing->setImportFtp(true, importFtp.address() + " (Drag n Drop .osz / .osk)");
        else
            listing->setImportFtp(false, importFtpError.empty() ? "{l} + {r} to Scan" : "FTP off: " + importFtpError + "   {l} + {r} to Scan");
    };
    // Profile pictures: L1 + R1 reads the folder again (pictures copied by other means, or renamed).
    auto scanProfilePictures = [&]() {
        freeAvatars();
        profileScene->setProfiles(profileViews());
        refreshMainMenuProfile();
        if (profileScene->pickerOpen()) openPicker();
        size_t count = 0;
        for (const auto& e : listDir(fs, odv::data::kProfilePictures))
            if (!e.isDir && isImageName(e.name)) ++count;
        profileScene->showNotice("Profile Pictures: " + std::to_string(count) + " picture" + (count == 1 ? "" : "s"));
    };

    // --- USB transfer: the storage becomes a drive on a computer; beatmaps, skins and pictures are copied into
    // the folders the FTP servers use, and imported on disconnecting. Nothing may touch the storage meanwhile:
    // the music is unloaded, FTP stops, background jobs pause and the log holds its lines.
    odv::VitaUsbTransfer usb;
    std::unique_ptr<odv::ui::UsbScene> usbScene;
    Screen usbReturn = Screen::MainMenu;
    auto openUsb = [&](Screen returnTo) {
        usbReturn = returnTo;
        usbScene = std::make_unique<odv::ui::UsbScene>(ui);
        screen = Screen::Usb;
        if (!downloadWorker.idle()) {
            usbScene->setFailed("Wait for the download to finish first.");
            return;
        }
        musicLoader.cancelAndWait();
        mixer.music().stop();
        menuMusicStarted = false;
        importFtp.stop();
        ftp.stop();
        gameplayActive.store(true);  // queued rating jobs wait; the one running (if any) finishes first
        worker.waitCurrent(5000);
        imageWorker.waitCurrent(2000);
        netWorker.waitCurrent(2000);
        if (settingsDirty) {
            settingsDirty = false;
            settings.save(fs, kSettingsPath);
        }
        properties.save(fs, propertiesPath);
        logLine("usb: starting");
        LogWriter::instance().flush();
        LogWriter::instance().setPaused(true);
        std::string error;
        const auto device = static_cast<odv::VitaUsbTransfer::Device>(std::clamp(settings.usbDevice, 0, 2));
        if (usb.start(device, error)) {
            usbScene->setConnected();
        } else {
            LogWriter::instance().setPaused(false);
            logLine("usb: " + error + (usb.detail().empty() ? std::string() : " (" + usb.detail() + ")"));
            usbScene->setFailed(error);
        }
    };
    auto closeUsb = [&]() {
        std::string summary;
        if (usb.active()) {
            usb.stop();
            LogWriter::instance().setPaused(false);
            logLine("usb: disconnected");
            summary = scanImports();  // the new .osz / .osk files, as L1 + R1
        }
        usbScene.reset();
        screen = usbReturn;
        if (screen == Screen::BeatmapListing && listing) {
            if (!summary.empty()) listing->setDownloadState(odv::ui::BeatmapListingScene::DownloadPhase::Done, 1, summary);
        } else if (screen == Screen::Profiles && profileScene) {
            ftpError.clear();
            if (!profileScene->usbMode() && !ftp.start(odv::data::kProfilePictures, ftpError)) logLine("ftp: " + ftpError);
            ftpChanges = ftp.changes();
            scanProfilePictures();  // the new pictures
        } else if (screen == Screen::MainMenu || screen == Screen::Settings) {
            refreshMainMenuProfile();
        }
    };

    // The FPS counter (Config.isShowFPS): frames over the last half second, bottom-right. The gameplay frame
    // rate also goes to the log every 10 s, to diagnose timing on hardware.
    std::string fpsText;
    int fpsFrames = 0;
    float fpsTime = 0, fpsLogTime = 0;
    int fpsLogFrames = 0;
    overlay = [&](odv::gfx::SpriteBatch& b) {
        if (!settings.showFps || fpsText.empty() || !fontsLoaded) return;
        const odv::gfx::BitmapFont& small = ui.smallFont();
        const auto m = small.measure(fpsText);
        const float x = 1280 - m.width - 12, y = 725 - m.height - 6;
        const float box[12] = {x - 6, y - 2, x + m.width + 6, y - 2, x + m.width + 6, y + m.height + 2,
                               x - 6, y - 2, x + m.width + 6, y + m.height + 2, x - 6, y + m.height + 2};
        b.setBlend(odv::gfx::BlendMode::Alpha);
        b.drawTriangles(box, 6, odv::gfx::Rgba8{0, 0, 0, 128});
        small.draw(b, fpsText, x, y);
    };

    if (splash.valid()) {
        renderer.destroyTexture(splash.texture);
        splash = {};
    }
    std::srand(static_cast<unsigned>(sceKernelGetProcessTimeWide() ^ static_cast<uint64_t>(std::time(nullptr))));
    for (;;) {
        input.poll(frame);
        if (quitRequested(frame) || exitRequested) break;
        const uint64_t micros = sceKernelGetProcessTimeWide();
        const float rawDt = static_cast<float>(micros - lastMicros) / 1e6f;
        const float dt = std::min(0.1f, rawDt);
        lastMicros = micros;
        ++fpsFrames;
        fpsTime += rawDt;
        if (fpsTime >= 0.5f) {
            fpsText = std::to_string(static_cast<int>(std::lround(fpsFrames / fpsTime))) + " FPS";
            fpsFrames = 0;
            fpsTime = 0;
        }
        gameplayActive.store(screen == Screen::Gameplay || screen == Screen::Usb);
        if (settingsDirty && screen != Screen::Gameplay) {
            settingsDirty = false;
            settings.save(fs, kSettingsPath);
        }
        if (screen == Screen::Gameplay) {
            ++fpsLogFrames;
            fpsLogTime += rawDt;
            if (fpsLogTime >= 10.f) {
                logLine("gameplay: " + std::to_string(static_cast<int>(std::lround(fpsLogFrames / fpsLogTime))) + " fps, audio output " +
                        std::to_string(static_cast<int>(std::lround(output.latencySeconds() * 1000))) + " ms behind the mix");
                fpsLogFrames = 0;
                fpsLogTime = 0;
            }
        }
        pointer.update(frame, toVirtual);

        // The music clock follows the output delay the audio thread measures (smoothed there, so this
        // never makes the clock jump).
        mixer.setOutputLatency(output.latencySeconds());

        // Results the network threads handed over (search pages, cover images, previews, downloads).
        {
            std::vector<std::function<void()>> jobs;
            {
                std::lock_guard<odv::Mutex> lock(mainJobsMutex);
                jobs.swap(mainJobs);
            }
            for (auto& job : jobs) job();
        }

        switch (screen) {
            case Screen::MainMenu: {
                using B = odv::ui::MainMenuScene::Button;
                if (!menuMusicStarted) playMenuSong();
                if (pointer.event == UiPointer::Event::Down) mainMenu.touchDown(pointer.position);
                else if (pointer.event == UiPointer::Event::Up) mainMenu.touchUp(pointer.position);
                if (pressed(frame, odv::Button::Up)) mainMenu.press(B::Up);
                if (pressed(frame, odv::Button::Down)) mainMenu.press(B::Down);
                if (pressed(frame, odv::Button::Cross)) mainMenu.press(B::Confirm);
                if (pressed(frame, odv::Button::Circle)) mainMenu.press(B::Back);
                if (auto t = musicLoader.takeTimingPoints()) mainMenu.setTimingPoints(std::move(*t));
                const odv::audio::PlaybackStatus status = mixer.music().getStatus();
                const bool musicPlaying = status == odv::audio::PlaybackStatus::Playing;
                // MainScene: when the song ends, the next one (musicControl NEXT).
                // A song that was playing and stopped by itself (or reached its end) ended: the next one in the
                // playlist (MainScene: position >= length). A skip, a stop or a load in progress is not an end.
                const bool songEnded =
                    !musicLoader.busy() && !menuMusicStopped &&
                    ((status == odv::audio::PlaybackStatus::Stopped && menuSongWasPlaying) ||
                     (status == odv::audio::PlaybackStatus::Playing && mixer.music().getLength() > 0 &&
                      mixer.music().getPosition() >= mixer.music().getLength() - 30));
                menuSongWasPlaying = status == odv::audio::PlaybackStatus::Playing;
                if (songEnded) {
                    menuSongWasPlaying = false;
                    refreshMenuPlaylist();
                    if (!menuPlaylist.empty()) menuPlaylistPos = (menuPlaylistPos + 1) % menuPlaylist.size();
                    playMenuSong();
                }
                // The music player (MainScene's music_* sprites, and L1 / R1 / Square / Triangle here).
                {
                    using MA = odv::ui::MainMenuScene::MusicAction;
                    if (pressedAlone(frame, odv::Button::L)) mainMenu.pressMusic(MA::Prev);
                    if (pressed(frame, odv::Button::R)) mainMenu.pressMusic(MA::Next);
                    if (pressed(frame, odv::Button::Square))
                        mainMenu.pressMusic(status == odv::audio::PlaybackStatus::Playing ? MA::Pause : MA::Play);
                    if (pressed(frame, odv::Button::Triangle)) mainMenu.pressMusic(MA::Stop);
                    if (auto m = mainMenu.takeMusicAction()) {
                        playUiSound("menuclick");
                        musicControl(*m);
                    }
                    mainMenu.setNowPlaying(nowPlayingText(menuSongMd5));
                    const bool hasSong = mixer.music().getStatus() != odv::audio::PlaybackStatus::Stopped;
                    mainMenu.setMusicProgress(hasSong ? mixer.music().getPosition() : 0, hasSong ? mixer.music().getLength() : 0);
                }
                mainMenu.update(dt, musicPlaying ? std::optional<double>(mixer.music().getPosition()) : std::nullopt);
                for (const std::string& s : mainMenu.takeSounds()) playUiSound(s);
                if (auto action = mainMenu.takeAction()) {
                    if (*action == odv::ui::MainMenuScene::Action::Exit) {
                        exitRequested = true;
                    } else if (*action == odv::ui::MainMenuScene::Action::Downloader) {
                        musicLoader.cancelAndWait();
                        mixer.music().stop();
                        listing = std::make_unique<odv::ui::BeatmapListingScene>(ui);
                        listing->setUsbMode(settings.transferMode == 1);
                        screen = Screen::BeatmapListing;
                        break;
                    } else if (*action == odv::ui::MainMenuScene::Action::Options) {
                        settingsScene = makeSettingsScene();
                        screen = Screen::Settings;
                        break;
                    } else if (*action == odv::ui::MainMenuScene::Action::Profile) {
                        openProfiles();
                        screen = Screen::Profiles;
                        break;
                    } else if (library.beatmaps().empty()) {
                        showMessage("No beatmaps: put .osz files in ux0:data/osudroid/import/");
                    } else {
                        // MainMenu.first (Solo): song select opens on the beatmap whose song is playing, and the
                        // song carries on uninterrupted; without one, the selection's preview plays.
                        if (menuSongMd5.empty() || !songSelect->selectByMd5(menuSongMd5)) {
                            if (lastMusic) playPreview(*lastMusic);
                        }
                        screen = Screen::SongSelect;
                    }
                }
                present([&](odv::gfx::SpriteBatch& b) { mainMenu.draw(b); }, odv::gfx::Rgba8{0, 0, 0, 255});
                break;
            }

            case Screen::SongSelect: {
                using B = odv::ui::SongSelectScene::Button;
                {
                    const odv::Vector2 sp(pointer.position.x / kSongSelectScale, pointer.position.y / kSongSelectScale);
                    if (pointer.event == UiPointer::Event::Down) songSelect->touchDown(sp);
                    else if (pointer.event == UiPointer::Event::Move) songSelect->touchMove(sp);
                    else if (pointer.event == UiPointer::Event::Up) songSelect->touchUp(sp);
                }
                if (pressed(frame, odv::Button::Left)) songSelect->press(B::Left);
                if (pressed(frame, odv::Button::Right)) songSelect->press(B::Right);
                if (pressed(frame, odv::Button::Up)) songSelect->press(B::Up);
                if (pressed(frame, odv::Button::Down)) songSelect->press(B::Down);
                if (pressed(frame, odv::Button::Cross)) songSelect->press(B::Confirm);
                if (pressed(frame, odv::Button::Triangle)) songSelect->press(B::Mods);
                if (pressed(frame, odv::Button::Square)) songSelect->press(B::BestScore);
                if (pressed(frame, odv::Button::Circle)) songSelect->press(B::Back);
                if (pressedAlone(frame, odv::Button::L)) songSelect->press(B::Random);
                if (pressed(frame, odv::Button::R)) songSelect->press(B::NextSort);
                if (pressedAlone(frame, odv::Button::Start))
                    songSelect->press(B::Search);
                if (auto score = songSelect->takeScoreRequest()) {
                    openScore(*score);
                    break;
                }
                // SELECT: the selected set's properties (favourite, offset, delete). The offset calibration is
                // in Settings > Audio, as upstream has it.
                if (pressed(frame, odv::Button::Select))
                    songSelect->press(B::Properties);
                if (songSelect->takePropertiesChanged()) properties.save(fs, propertiesPath);
                if (auto dir = songSelect->takeDeleteRequest()) {
                    // BeatmapPropertiesFragment's delete: the folder, its library rows and its options go.
                    showMessage("Deleting " + *dir + "...");
                    worker.waitIdle();  // no rating job may hold an index across the change
                    takeDifficultyResults();
                    difficultyPending.clear();
                    odv::content::removeRecursive(fs, library.setPath(*dir));
                    library.deleteSet(fs, *dir);
                    library.save(fs, odv::paths::kLibrary);
                    properties.remove(*dir);
                    properties.save(fs, propertiesPath);
                    songSelect->reload();
                    break;
                }
                songSelect->update(dt);
                for (const std::string& s : songSelect->takeSounds()) playUiSound(s);
                if (auto m = songSelect->takeMusicRequest()) playPreview(*m);
                if (auto bg = songSelect->takeBackgroundRequest())
                {
                    if (setBackgroundAsync(*bg)) songSelect->setBackground(background);  // cached: shown at once
                    prefetchBackgrounds(songSelect->neighbourBackgrounds(2));
                }
                if (takeDecodedBackground()) songSelect->setBackground(background);
                if (takeDifficultyResults()) songSelect->refreshDifficulties();
                if (songSelect->takeSearchRequest()) {
                    // The search box (SongMenu's search field) with the system keyboard.
                    renderer.setCommonDialogActive(true);
                    auto text = odv::vitaAskText("Search beatmaps", songSelect->filter(), 64, [&]() {
                        present([&](odv::gfx::SpriteBatch& b) { drawSongSelect(b); }, odv::gfx::Rgba8{0, 0, 0, 255});
                    });
                    renderer.setCommonDialogActive(false);
                    if (text) songSelect->setFilter(*text);
                    else if (!odv::vitaTextInputError().empty()) logLine("keyboard: could not open (" + odv::vitaTextInputError() + ")");
                    break;
                }
                if (songSelect->takeSettingsRequest()) {
                    settingsScene = makeSettingsScene();
                    settingsReturn = Screen::SongSelect;
                    screen = Screen::Settings;
                    break;
                }
                if (songSelect->takeProfileRequest()) {
                    openProfiles();
                    profilesReturn = Screen::SongSelect;
                    screen = Screen::Profiles;
                    break;
                }
                if (songSelect->takeBackRequest()) {
                    // SongMenu.back: the main menu, with the song select music still playing.
                    if (auto sel = songSelect->selectedBeatmap()) {
                        const odv::data::BeatmapInfo& info = library.beatmaps()[*sel];
                        musicLoader.request({"", 0, library.beatmapPath(info), info.md5});
                        // The title keeps this song, and song select opens on this beatmap again next time.
                        if (playingAudioPath == library.setPath(info.setDirectory) + "/" + info.audioFilename) {
                            menuSongMd5 = info.md5;
                            syncMenuPlaylist(info.md5);  // previous / next carry on from this set
                        }
                        menuMusicStopped = false;  // the song select music carries on, and the playlist after it
                    }
                    screen = Screen::MainMenu;
                    break;
                }
                if (songSelect->takeModMenuRequest()) {
                    // ModMenu.show: the badges use the selected beatmap, parsed for droid.
                    std::shared_ptr<const odv::Beatmap> parsed;
                    if (auto sel = songSelect->selectedBeatmap()) {
                        try {
                            const odv::data::BeatmapInfo& info = library.beatmaps()[*sel];
                            parsed = odv::BeatmapParser(library.beatmapPath(info), info.md5).parse(true, odv::GameMode::Droid);
                        } catch (const std::exception&) {
                            parsed.reset();
                        }
                    }
                    modMenu->setBeatmap(parsed);
                    screen = Screen::ModMenu;
                    break;
                }
                if (auto start = songSelect->takeStartRequest()) {
                    library.save(fs, odv::paths::kLibrary);  // star ratings calculated while browsing
                    startGame(*start);
                    break;
                }
                present([&](odv::gfx::SpriteBatch& b) { drawSongSelect(b); }, odv::gfx::Rgba8{0, 0, 0, 255});
                break;
            }

            case Screen::ModMenu: {
                using M = odv::ui::ModMenuScene::Button;
                if (pointer.event == UiPointer::Event::Down) modMenu->touchDown(pointer.position);
                else if (pointer.event == UiPointer::Event::Move) modMenu->touchMove(pointer.position);
                else if (pointer.event == UiPointer::Event::Up) modMenu->touchUp(pointer.position);
                if (pressed(frame, odv::Button::Left)) modMenu->press(M::Left);
                if (pressed(frame, odv::Button::Right)) modMenu->press(M::Right);
                if (pressed(frame, odv::Button::Up)) modMenu->press(M::Up);
                if (pressed(frame, odv::Button::Down)) modMenu->press(M::Down);
                if (pressed(frame, odv::Button::Cross)) modMenu->press(M::Confirm);
                if (pressed(frame, odv::Button::Square)) modMenu->press(M::Clear);
                if (pressedAlone(frame, odv::Button::Start)) modMenu->press(M::Customize);
                if (pressed(frame, odv::Button::Circle) || pressed(frame, odv::Button::Triangle)) modMenu->press(M::Back);
                modMenu->update(dt);
                for (const std::string& snd : modMenu->takeSounds()) playUiSound(snd);
                modMenu->takeModsChanged();
                if (modMenu->takeBackRequest()) {
                    songSelect->setMods(enabledMods, modMenu->stats().starRating);
                    screen = Screen::SongSelect;
                    break;
                }
                present([&](odv::gfx::SpriteBatch& b) {
                    drawSongSelect(b);
                    modMenu->draw(b);
                }, odv::gfx::Rgba8{0, 0, 0, 255});
                break;
            }

            case Screen::Gameplay: {
                // The background video follows the gameplay clock (paused with it).
                auto updateVideo = [&]() {
                    if (!play.video || !play.clock || !play.renderer || !play.beatmapClock) return;
                    // The video follows the song itself: the gameplay clock minus the user's offsets (global and
                    // per-beatmap), which shift the notes against the audio but must not shift the video.
                    const double audioMs =
                        static_cast<double>(play.clock->currentTime() - play.beatmapClock->totalAppliedOffset()) * 1000.0;
                    play.video->update(audioMs - play.videoStartMs, play.clock->isRunning() && !pauseMenu && !failing);
                    play.renderer->setVideoFrame(play.video->frame());
                };
                // The leaderboard sits with the HUD: hidden with it (L1) or on its own (R1).
                auto drawLeaderboard = [&](odv::gfx::SpriteBatch& b) {
                    if (!settings.showLeaderboard || settings.hideInGameUI) return;
                    play.leaderboard.draw(b, ui.mainFont(), ui.captionFont(), textures.texture("menu-button-background"),
                                          static_cast<int64_t>(sceKernelGetProcessTimeWide() / 1000));
                };
                auto drawGameplay = [&]() {
                    updateVideo();
                    present([&](odv::gfx::SpriteBatch& b) {
                        play.renderer->draw(b);
                        drawLeaderboard(b);
                        if (pauseMenu) pauseMenu->draw(b);
                    }, odv::gfx::Rgba8{0, 0, 0, 255});
                };

                // --- Quick retry: SELECT restarts the map at any point of the play, the pause and fail menus
                // included (START + L1 still quits the app).
                if (pressed(frame, odv::Button::Select)) {
                    pauseMenu.reset();
                    if (failing || failTicks > 0) mixer.music().setFrequencyForcefully(initialFrequency);
                    failing = false;
                    failTicks = 0;
                    playUiSound("menuhit");
                    restartPlay(play, mixer, skin, textures, settings, background);
                    drawGameplay();
                    break;
                }

                // --- Pause / fail menu.
                if (pauseMenu) {
                    using P = odv::ui::PauseMenu::Button;
                    if (pointer.event == UiPointer::Event::Down) pauseMenu->touchDown(pointer.position);
                    else if (pointer.event == UiPointer::Event::Move) pauseMenu->touchMove(pointer.position);
                    else if (pointer.event == UiPointer::Event::Up) pauseMenu->touchUp(pointer.position);
                    if (pressed(frame, odv::Button::Up)) pauseMenu->press(P::Up);
                    if (pressed(frame, odv::Button::Down)) pauseMenu->press(P::Down);
                    if (pressed(frame, odv::Button::Cross)) pauseMenu->press(P::Confirm);
                    if (pressedAlone(frame, odv::Button::Start)) pauseMenu->press(P::Start);
                    pauseMenu->update(dt);
                    for (const std::string& snd : pauseMenu->takeSounds()) playUiSound(snd);
                    if (auto action = pauseMenu->takeAction()) {
                        using A = odv::ui::PauseMenu::Action;
                        if (*action == A::Continue) {
                            pauseMenu.reset();
                            play.clock->start();  // GameScene.resume; looping samples restart on the next update
                        } else if (*action == A::Retry) {
                            pauseMenu.reset();
                            if (failTicks > 0) mixer.music().setFrequencyForcefully(initialFrequency);
                            failTicks = 0;
                            restartPlay(play, mixer, skin, textures, settings, background);
                        } else if (*action == A::Back) {
                            mixer.music().stop();
                            backToSongSelect();
                            break;
                        } else if (*action == A::SaveReplay) {
                            // GameScene.saveFailedReplay: remaining objects become misses, then the usual save.
                            odv::StatisticV2& stat = play.session->statistics();
                            play.session->registerRemainingMisses();
                            stat.time = 0;
                            const odv::data::BeatmapInfo& info = library.beatmaps()[play.libraryIndex];
                            const auto saved =
                                odv::data::savePlay(fs, scores, play.session->recordedReplay(), stat, info.filename, info.md5, nowMillis());
                            saveScores();
                            if (saved.scoreId) requestPpById(*saved.scoreId, play.libraryIndex);
                        }
                    }
                    if (pauseMenu || screen == Screen::Gameplay) drawGameplay();
                    break;
                }

                // --- Fail wind-down.
                if (failing) {
                    failAccumulator += dt;
                    while (failing && failAccumulator >= 1.f / 60) {
                        failAccumulator -= 1.f / 60;
                        if (failFrequency > 101) {
                            failFrequency = std::max(101.f, failFrequency - 300);
                            mixer.music().setFrequencyForcefully(failFrequency);
                            ++failTicks;
                        } else {
                            mixer.music().setFrequencyForcefully(initialFrequency);
                            play.clock->stop();
                            failing = false;
                            pauseMenu = std::make_unique<odv::ui::PauseMenu>(true, play.session->isReplaying(), textures);
                        }
                    }
                    play.renderer->setFailTicks(failTicks);
                    drawGameplay();
                    break;
                }

                // R1: show or hide the in-game leaderboard, kept for later plays.
                if (pressed(frame, odv::Button::R)) {
                    settings.showLeaderboard = !settings.showLeaderboard;
                    settingsDirty = true;
                }

                // L1: show or hide the in-game UI (Settings > Gameplay > Hide in-game UI), kept for later plays.
                if (pressedAlone(frame, odv::Button::L)) {
                    settings.hideInGameUI = !settings.hideInGameUI;
                    settingsDirty = true;  // saved once the play is over (no file writes during gameplay)
                    play.renderer->setShowHud(!settings.hideInGameUI);
                }

                // --- GameScene.pause (START, or CIRCLE as the back button).
                if (pressedAlone(frame, odv::Button::Start) || pressed(frame, odv::Button::Circle)) {
                    play.clock->stop();
                    play.gameplayAudio->stopAll();
                    const float now = play.clock->currentTime();
                    play.router.releaseAll(static_cast<int64_t>(micros / 1000), [&](int slot, odv::game::CursorAction action, float x,
                                                                                    float y, int64_t ms) {
                        play.session->touch(slot, action, x, y, ms, now);
                    });  // removeAllCursors
                    pauseMenu = std::make_unique<odv::ui::PauseMenu>(false, play.session->isReplaying(), textures);
                    drawGameplay();
                    break;
                }
                if (pointer.event == UiPointer::Event::Down && play.renderer->skipAvailable(play.session->currentTime()) &&
                    odv::game::isSkipPress(pointer.position, vr.width, vr.height)) {
                    playUiSound("menuhit");  // GameScene.skip
                    play.clock->seek(play.renderer->skipTime());
                }
                if (!play.session->finished() && !play.session->gameOver()) {
                    // GameScene.onSceneTouchEvent runs between updates: a touch is stamped with the clock of
                    // the last update plus the real time since it, so touches go in before this frame's
                    // processFrame, with event times in the same process-time base as the frame times.
                    if (!play.mods.has(odv::ModId::Autoplay))
                        feedTouches(play, frame, play.session->currentTime(), toVirtual);
                    // GameScene.onUpdate: repeat the update while the frame-stability clock still needs to
                    // catch up with the track (a stalled frame), for at most 10 ms of real time.
                    const uint64_t updateStart = sceKernelGetProcessTimeWide();
                    do {
                        play.clock->processFrame();
                        const uint64_t updateMicros = sceKernelGetProcessTimeWide();
                        play.session->frame(play.clock->elapsedFrameTime(), play.clock->currentTime(),
                                            static_cast<int64_t>(updateMicros / 1000));
                        play.gameplayAudio->update();
                        if (play.session->finished() || play.session->gameOver()) break;
                    } while (play.clock->requiresCatchUp() && sceKernelGetProcessTimeWide() - updateStart < 10000);
                    // ModMuted: the music follows the combo once the map has started.
                    if (play.mods.has(odv::ModId::Muted) && play.clock->currentTime() >= 0)
                        mixer.music().setVolume(static_cast<float>(settings.bgmVolume) / 100.f *
                                                play.gameplayAudio->musicVolume());
                } else {
                    play.clock->processFrame();
                    play.gameplayAudio->stopAll();
                }
                updateVideo();
                {
                    odv::StatisticV2& live = play.session->statistics();
                    play.leaderboard.update(live.getTotalScoreWithMultiplier(), live.getScoreMaxCombo(),
                                            static_cast<int64_t>(sceKernelGetProcessTimeWide() / 1000));
                }
                present([&](odv::gfx::SpriteBatch& b) {
                    play.renderer->draw(b);
                    drawLeaderboard(b);
                }, odv::gfx::Rgba8{0, 0, 0, 255});

                if (play.session->finished()) {
                    // GameScene's end of play: save the replay and the score, then ScoringScene.
                    odv::StatisticV2& stat = play.session->statistics();
                    const odv::data::BeatmapInfo& info = library.beatmaps()[play.libraryIndex];
                    if (play.replay) {
                        // A watched replay is not a new score: ScoringScene shows it with the replay button.
                        if (play.replay->stat) stat.playerName = play.replay->stat->playerName;
                        results = std::make_unique<odv::ui::ResultsScene>(stat, info, false, skin, textures, ui);
                        results->setReplayAvailable(true);
                    } else {
                        stat.playerName = settings.playerName;
                        const auto saved =
                            odv::data::savePlay(fs, scores, play.session->recordedReplay(), stat, info.filename, info.md5, nowMillis());
                        saveScores();
                        if (saved.scoreId) requestPpById(*saved.scoreId, play.libraryIndex);
                        results = std::make_unique<odv::ui::ResultsScene>(stat, info, true, skin, textures, ui);
                    }
                    results->setBackground(background);
                    if (settings.displayScoreStatistics) results->setStatisticsText(scoreStatisticsText(play, stat, info, library, settings));
                    screen = Screen::Results;
                } else if (play.session->gameOver()) {
                    const odv::StatisticV2& stat = play.session->statistics();
                    if (play.mods.has(odv::ModId::Perfect) && stat.hit100() + stat.hit50() + stat.misses() > 0) {
                        // isPerfectFailConditionMet: restart at once.
                        restartPlay(play, mixer, skin, textures, settings, background);
                    } else {
                        // gameover(): "failsound", then the wind-down before the fail menu.
                        playUiSound("failsound");
                        play.gameplayAudio->stopAll();
                        initialFrequency = failFrequency = mixer.music().getFrequency();
                        failTicks = 0;
                        failAccumulator = 0;
                        failing = true;
                    }
                }
                break;
            }

            case Screen::Results: {
                if (pointer.event == UiPointer::Event::Up) results->touchUp(pointer.position);
                if (pressed(frame, odv::Button::Cross)) results->press(odv::ui::ResultsScene::Button::Retry);
                if (pressed(frame, odv::Button::Circle)) results->press(odv::ui::ResultsScene::Button::Back);
                results->update(dt);
                if (results->takeRetryRequest()) {
                    results.reset();
                    play.mods = enabledMods;
                    restartPlay(play, mixer, skin, textures, settings, background);
                    screen = Screen::Gameplay;
                    break;
                }
                if (results->takeReplayRequest()) {
                    watchReplay();
                    if (screen != Screen::Gameplay) backToSongSelect();  // the beatmap or replay could not be loaded
                    break;
                }
                if (results->takeBackRequest()) {
                    // From a play the music stops; a score opened from song select keeps its preview playing.
                    const bool fromSongSelect = viewedScore.has_value() && !play.session;
                    if (!fromSongSelect) mixer.music().stop();
                    backToSongSelect();
                    break;
                }
                present([&](odv::gfx::SpriteBatch& b) { results->draw(b); }, odv::gfx::Rgba8{0, 0, 0, 255});
                break;
            }

            case Screen::BeatmapListing: {
                using B = odv::ui::BeatmapListingScene::Button;
                if (pointer.event == UiPointer::Event::Down) listing->touchDown(pointer.position);
                else if (pointer.event == UiPointer::Event::Move) listing->touchMove(pointer.position);
                else if (pointer.event == UiPointer::Event::Up) listing->touchUp(pointer.position);
                if (pressed(frame, odv::Button::Up)) listing->press(B::Up);
                if (pressed(frame, odv::Button::Down)) listing->press(B::Down);
                if (pressed(frame, odv::Button::Cross)) listing->press(B::Download);
                if (pressed(frame, odv::Button::Square)) listing->press(B::DownloadNoVideo);
                if (pressed(frame, odv::Button::Triangle)) listing->press(B::Preview);
                switch (shoulders.update(frame)) {
                    case ShoulderInput::Event::L: listing->press(B::Mirror); break;
                    case ShoulderInput::Event::R: listing->press(B::Sort); break;
                    case ShoulderInput::Event::Both: {
                        playUiSound("menuhit");
                        const std::string summary = scanImports();
                        listing->setDownloadState(odv::ui::BeatmapListingScene::DownloadPhase::Done, 1, summary);
                        break;
                    }
                    default: break;
                }
                if (listing->takeModeChange()) {
                    settings.transferMode = listing->usbMode() ? 1 : 0;
                    settingsDirty = true;
                    if (listing->usbMode()) importFtp.stop();
                    importFtpError.clear();
                }
                if (listing->takeUsbRequest()) {
                    openUsb(Screen::BeatmapListing);
                    break;
                }
                if (listing->takeImportFtpToggle()) {
                    if (importFtp.running()) {
                        importFtp.stop();
                        importFtpError.clear();
                    } else {
                        importFtpError.clear();
                        if (!importFtp.start(odv::paths::kImport, importFtpError)) logLine("import ftp: " + importFtpError);
                    }
                }
                updateImportFtpStatus();
                if (pressed(frame, odv::Button::Select))
                    listing->press(B::Status);
                if (pressedAlone(frame, odv::Button::Start))
                    listing->press(B::Search);
                if (pressed(frame, odv::Button::Circle)) listing->press(B::Back);
                listing->update(dt);
                for (const std::string& s : listing->takeSounds()) playUiSound(s);
                if (listing->takeQueryEditRequest()) {
                    renderer.setCommonDialogActive(true);
                    auto text = odv::vitaAskText("Search beatmaps", listing->query().query, 64, [&]() {
                        present([&](odv::gfx::SpriteBatch& b) { listing->draw(b); }, odv::gfx::Rgba8{0, 0, 0, 255});
                    });
                    renderer.setCommonDialogActive(false);
                    if (text) listing->setQuery(*text);
                    else if (!odv::vitaTextInputError().empty()) {
                        logLine("keyboard: could not open (" + odv::vitaTextInputError() + ")");
                        listing->setSearchError(listing->generation(), "The keyboard could not open (" + odv::vitaTextInputError() + ")");
                    }
                }
                handleListingRequests();
                if (listing->takeBackRequest()) {
                    importFtp.stop();
                    closeListing();
                    screen = Screen::MainMenu;
                    break;
                }
                present([&](odv::gfx::SpriteBatch& b) { listing->draw(b); }, odv::gfx::Rgba8{0x16, 0x16, 0x20, 255});
                break;
            }

            case Screen::Profiles: {
                using B = odv::ui::ProfileScene::Button;
                if (pointer.event == UiPointer::Event::Down) profileScene->touchDown(pointer.position);
                else if (pointer.event == UiPointer::Event::Move) profileScene->touchMove(pointer.position);
                else if (pointer.event == UiPointer::Event::Up) profileScene->touchUp(pointer.position);
                if (pressed(frame, odv::Button::Up)) profileScene->press(B::Up);
                if (pressed(frame, odv::Button::Down)) profileScene->press(B::Down);
                if (pressed(frame, odv::Button::Left)) profileScene->press(B::Left);
                if (pressed(frame, odv::Button::Right)) profileScene->press(B::Right);
                if (pressed(frame, odv::Button::Cross)) profileScene->press(B::Confirm);
                if (pressed(frame, odv::Button::Triangle)) profileScene->press(B::Rename);
                if (pressed(frame, odv::Button::Square)) profileScene->press(B::Picture);
                if (pressed(frame, odv::Button::Select))
                    profileScene->press(B::New);
                if (pressedAlone(frame, odv::Button::Start))
                    profileScene->press(B::Delete);
                if (pressed(frame, odv::Button::Circle)) profileScene->press(B::Back);
                if (shoulders.update(frame) == ShoulderInput::Event::Both) {
                    playUiSound("menuhit");
                    scanProfilePictures();
                }
                profileScene->update(dt);
                for (const std::string& s : profileScene->takeSounds()) playUiSound(s);
                handleProfileRequests();
                if (profileScene->takeModeChange()) {
                    settings.transferMode = profileScene->usbMode() ? 1 : 0;
                    settingsDirty = true;
                    ftpError.clear();
                    if (profileScene->usbMode()) {
                        ftp.stop();
                    } else {
                        if (!ftp.start(odv::data::kProfilePictures, ftpError)) logLine("ftp: " + ftpError);
                        ftpChanges = ftp.changes();
                    }
                }
                if (profileScene->takeUsbRequest()) {
                    openUsb(Screen::Profiles);
                    break;
                }
                if (profileScene->takeBackRequest()) {
                    closeProfiles();
                    screen = profilesReturn;
                    profilesReturn = Screen::MainMenu;
                    if (screen == Screen::SongSelect && songSelect) {
                        refreshMainMenuProfile();  // the panel and the scores follow the profile in use
                        songSelect->reload();
                    }
                    break;
                }
                drawProfiles();
                break;
            }

            case Screen::Settings: {
                using B = odv::ui::SettingsScene::Button;
                if (pointer.event == UiPointer::Event::Down) settingsScene->touchDown(pointer.position);
                else if (pointer.event == UiPointer::Event::Move) settingsScene->touchMove(pointer.position);
                else if (pointer.event == UiPointer::Event::Up) settingsScene->touchUp(pointer.position);
                if (pressed(frame, odv::Button::Up)) settingsScene->press(B::Up);
                if (pressed(frame, odv::Button::Down)) settingsScene->press(B::Down);
                if (pressed(frame, odv::Button::Left)) settingsScene->press(B::Left);
                if (pressed(frame, odv::Button::Right)) settingsScene->press(B::Right);
                if (pressed(frame, odv::Button::Cross)) settingsScene->press(B::Confirm);
                if (pressed(frame, odv::Button::Circle)) settingsScene->press(B::Back);
                if (pressedAlone(frame, odv::Button::L)) settingsScene->press(B::PrevSection);
                if (pressed(frame, odv::Button::R)) settingsScene->press(B::NextSection);
                settingsScene->update(dt);
                for (const std::string& s : settingsScene->takeSounds()) playUiSound(s);
                // Volumes apply while they are dragged, so they can be heard.
                mixer.setSoundVolume(static_cast<float>(settings.soundVolume) / 100.f);
                mixer.music().setConfigVolume(static_cast<float>(settings.bgmVolume) / 100.f);
                mixer.music().setVolume(static_cast<float>(settings.bgmVolume) / 100.f);
                if (auto action = settingsScene->takeAction()) {
                    using A = odv::ui::SettingsScene::Action;
                    if (*action == A::ChangeName) {
                        // The system keyboard over the settings; vitaGL composites it while it is open.
                        renderer.setCommonDialogActive(true);
                        auto name = odv::vitaAskText("Player name", settings.playerName, 32, drawSettings);
                        renderer.setCommonDialogActive(false);
                        if (name) {
                            // The player name is the active profile's name.
                            profiles.rename(profiles.activeId(), *name);
                            profiles.save(fs);
                            settings.playerName = profiles.active().name;
                            settings.clampAll();
                            settings.save(fs, kSettingsPath);
                            refreshMainMenuProfile();
                        }
                    } else if (*action == A::SwitchProfile) {
                        const int index = settingsScene->selectedProfile();
                        if (index >= 0 && index < static_cast<int>(profiles.profiles().size()))
                            switchProfile(profiles.profiles()[static_cast<size_t>(index)].id);
                        const auto [names, active] = profileNames();
                        settingsScene->setProfiles(names, active);
                    } else if (*action == A::ManageProfiles) {
                        if (settingsScene->changed() || settings.skin != loadedSkin) applySettingsChanges();
                        settingsScene.reset();
                        settingsReturn = Screen::MainMenu;
                        openProfiles();
                        screen = Screen::Profiles;
                        break;
                    } else if (*action == A::LanguageChanged) {
                        odv::i18n::setLanguage(settings.language, langReader);
                        if (fontsLoaded) ui.setLanguage(odv::i18n::currentLanguage(), uiReader, renderer);
                        settings.save(fs, kSettingsPath);
                        settingsScene->rebuild();
                    } else if (*action == A::Calibrate) {
                        applySettingsChanges();
                        settingsScene.reset();
                        startCalibration(true);
                        break;
                    } else if (*action == A::RescanLibrary) {
                        rescanLibrary();
                    } else if (*action == A::UsbTransfer) {
                        settings.save(fs, kSettingsPath);  // the USB device choice
                        openUsb(Screen::Settings);
                        break;
                    }
                }
                if (settingsScene->takeBackRequest()) {
                    if (settingsScene->changed() || settings.skin != loadedSkin) applySettingsChanges();
                    settingsScene.reset();
                    screen = settingsReturn;
                    settingsReturn = Screen::MainMenu;
                    if (screen == Screen::SongSelect) songSelect->setBackground(background);
                    break;
                }
                drawSettings();
                break;
            }

            case Screen::Usb: {
                if (pointer.event == UiPointer::Event::Down) usbScene->touchDown(pointer.position);
                else if (pointer.event == UiPointer::Event::Up) usbScene->touchUp(pointer.position);
                if (pressed(frame, odv::Button::Circle) || pressed(frame, odv::Button::Cross)) usbScene->pressBack();
                if (usbScene->takeBackRequest()) {
                    playUiSound("menuback");
                    closeUsb();
                    break;
                }
                present([&](odv::gfx::SpriteBatch& b) { usbScene->draw(b); }, odv::gfx::Rgba8{0x16, 0x16, 0x20, 255});
                break;
            }

            case Screen::Calibration: {
                calibrationClock->processFrame();
                const double now = calibrationClock->currentTime();
                const bool tap = pointer.event == UiPointer::Event::Down || pressed(frame, odv::Button::Cross) ||
                                 pressedAlone(frame, odv::Button::L) || pressed(frame, odv::Button::R);
                if (tap && !calibration->complete()) calibration->addTap(now);
                if (calibration->complete() && !calibrationSaved) {
                    if (auto ms = calibration->suggestedOffsetMs()) {
                        // The measured offset becomes the "offset" setting.
                        settings.offset = std::clamp(*ms, -750, 750);
                        settings.save(fs, kSettingsPath);
                        calibrationSaved = true;
                    } else {
                        calibration->reset();  // too inconsistent: start over
                    }
                }
                if (pressed(frame, odv::Button::Circle)) {
                    mixer.music().stop();
                    calibrationClock.reset();
                    calibrationTrack.reset();
                    calibration.reset();
                    if (calibrationFromSettings) {
                        settingsScene = makeSettingsScene();
                        settingsScene->selectSection(3);  // back on Audio, where the offset is
                        screen = Screen::Settings;
                    } else {
                        backToSongSelect();
                    }
                    break;
                }
                list.clear();
                odv::gfx::SpriteBatch batch(list);
                odv::game::drawCalibration(batch, *calibration, now);
                renderer.beginFrame(odv::gfx::Rgba8{20, 20, 28, 255});
                renderer.submit(list);
                renderer.endFrame();
                break;
            }
        }
    }

    gameplayActive.store(false);  // a waiting rating job must finish so the worker can stop
    musicLoader.cancelAndWait();
    mixer.music().stop();
    play.teardown();
    freeBeatmapSkin();
    calibrationClock.reset();
    calibrationTrack.reset();
    library.save(fs, odv::paths::kLibrary);
    for (auto& [path, region] : backgroundCache)
        if (region.valid()) renderer.destroyTexture(region.texture);
    backgroundCache.clear();
    ui.unload(renderer);
    textures.unload(renderer);
    renderer.shutdown();
    LogWriter::instance().flush();
    } catch (const std::exception& e) {
        fatal("osu!vita stopped", {std::string("Error: ") + e.what(), "Details: ux0:data/osudroid/log.txt"});
        return 0;
    } catch (...) {
        fatal("osu!vita stopped", {"An unknown error occurred.", "Details: ux0:data/osudroid/log.txt"});
        return 0;
    }
#else
    odv::audio::SoundEffect beep(mixer);
    beep.prepare(makeBeep(kRate));
    for (;;) {
        input.poll(frame);
        if (quitRequested(frame)) break;
        if (frame.buttonsPressed & static_cast<uint32_t>(odv::Button::Cross)) beep.play();
        sceDisplayWaitVblankStart();
    }
#endif

    output.stop();
    sceKernelExitProcess(0);
    return 0;
}
