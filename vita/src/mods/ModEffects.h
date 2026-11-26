#pragma once
// Behaviour of the mods that change beatmaps, i.e. the Kotlin interfaces
// IModApplicableToDifficulty(WithMods), IModApplicableToHitObject(WithMods) and
// IModApplicableToBeatmap, plus BeatmapDifficulty.applyMods and
// ScoreMultiplierCalculator.

#include "beatmaps/Constants.h"
#include "mods/ModSet.h"

namespace odv {

class Beatmap;
class HitObject;
struct BeatmapDifficulty;

namespace mod_effects {

// One mod's difficulty change. `context` is what Kotlin passes alongside: the
// adjustment mods for IModApplicableToDifficulty (EZ, HR, SC), or all mods for
// IModApplicableToDifficultyWithMods (RE, DA). No-op for other mods.
void applyToDifficulty(const Mod& mod, GameMode mode, BeatmapDifficulty& difficulty, const ModSet& context);

// One mod's per-object change (HR, MR, PR; DA with RV6). `mods` is the full set.
void applyToHitObject(const Mod& mod, GameMode mode, HitObject& hitObject, const ModSet& mods);

// One mod's beatmap-wide change (RV6, HD, TC, FR, WU, WD).
void applyToBeatmap(const Mod& mod, Beatmap& beatmap);

// BeatmapDifficulty.applyMods (utils/Mods.kt).
void applyMods(BeatmapDifficulty& difficulty, GameMode mode, const ModSet& mods, bool withRateChange = false);

// ScoreMultiplierCalculator(difficulty).calculateFor(mods). `difficulty` may be
// null (then Precise uses its fixed 1.06 and DA contributes 1).
double scoreMultiplier(const ModSet& mods, const BeatmapDifficulty* difficulty);

} // namespace mod_effects
} // namespace odv
