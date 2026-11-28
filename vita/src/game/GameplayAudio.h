#pragma once
// Gameplay sounds: what GameScene / GameplayHitCircle / GameplaySlider /
// GameplaySpinner play through GameplayHitSampleInfo.
//
//  - GameplaySoundBank: skin sounds (ResourceManager.sounds, default sfx when the
//    skin lacks one) and beatmap sounds (loadCustomSound: wav/mp3/ogg of at
//    least 1 KB in the beatmap folder whose name, minus digits, is a known
//    sound), decoded once.
//  - GameplayAudio: plays hit samples from judgement events (circle hits,
//    slider heads/ticks/repeats/tails, spinner results and bonus spins),
//    combobreak, the slider slide/whistle loops while tracking, the spinner
//    spin loop (frequency-modulated), section pass/fail in breaks, and Muted's
//    combo volume.
//
// Upstream quirks kept: a slider's sequenced slide samples advance by frame
// time in seconds against sample times in ms, so they rarely change.

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "audio/AudioSource.h"
#include "audio/Mixer.h"
#include "game/GameplaySession.h"
#include "skin/Skin.h"
#include "skin/SkinTextures.h"

namespace odv::game {

class GameplaySoundBank {
public:
    using Bytes = std::shared_ptr<const std::vector<uint8_t>>;
    using FileReader = std::function<std::optional<std::vector<uint8_t>>(const skin::AssetEntry& entry)>;

    // Decodes every sound the skin resolution selected.
    // `wanted` (optional) chooses which sound names to decode.
    void loadSkinSounds(const skin::SkinResources& resources, const FileReader& read,
                        const std::function<bool(const std::string&)>& wanted = {});
    // ResourceManager.loadCustomSound for one beatmap-folder file; returns whether it was kept.
    bool addBeatmapSound(const std::string& fileName, const Bytes& bytes);
    // Whether addBeatmapSound could keep a file of this name (so the host can skip reading the rest).
    bool acceptsBeatmapSoundName(const std::string& fileName) const;

    bool beatmapSoundsEnabled = true;  // Config.isUseCustomSounds ("beatmapSounds", default on)

    // Vita memory limits for beatmap samples (decoded to float PCM): one sample at most
    // kMaxBeatmapSoundSeconds long, all of them together at most beatmapSoundBudgetBytes.
    static constexpr double kMaxBeatmapSoundSeconds = 10.0;
    size_t beatmapSoundBudgetBytes = 48u * 1024 * 1024;
    size_t skinSoundBudgetBytes = 32u * 1024 * 1024;
    size_t beatmapSoundBytes() const { return beatmapBytes_; }

    using Sound = std::shared_ptr<const audio::DecodedSound>;
    Sound sound(const std::string& name) const;        // ResourceManager.getSound
    Sound customSound(const std::string& name) const;  // getCustomSound(name, false): beatmap first
    size_t skinSoundCount() const { return skin_.size(); }
    size_t beatmapSoundCount() const { return beatmap_.size(); }

private:
    std::map<std::string, Sound> skin_, beatmap_;
    size_t beatmapBytes_ = 0;
};

class GameplayAudio {
public:
    GameplayAudio(const GameplaySession& session, const skin::Skin& skin, const GameplaySoundBank& bank,
                  audio::Mixer& mixer, int voiceCount = 32);
    ~GameplayAudio();

    void onJudgement(const JudgementEvent& e);
    // Once per frame after GameplaySession::frame: loops and break sounds.
    void update();
    void stopAll();

    // For tests: every one-shot that was started, by sound name, and the loops now playing.
    std::vector<std::string> playedLog;
    size_t playingLoopCount() const;

    bool comboBurst = false;  // Config.isComboburst: play the combo burst vocals
    // Config.getMetronomeSwitch: 0 = off, 1 = with Nightcore, 2 = always (Muted can turn it on as well).
    void setMetronomeSwitch(int value);
    // ModMuted.volumeAt(combo) for the music, or 1 without Muted.
    float musicVolume() const;

private:
    int comboBurstNext_ = 30;
    size_t comboBurstSound_ = 0;
    struct Loop {
        std::unique_ptr<audio::SoundEffect> slide, whistle, spin;
        bool playing = false;
        float lastRotations = 0;
        float lastTurnTime = -1e9f;  // gameplay seconds of the last update that turned the spinner
        bool seen = false;
    };

    const GameplaySession& session_;
    const skin::Skin& skin_;
    const GameplaySoundBank& bank_;
    audio::Mixer& mixer_;
    std::vector<std::unique_ptr<audio::SoundEffect>> voices_;
    size_t nextVoice_ = 0;
    std::map<int, int> nestedIndex_;  // slider id -> next nested object to sound
    std::map<int, Loop> loops_;
    int comboBefore_ = 0;
    bool wasInBreak_ = false;
    float breakStart_ = 0, breakLength_ = 0;
    bool breakPass_ = true, sectionPlayed_ = false;
    float lastTime_ = 0;

    float hitSoundVolume() const;  // Muted
    float mutedVolume() const;     // ModMuted.volumeAt(combo), 1 without Muted
    bool metronome_ = false;
    int lastBeatIndex_ = -1;
    void updateMetronome(float t);
    float sampleFrequency() const;
    // GameplayHitSampleInfo.init: the first lookup name that resolves.
    std::pair<GameplaySoundBank::Sound, std::string> resolve(const HitSampleInfo& sample) const;
    void playOne(const GameplaySoundBank::Sound& sound, const std::string& name, float volume, float frequency = 1.f);
    void playSamples(const std::vector<HitSampleInfo>& samples);
    void playNamed(const std::string& name);  // getCustomSound(name, 1)
    // GameplaySequenceHitSampleInfo for the auxiliary sequence whose first sample is `bankName`
    // ("sliderslide", "spinnerspin", ...): the sample in effect `elapsedSeconds` after it started
    // (added to the start time in ms, as upstream does).
    const HitSampleInfo* auxiliary(const HitObject& h, const char* bankName, float elapsedSeconds) const;
};

} // namespace odv::game
