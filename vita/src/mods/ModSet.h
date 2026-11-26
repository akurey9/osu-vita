#pragma once
// Mod model: a port of com.osudroid.mods.* (behaviour) and utils.ModHashMap
// (one mod per type, incompatible mods evicted on add).
//
// Each mod is an id plus its settings. Settings that Kotlin exposes through a
// ModSetting delegate must be changed through the setters below, which apply
// the same processing as Kotlin (clamp, snap to step, precision rounding and
// the WU/WD and MU cross-setting rules; see mods/ModSettings.cpp). JSON
// (APIMod) serialisation and LegacyModConverter live in mods/ModSettings.h.
//
// ORDER: Kotlin's ModHashMap is a ConcurrentHashMap keyed by java.lang.Class, so
// the order in which mods are applied follows JVM identity hashes and is not
// stable between runs. Only order-sensitive combinations are affected (for
// example EZ/HR combined with SC, whose CS changes don't commute). This port
// applies mods in ModId order, deterministically.

#include <optional>
#include <string>
#include <vector>

namespace odv {

class HitObject;

enum class ModId {
    // Order here is the (deterministic) application order.
    Easy, NoFail, HalfTime, ReallyEasy,
    HardRock, SuddenDeath, Perfect, DoubleTime, NightCore, OldNightCore, Hidden, Flashlight, Precise, Traceable,
    Relax, Autopilot, Autoplay,
    CustomSpeed, DifficultyAdjust, Mirror, SmallCircle, ReplayV6, WindUp, WindDown, FreezeFrame, Random,
    ApproachDifferent, ScoreV2, Synesthesia, Muted,
};

enum class MirrorType { Horizontal, Vertical, Both };

struct Mod {
    ModId id;

    // Rate adjust (DT/NC/ONC/HT/CS)
    float trackRateMultiplier = 1.f;
    // Hidden
    bool onlyFadeApproachCircles = false;
    // Flashlight
    float followDelay = 0.12f;
    float sizeMultiplier = 1.f;
    bool comboBasedSize = true;
    // Mirror
    MirrorType reflection = MirrorType::Horizontal;
    // Difficulty Adjust (null = keep beatmap value)
    std::optional<float> cs, ar, od, hp;
    // Wind Up / Wind Down
    float initialRate = 1.f;
    float finalRate = 1.f;
    // Approach Different
    float scale = 3.f;
    int style = 1;  // ModApproachDifferent.AnimationStyle ordinal (1 = Gravity, 0 = Linear)
    // Muted
    bool inverseMuting = false;
    bool enableMetronome = true;
    int muteComboCount = 100;
    bool affectsHitSounds = true;
    // Random
    std::optional<int> seed;
    float angleSharpness = 7.f;

    // Runtime state written while converting a beatmap (Kotlin mods are stateful too).
    mutable double initialRateTime = 0.0;  // time ramps
    mutable double finalRateTime = 0.0;
    mutable const HitObject* firstObject = nullptr;  // Hidden / Traceable

    static Mod make(ModId id);
    static Mod customSpeed(float rate);
    static Mod difficultyAdjust(std::optional<float> cs, std::optional<float> ar = std::nullopt,
                                std::optional<float> od = std::nullopt, std::optional<float> hp = std::nullopt);

    const char* acronym() const;
    std::string toString() const;  // "DT", "CS (1.25x)", "DA (CS4.0, AR9.0)", ...

    bool isRateAdjust() const {
        return id == ModId::DoubleTime || id == ModId::NightCore || id == ModId::OldNightCore || id == ModId::HalfTime ||
               id == ModId::CustomSpeed;
    }
    bool isTimeRamp() const { return id == ModId::WindUp || id == ModId::WindDown; }

    // IModApplicableToTrackRate.applyToRate
    float applyToRate(double time, float rate) const;

    // Wind Up / Wind Down setters keep initial < final (WU) or initial > final (WD).
    void setInitialRate(float v);
    void setFinalRate(float v);

    // Setters with Kotlin ModSetting processing (defined in ModSettings.cpp).
    void setTrackRateMultiplier(float v);  // Custom Speed only; DT/NC/HT have fixed rates
    void setFollowDelay(float v);
    void setSizeMultiplier(float v);
    void setDifficulty(std::optional<float> cs, std::optional<float> ar, std::optional<float> od,
                       std::optional<float> hp);
    void setScale(float v);
    void setInverseMuting(bool v);
    void setMuteComboCount(int v);
    void setSeed(std::optional<int> v);
    void setAngleSharpness(float v);

    // Mod.isRelevant / Mod.isUserPlayable.
    bool isRelevant() const;
    bool isUserPlayable() const { return id != ModId::ReplayV6; }

    bool isCompatibleWith(const Mod& other) const;
};

class ModSet {
public:
    ModSet() = default;
    ModSet(std::initializer_list<ModId> ids) {
        for (ModId id : ids) add(Mod::make(id));
    }
    ModSet(std::initializer_list<Mod> mods) {
        for (const Mod& m : mods) add(m);
    }

    // ModHashMap.put: replaces a mod of the same type and evicts any mod that is
    // incompatible in either direction.
    void add(const Mod& m);
    void remove(ModId id);

    bool has(ModId id) const { return find(id) != nullptr; }
    const Mod* find(ModId id) const;
    Mod* find(ModId id);
    bool empty() const { return mods_.empty(); }
    // Sorted by ModId (application order).
    const std::vector<Mod>& all() const { return mods_; }

    // Iterable<Mod>.calculateRate(time). Difficulty uses time = +infinity.
    float rate(double time = 0.0) const;
    float rateForDifficulty() const;

    // Mods not ported yet (ModRandom needs HitObjectGenerationUtils).
    const Mod* firstUnsupported() const;

private:
    std::vector<Mod> mods_;
};

} // namespace odv
