#include "mods/ModSet.h"

#include <algorithm>
#include <cstdio>
#include <limits>

#include "difficulty/DifficultyUtils.h"
#include "math/KotlinCompat.h"

namespace odv {

Mod Mod::make(ModId id) {
    Mod m{id};
    switch (id) {
        case ModId::DoubleTime:
        case ModId::NightCore: m.trackRateMultiplier = 1.5f; break;
        case ModId::OldNightCore: m.trackRateMultiplier = 44.1f * 1.5f / 48; break;
        case ModId::HalfTime: m.trackRateMultiplier = 0.75f; break;
        case ModId::WindUp:
            m.initialRate = 1.f;
            m.finalRate = 1.5f;
            break;
        case ModId::WindDown:
            m.initialRate = 1.f;
            m.finalRate = 0.75f;
            break;
        default: break;
    }
    return m;
}

Mod Mod::customSpeed(float rate) {
    Mod m{ModId::CustomSpeed};
    m.setTrackRateMultiplier(rate);
    return m;
}

Mod Mod::difficultyAdjust(std::optional<float> cs, std::optional<float> ar, std::optional<float> od, std::optional<float> hp) {
    Mod m{ModId::DifficultyAdjust};
    m.setDifficulty(cs, ar, od, hp);
    return m;
}

const char* Mod::acronym() const {
    switch (id) {
        case ModId::Easy: return "EZ";
        case ModId::NoFail: return "NF";
        case ModId::HalfTime: return "HT";
        case ModId::ReallyEasy: return "RE";
        case ModId::HardRock: return "HR";
        case ModId::SuddenDeath: return "SD";
        case ModId::Perfect: return "PF";
        case ModId::DoubleTime: return "DT";
        case ModId::NightCore: return "NC";
        case ModId::OldNightCore: return "NC";  // ModOldNightCore inherits NC's acronym
        case ModId::Hidden: return "HD";
        case ModId::Flashlight: return "FL";
        case ModId::Precise: return "PR";
        case ModId::Traceable: return "TC";
        case ModId::Relax: return "RX";
        case ModId::Autopilot: return "AP";
        case ModId::Autoplay: return "AT";
        case ModId::CustomSpeed: return "CS";
        case ModId::DifficultyAdjust: return "DA";
        case ModId::Mirror: return "MR";
        case ModId::SmallCircle: return "SC";
        case ModId::ReplayV6: return "RV6";
        case ModId::WindUp: return "WU";
        case ModId::WindDown: return "WD";
        case ModId::FreezeFrame: return "FR";
        case ModId::Random: return "RD";
        case ModId::ApproachDifferent: return "AD";
        case ModId::ScoreV2: return "V2";
        case ModId::Synesthesia: return "SY";
        case ModId::Muted: return "MU";
    }
    return "";
}

std::string Mod::toString() const {
    char buf[128];
    std::string extra;

    switch (id) {
        case ModId::CustomSpeed:
            std::snprintf(buf, sizeof(buf), "%.2fx", trackRateMultiplier);
            extra = buf;
            break;
        case ModId::DifficultyAdjust: {
            auto add = [&](const char* label, const std::optional<float>& v) {
                if (!v) return;
                std::snprintf(buf, sizeof(buf), "%s%.1f", label, *v);
                if (!extra.empty()) extra += ", ";
                extra += buf;
            };
            add("CS", cs);
            add("AR", ar);
            add("OD", od);
            add("HP", hp);
            break;
        }
        case ModId::Mirror:
            if (reflection == MirrorType::Horizontal || reflection == MirrorType::Both) extra += "\xE2\x86\x94";  // ↔
            if (reflection == MirrorType::Both) extra += ", ";
            if (reflection == MirrorType::Vertical || reflection == MirrorType::Both) extra += "\xE2\x86\x95";  // ↕
            break;
        case ModId::WindUp:
        case ModId::WindDown:
            std::snprintf(buf, sizeof(buf), "%.2fx - %.2fx", initialRate, finalRate);
            extra = buf;
            break;
        default: break;
    }

    std::string s = acronym();
    if (!extra.empty()) s += " (" + extra + ")";
    return s;
}

float Mod::applyToRate(double time, float rate) const {
    if (isRateAdjust()) return rate * trackRateMultiplier;
    if (isTimeRamp()) {
        // ModTimeRamp.applyToRate
        const double amount = (time - initialRateTime) / std::max(1.0, finalRateTime - initialRateTime);
        const float t = kt::coerceIn(static_cast<float>(amount), 0.f, 1.f);
        return rate * (initialRate + (finalRate - initialRate) * t);
    }
    return rate;
}

// setInitialRate / setFinalRate and the other setters are in ModSettings.cpp.

namespace {
bool daFullySet(const Mod& da) { return da.cs && da.ar && da.od && da.hp; }
bool isNightCoreFamily(ModId id) { return id == ModId::NightCore || id == ModId::OldNightCore; }
} // namespace

bool Mod::isCompatibleWith(const Mod& o) const {
    const ModId a = id;
    const ModId b = o.id;

    switch (a) {
        case ModId::Easy:
        case ModId::HardRock:
            if (b == ModId::DifficultyAdjust) return !daFullySet(o);
            if (a == ModId::Easy) return b != ModId::HardRock;
            return b != ModId::Easy && b != ModId::Mirror;
        case ModId::ReallyEasy:
            if (b == ModId::DifficultyAdjust) return !daFullySet(o);
            return true;
        case ModId::SmallCircle:
            if (b == ModId::DifficultyAdjust) return !o.cs.has_value();
            return true;
        case ModId::DifficultyAdjust:
            if (b == ModId::SmallCircle && cs) return false;
            if (daFullySet(*this)) return b != ModId::Easy && b != ModId::HardRock && b != ModId::ReallyEasy;
            return true;
        case ModId::Mirror: return b != ModId::HardRock;
        case ModId::DoubleTime: return !isNightCoreFamily(b) && b != ModId::HalfTime;
        case ModId::HalfTime: return b != ModId::DoubleTime && !isNightCoreFamily(b);
        case ModId::NightCore:
        case ModId::OldNightCore: return b != ModId::DoubleTime && b != ModId::HalfTime;
        case ModId::WindUp:
        case ModId::WindDown: return b != ModId::WindUp && b != ModId::WindDown;
        case ModId::FreezeFrame: return b != ModId::ApproachDifferent && b != ModId::Hidden;
        case ModId::Hidden: return b != ModId::ApproachDifferent && b != ModId::Traceable && b != ModId::FreezeFrame;
        case ModId::Traceable: return b != ModId::Hidden;
        case ModId::ApproachDifferent: return b != ModId::Hidden && b != ModId::FreezeFrame;
        case ModId::Autopilot: return b != ModId::Relax && b != ModId::Autoplay && b != ModId::NoFail;
        case ModId::Autoplay:
            return b != ModId::Relax && b != ModId::Autopilot && b != ModId::Perfect && b != ModId::SuddenDeath;
        case ModId::Relax: return b != ModId::Autoplay && b != ModId::NoFail && b != ModId::Autopilot;
        case ModId::NoFail:
            return b != ModId::Perfect && b != ModId::SuddenDeath && b != ModId::Autopilot && b != ModId::Relax;
        case ModId::SuddenDeath:
        case ModId::Perfect: {
            const ModId other = a == ModId::SuddenDeath ? ModId::Perfect : ModId::SuddenDeath;
            return b != ModId::NoFail && b != other && b != ModId::Autoplay;
        }
        default: return true;
    }
}

// ---------------------------------------------------------------------------

void ModSet::add(const Mod& m) {
    mods_.erase(std::remove_if(mods_.begin(), mods_.end(),
                               [&](const Mod& e) { return e.id == m.id || !m.isCompatibleWith(e) || !e.isCompatibleWith(m); }),
                mods_.end());
    auto pos = std::lower_bound(mods_.begin(), mods_.end(), m, [](const Mod& x, const Mod& y) { return x.id < y.id; });
    mods_.insert(pos, m);
}

void ModSet::remove(ModId id) {
    mods_.erase(std::remove_if(mods_.begin(), mods_.end(), [id](const Mod& m) { return m.id == id; }), mods_.end());
}

const Mod* ModSet::find(ModId id) const {
    for (const auto& m : mods_)
        if (m.id == id) return &m;
    return nullptr;
}

Mod* ModSet::find(ModId id) {
    for (auto& m : mods_)
        if (m.id == id) return &m;
    return nullptr;
}

float ModSet::rate(double time) const {
    float r = 1.f;
    for (const auto& m : mods_) r = m.applyToRate(time, r);
    return r;
}

float ModSet::rateForDifficulty() const { return rate(std::numeric_limits<double>::infinity()); }

const Mod* ModSet::firstUnsupported() const {
    for (const auto& m : mods_)
        if (m.id == ModId::Random) return &m;
    return nullptr;
}

} // namespace odv
