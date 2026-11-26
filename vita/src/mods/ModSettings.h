#pragma once
// Ports of the mod settings framework (com.osudroid.mods.settings), APIMod JSON
// serialisation (utils/Mods.kt serialize/deserializeMods, Mod.toAPIMod,
// APIMod.toMod) and LegacyModConverter.
//
// JSON compatibility notes:
//  - Mods are written in ModId order. Kotlin writes them in ModHashMap
//    iteration order, which is not stable (see ModSet.h); readers do not care.
//  - Settings are written in Kotlin's ModSetting order (orderPosition, then
//    declaration). For settings without an orderPosition the order of
//    Kotlin's reflection (memberProperties, alphabetical in practice) is
//    assumed; it only matters for Muted, where inverseMuting must load before
//    muteComboCount, which alphabetical order gives.
//  - Old Night Core serialises as "NC" and therefore loads back as Night Core,
//    exactly as in Kotlin (ModOldNightCore is not in allModsInstances).
//  - Unknown acronyms are skipped (APIMod.toMod returns null). Unknown keys in
//    an APIMod object are ignored; kotlinx would reject them.

#include <optional>
#include <string>
#include <vector>

#include "beatmaps/Sections.h"
#include "mods/ModSet.h"
#include "utils/Json.h"

namespace odv {

namespace mod_settings {

// Acronym -> mod, as allModsClassesByAcronym.
std::optional<ModId> idFromAcronym(const std::string& acronym);

json::Value toAPIMod(const Mod& mod);
// APIMod.toMod: nullopt for an unknown acronym. Throws on malformed settings.
std::optional<Mod> fromAPIMod(const json::Value& apiMod);

// Iterable<Mod>.serialize(includeNonUserPlayable, includeIrrelevantMods).
std::string serialize(const ModSet& mods, bool includeNonUserPlayable = true, bool includeIrrelevantMods = false);
// deserializeMods. Throws json::ParseError or std::invalid_argument for malformed input.
ModSet deserialize(const std::string& str);

} // namespace mod_settings

namespace legacy_mods {

// ru.nsu.ccfit.zuev.osu.game.mods.GameMod, in declaration (ordinal) order.
enum class GameMod {
    NoFail, Auto, Easy, HardRock, Hidden, Traceable, Relax, Autopilot, DoubleTime, NightCore, HalfTime,
    SuddenDeath, Perfect, Flashlight, Precise, SmallCircle, ReallyEasy, ScoreV2,
};

// "MOD_NOFAIL" -> GameMod::NoFail.
std::optional<GameMod> gameModFromName(const std::string& name);

// LegacyModConverter.convert(mods, extraModString, difficulty). `mods` is
// iterated in ordinal order, as Java's EnumSet does. When `difficulty` is
// given, migratable mods (Small Circle) are migrated.
ModSet convert(const std::vector<GameMod>& mods, const std::string& extraModString,
               const BeatmapDifficulty* difficulty = nullptr);

// LegacyModConverter.convert(str, difficulty): "rhd|x1.25|AR9.0".
ModSet convert(const std::string& str, const BeatmapDifficulty* difficulty = nullptr);

// IMigratableMod.migrate for every migratable mod in `mods`
// (StatisticV2.migrateLegacyMods). Small Circle becomes Difficulty Adjust.
void migrate(ModSet& mods, const BeatmapDifficulty& originalDifficulty);

} // namespace legacy_mods

} // namespace odv
