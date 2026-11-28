#include "game/GameplayAudio.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace odv::game {

namespace {

GameplaySoundBank::Sound decode(const GameplaySoundBank::Bytes& bytes) {
    if (!bytes || bytes->empty()) return nullptr;
    auto decoder = audio::openDecoder(bytes);
    if (!decoder) return nullptr;
    auto sound = audio::decodeAll(*decoder);
    return sound && sound->frameCount() > 0 ? sound : nullptr;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

// ---------------------------------------------------------------------------------------------

void GameplaySoundBank::loadSkinSounds(const skin::SkinResources& resources, const FileReader& read,
                                       const std::function<bool(const std::string&)>& wanted) {
    // Memory: a custom skin's sounds are decoded to float PCM; a sound may be at most
    // kMaxBeatmapSoundSeconds x 2 long and all of them together at most skinSoundBudgetBytes.
    size_t used = 0;
    for (const auto& [name, entry] : resources.sounds) {
        if (wanted && !wanted(name)) continue;
        try {
            auto bytes = read(entry);
            if (!bytes || bytes->empty()) continue;
            auto file = std::make_shared<const std::vector<uint8_t>>(std::move(*bytes));
            auto decoder = audio::openDecoder(file);
            if (!decoder || decoder->sampleRate() <= 0) continue;
            const int64_t frames = decoder->lengthFrames();
            if (frames > static_cast<int64_t>(2 * kMaxBeatmapSoundSeconds * decoder->sampleRate())) continue;
            auto decoded = audio::decodeAll(*decoder);
            if (!decoded || decoded->frameCount() == 0) continue;
            const size_t size = decoded->frames.size() * sizeof(float);
            if (used + size > skinSoundBudgetBytes) continue;
            used += size;
            skin_[name] = std::move(decoded);
        } catch (const std::exception&) {
            // A damaged or too large file: the sound is left out.
        }
    }
}

bool GameplaySoundBank::acceptsBeatmapSoundName(const std::string& fileName) const {
    if (!beatmapSoundsEnabled) return false;
    const std::string ext = fileName.size() >= 4 ? lower(fileName.substr(fileName.size() - 4)) : "";
    if (ext != ".wav" && ext != ".mp3" && ext != ".ogg") return false;
    // resName: the name without its 4-character extension. The first run of characters that are
    // neither digits nor dots (Matcher.find on "([^\d.]+)") must name a known sound.
    const std::string resName = fileName.substr(0, fileName.size() - 4);
    if (resName.empty()) return false;
    const size_t start = resName.find_first_not_of("0123456789.");
    if (start != std::string::npos) {
        const size_t end = resName.find_first_of("0123456789.", start);
        if (!skin_.count(resName.substr(start, end == std::string::npos ? std::string::npos : end - start))) return false;
    }
    return true;
}

bool GameplaySoundBank::addBeatmapSound(const std::string& fileName, const Bytes& bytes) {
    if (!bytes || bytes->size() < 1024 || !acceptsBeatmapSoundName(fileName)) return false;
    const std::string resName = fileName.substr(0, fileName.size() - 4);
    // Memory: check the decoded size before decoding (float stereo at the file's rate).
    auto decoder = audio::openDecoder(bytes);
    if (!decoder || decoder->sampleRate() <= 0) return false;
    const int64_t frames = decoder->lengthFrames();
    if (frames > static_cast<int64_t>(kMaxBeatmapSoundSeconds * decoder->sampleRate())) return false;
    const size_t estimate = frames > 0 ? static_cast<size_t>(frames) * 2 * sizeof(float) : 0;
    if (beatmapBytes_ + estimate > beatmapSoundBudgetBytes) return false;
    auto decoded = audio::decodeAll(*decoder);
    if (!decoded || decoded->frameCount() == 0) return false;
    const size_t bytesUsed = decoded->frames.size() * sizeof(float);
    if (beatmapBytes_ + bytesUsed > beatmapSoundBudgetBytes) return false;
    auto it = beatmap_.find(resName);
    if (it != beatmap_.end() && it->second) beatmapBytes_ -= std::min(beatmapBytes_, it->second->frames.size() * sizeof(float));
    beatmapBytes_ += bytesUsed;
    beatmap_[resName] = std::move(decoded);
    return true;
}

GameplaySoundBank::Sound GameplaySoundBank::sound(const std::string& name) const {
    auto it = skin_.find(name);
    return it == skin_.end() ? nullptr : it->second;
}

GameplaySoundBank::Sound GameplaySoundBank::customSound(const std::string& name) const {
    if (beatmapSoundsEnabled) {
        auto it = beatmap_.find(name);
        if (it != beatmap_.end()) return it->second;
    }
    return sound(name);
}

// ---------------------------------------------------------------------------------------------

GameplayAudio::GameplayAudio(const GameplaySession& session, const skin::Skin& skin, const GameplaySoundBank& bank,
                             audio::Mixer& mixer, int voiceCount)
    : session_(session), skin_(skin), bank_(bank), mixer_(mixer) {
    for (int i = 0; i < voiceCount; ++i) voices_.push_back(std::make_unique<audio::SoundEffect>(mixer_));
}

GameplayAudio::~GameplayAudio() { stopAll(); }

void GameplayAudio::stopAll() {
    for (auto& v : voices_) v->stop();
    for (auto& [id, loop] : loops_) {
        if (loop.slide) loop.slide->stop();
        if (loop.whistle) loop.whistle->stop();
        if (loop.spin) loop.spin->stop();
    }
    loops_.clear();
}

size_t GameplayAudio::playingLoopCount() const {
    size_t n = 0;
    for (const auto& [id, loop] : loops_)
        for (const auto* voice : {loop.slide.get(), loop.whistle.get(), loop.spin.get()})
            if (voice && voice->isPlaying()) ++n;
    return n;
}

float GameplayAudio::hitSoundVolume() const {
    // ModMuted.volumeAt(combo) when it affects hit sounds.
    const Mod* muted = session_.statistics().mods.find(ModId::Muted);
    if (!muted || !muted->affectsHitSounds) return 1.f;
    return mutedVolume();
}

float GameplayAudio::musicVolume() const { return mutedVolume(); }

float GameplayAudio::mutedVolume() const {
    const Mod* muted = session_.statistics().mods.find(ModId::Muted);
    if (!muted) return 1.f;
    const float v = std::clamp(static_cast<float>(session_.statistics().getCombo()) /
                                   std::max(1.f, static_cast<float>(muted->muteComboCount)),
                               0.f, 1.f);
    return muted->inverseMuting ? v : 1.f - v;
}

float GameplayAudio::sampleFrequency() const {
    return session_.playableBeatmap().general.samplesMatchPlaybackRate ? session_.speedMultiplier() : 1.f;
}

std::pair<GameplaySoundBank::Sound, std::string> GameplayAudio::resolve(const HitSampleInfo& sample) const {
    for (const std::string& name : sample.lookupNames()) {
        GameplaySoundBank::Sound s = sample.useBeatmapSample() ? bank_.customSound(name) : bank_.sound(name);
        if (s) return {s, name};
    }
    return {nullptr, {}};
}

void GameplayAudio::playOne(const GameplaySoundBank::Sound& sound, const std::string& name, float volume, float frequency) {
    if (!sound) return;
    audio::SoundEffect& v = *voices_[nextVoice_];
    nextVoice_ = (nextVoice_ + 1) % voices_.size();
    v.prepare(sound);
    v.setFrequency(frequency);
    v.play(volume);
    // Memory: the log is for tests; keep it bounded over a long play.
    if (playedLog.size() >= 4096) playedLog.erase(playedLog.begin(), playedLog.begin() + 2048);
    playedLog.push_back(name);
}

void GameplayAudio::playSamples(const std::vector<HitSampleInfo>& samples) {
    const float volume = hitSoundVolume();
    for (const HitSampleInfo& sample : samples) {
        // Layered samples are skipped when the skin turns layered hit sounds off.
        if (!skin_.layeredHitSounds.currentValue && sample.isBank() && sample.isLayered) continue;
        auto [sound, name] = resolve(sample);
        // getFinalVolume: volume x max(0.05, sample volume / 100).
        playOne(sound, name, volume * std::max(0.05f, static_cast<float>(sample.volume) / 100.f), sampleFrequency());
    }
}

void GameplayAudio::playNamed(const std::string& name) {
    playOne(bank_.customSound(name), name, 1.f);
}

const HitSampleInfo* GameplayAudio::auxiliary(const HitObject& h, const char* bankName, float elapsedSeconds) const {
    for (const SequenceHitSampleInfo& seq : h.auxiliarySamples) {
        if (seq.isEmpty()) continue;
        const HitSampleInfo& first = seq.samples.front().second;
        if (!first.isBank() || first.name != bankName) continue;
        const double elapsed = h.startTime + static_cast<double>(elapsedSeconds);
        size_t index = 0;
        while (index + 1 < seq.samples.size() && elapsed >= seq.samples[index + 1].first) ++index;
        return &seq.samples[index].second;
    }
    return nullptr;
}

void GameplayAudio::onJudgement(const JudgementEvent& e) {
    const Beatmap& beatmap = session_.playableBeatmap();
    if (e.objectId < 0 || static_cast<size_t>(e.objectId) >= beatmap.hitObjects.size()) return;
    const HitObject& h = beatmap.hitObjects[static_cast<size_t>(e.objectId)];
    using K = JudgementEvent::Kind;

    const int before = comboBefore_;
    comboBefore_ = session_.statistics().getCombo();
    const bool miss = (e.kind == K::NestedMiss) || (e.score == 0 && (e.kind == K::Circle || e.kind == K::SliderEnd || e.kind == K::Spinner));
    if (miss && before > 30) playNamed("combobreak");  // registerHit / onSliderHit with combo > 30

    const Slider* slider = h.kind() == HitObjectKind::Slider ? static_cast<const Slider*>(&h) : nullptr;
    // GameplaySlider.playCurrentNestedObjectHitSound: the nested objects sound in order.
    auto nested = [&](bool play) {
        if (!slider) return;
        int& index = nestedIndex_[e.objectId];
        const auto& objects = slider->nestedHitObjects();
        if (play && index >= 0 && static_cast<size_t>(index) < objects.size()) playSamples(objects[static_cast<size_t>(index)]->samples);
        ++index;
    };

    switch (e.kind) {
        case K::Circle:
            if (e.score > 0) playSamples(h.samples);
            break;
        case K::SliderHead:
        case K::SliderTick:
        case K::SliderRepeat:
            nested(true);
            break;
        case K::NestedMiss:
            nested(false);
            break;
        case K::SliderEnd:
            // onSpanFinish sounds the tail when the slider is tracked at its end.
            if (slider && e.comboAwarded && e.score > 0 && !slider->nestedHitObjects().empty())
                playSamples(slider->nestedHitObjects().back()->samples);
            nestedIndex_.erase(e.objectId);
            break;
        case K::Spinner:
            if (e.score > 0) playSamples(h.samples);  // playAndFreeHitSamples
            break;
        case K::SpinnerBonus: {
            const float elapsed = std::max(0.f, e.time - static_cast<float>(h.startTime / 1000));
            if (const HitSampleInfo* bonus = auxiliary(h, "spinnerbonus", elapsed)) {
                auto [sound, name] = resolve(*bonus);
                playOne(sound, name, hitSoundVolume() * std::max(0.05f, bonus->volume / 100.f), sampleFrequency());
            }
            break;
        }
    }
}

void GameplayAudio::setMetronomeSwitch(int value) {
    // GameScene: (switch 1 and Nightcore) or (Muted with its metronome) or switch 2.
    const ModSet& mods = session_.statistics().mods;
    const Mod* muted = mods.find(ModId::Muted);
    metronome_ = (value == 1 && mods.has(ModId::NightCore)) || (muted && muted->enableMetronome) || value == 2;
    lastBeatIndex_ = -1;
}

// Metronome.update: two ticks per beat from the active timing point; every 8 bars a kick and a
// finish, a kick on each bar's first tick, a clap on the third, hats in between.
void GameplayAudio::updateMetronome(float t) {
    const auto& timing = session_.playableBeatmap().controlPoints.timing;
    const double ms = static_cast<double>(t) * 1000.0;
    const TimingControlPoint& tp = !timing.controlPoints.empty() && ms < timing.controlPoints.front().time
                                       ? timing.controlPoints.front()
                                       : timing.controlPointAt(ms);
    const float playSeconds = t - static_cast<float>(tp.time / 1000);
    if (playSeconds <= 0 || tp.msPerBeat <= 0) return;
    const int beatIndex = static_cast<int>(playSeconds * 2 / static_cast<float>(tp.msPerBeat / 1000));
    if (beatIndex < 0 || beatIndex == lastBeatIndex_) return;
    lastBeatIndex_ = beatIndex;
    const float volume = session_.statistics().mods.has(ModId::Muted) ? 1.f - mutedVolume() : 1.f;
    auto tick = [&](const char* name) { playOne(bank_.sound(name), name, volume); };
    const int signature = std::max(1, tp.timeSignature);
    const int beatInBar = beatIndex % signature;
    if (beatIndex % (8 * signature) == 0) {
        tick("nightcore-kick");
        if (beatIndex > 0) tick("nightcore-finish");
    } else if (beatInBar % 4 == 0) {
        tick("nightcore-kick");
    } else if (beatInBar % 4 == 2) {
        tick("nightcore-clap");
    } else {
        tick("nightcore-hat");
    }
}

void GameplayAudio::update() {
    const float t = session_.currentTime();
    lastTime_ = t;
    if (metronome_) updateMetronome(t);
    const float volume = hitSoundVolume();

    // ComboBurst's vocals: "comboburst", then "comboburst-0".."-9" in turn, at volume 0.8, at combos 30,
    // 60, 100, 200, ...; a combo break starts over at 30.
    if (comboBurst) {
        const int combo = session_.statistics().getCombo();
        if (combo == 0) {
            comboBurstNext_ = 30;
        } else if (combo >= comboBurstNext_) {
            std::vector<GameplaySoundBank::Sound> vocals;
            std::vector<std::string> names;
            if (auto s = bank_.sound("comboburst")) vocals.push_back(s), names.push_back("comboburst");
            for (int i = 0; i < 10; ++i)
                if (auto s = bank_.sound("comboburst-" + std::to_string(i))) vocals.push_back(s), names.push_back("comboburst-" + std::to_string(i));
            if (!vocals.empty()) {
                const size_t k = comboBurstSound_ % vocals.size();
                playOne(vocals[k], names[k], 0.8f * (volume > 0 ? 1.f : 0.f), 1.f);
                comboBurstSound_ = (k + 1) % vocals.size();
            }
            comboBurstNext_ = comboBurstNext_ == 30 ? 60 : comboBurstNext_ == 60 ? 100 : comboBurstNext_ + 100;
        }
    }
    for (auto& [id, loop] : loops_) loop.seen = false;

    for (const ObjectView& v : session_.objectViews()) {
        if (!v.object || v.done) continue;
        const HitObject& h = *v.object;
        const float hitTime = static_cast<float>(h.startTime / 1000);
        if (t < hitTime) continue;
        Loop& loop = loops_[v.id];
        loop.seen = true;
        const float elapsed = t - hitTime;

        auto ensure = [&](std::unique_ptr<audio::SoundEffect>& voice, const char* name) -> audio::SoundEffect* {
            const HitSampleInfo* sample = auxiliary(h, name, elapsed);
            if (!sample) return nullptr;
            auto [sound, resolved] = resolve(*sample);
            if (!sound) return nullptr;
            if (!voice) {
                voice = std::make_unique<audio::SoundEffect>(mixer_);
                voice->prepare(sound);
                voice->setLooping(true);
            }
            voice->setVolume(volume * std::max(0.05f, sample->volume / 100.f));
            return voice.get();
        };

        if (h.kind() == HitObjectKind::Slider) {
            // Slide and whistle loop while the slider is tracked (updateFollowCircleTrackingState).
            if (v.tracking && !loop.playing) {
                for (auto* voice : {ensure(loop.slide, "sliderslide"), ensure(loop.whistle, "sliderwhistle")})
                    if (voice) {
                        voice->setFrequency(sampleFrequency());
                        voice->play(volume);
                    }
                loop.playing = true;
            } else if (!v.tracking && loop.playing) {
                if (loop.slide) loop.slide->stop();
                if (loop.whistle) loop.whistle->stop();
                loop.playing = false;
            }
        } else if (h.kind() == HitObjectKind::Spinner) {
            // The spin loop plays while the spinner turns, its frequency rising with the fill
            // (min(100000, 20000 + 40000 x fill) / 44100 when the skin modulates it).
            // "Turning" holds for 0.1 s after the last change: an update can see no new input (catch-up
            // updates, a frame without a new touch sample), and stopping there restarted the loop from its
            // start every frame.
            const float now = session_.currentTime();
            if (v.rotations != loop.lastRotations) loop.lastTurnTime = now;
            loop.lastRotations = v.rotations;
            const bool turning = now - loop.lastTurnTime < 0.1f && now >= loop.lastTurnTime;
            if (turning) {
                if (audio::SoundEffect* spin = ensure(loop.spin, "spinnerspin")) {
                    float frequency = 1.f;
                    if (skin_.spinnerFrequencyModulate.currentValue) {
                        frequency = std::min(100000.f, 20000.f + 40000.f * v.fill) / 44100.f;
                        if (session_.playableBeatmap().general.samplesMatchPlaybackRate) frequency *= session_.speedMultiplier();
                    } else {
                        frequency = sampleFrequency();
                    }
                    spin->setFrequency(frequency);
                    if (!spin->isPlaying()) spin->play(volume);
                }
            } else if (loop.spin) {
                loop.spin->stop();
            }
        }
    }
    // Objects that ended or left: stop their loops.
    for (auto it = loops_.begin(); it != loops_.end();) {
        if (it->second.seen) {
            ++it;
            continue;
        }
        if (it->second.slide) it->second.slide->stop();
        if (it->second.whistle) it->second.whistle->stop();
        if (it->second.spin) it->second.spin->stop();
        it = loops_.erase(it);
    }

    // BreakAnimator: "sectionpass"/"sectionfail" halfway through breaks longer than 3 s.
    const bool inBreak = session_.inBreak();
    if (inBreak && !wasInBreak_) {
        breakStart_ = t;
        breakLength_ = 0;
        for (const BreakPeriod& p : session_.playableBeatmap().events.breaks)
            if (p.startTime / 1000 <= t + 1e-3f) breakLength_ = p.duration() / 1000;
        breakPass_ = session_.statistics().getHp() > 0.5f;
        sectionPlayed_ = false;
    }
    wasInBreak_ = inBreak;
    if (inBreak && !sectionPlayed_ && breakLength_ > 3 && t - breakStart_ > (breakLength_ - 1) / 2) {
        playNamed(breakPass_ ? "sectionpass" : "sectionfail");
        sectionPlayed_ = true;
    }
}

} // namespace odv::game
