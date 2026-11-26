#pragma once
// Local player profiles (osu!vita): each has a name, a picture and its own scores, so several people
// can share one Vita and each keeps their progress. The picture is a file in the "Profile Pictures"
// folder (filled from the game itself or over FTP).
//
// profiles.json: {"version":1,"active":<id>,"profiles":[{"id":0,"name":"...","picture":"..."}, ...]}.
// Profile 0 keeps the scores file osu!vita always had (scores.json), so nothing is lost when profiles
// arrive; every other profile has profiles/<id>/scores.json.
//
// Statistics (the main menu's panel, like upstream's online panel): each beatmap counts once, by its
// best pp; the total is the sum of pp_i * 0.95^i over those, best first, and the accuracy is weighted
// the same way.

#include <optional>
#include <string>
#include <vector>

#include "data/ScoreDatabase.h"
#include "odv/platform/IFileSystem.h"

namespace odv::data {

constexpr const char* kProfilesFile = "ux0:data/osudroid/profiles.json";
constexpr const char* kProfilePictures = "ux0:data/osudroid/Profile Pictures/";

struct Profile {
    int id = 0;
    std::string name;
    std::string picture;  // file name in the Profile Pictures folder; empty: none
};

struct ProfileStats {
    double pp = 0;        // weighted total
    double accuracy = 0;  // weighted, 0..1 (1 when there are no scores)
    int plays = 0;        // every saved score
    int beatmaps = 0;     // distinct beatmaps played
    int64_t totalScore = 0;
};
// `scores`: one profile's scores.
ProfileStats computeProfileStats(const std::vector<ScoreInfo>& scores);

class ProfileStore {
public:
    static constexpr size_t kMaxProfiles = 16;
    static constexpr size_t kMaxNameLength = 20;

    ProfileStore();  // one profile (id 0)
    bool load(IFileSystem& fs, const std::string& path = kProfilesFile);
    bool save(IFileSystem& fs, const std::string& path = kProfilesFile) const;
    std::string serialize() const;
    void parse(const std::string& text);  // throws json::ParseError

    const std::vector<Profile>& profiles() const { return profiles_; }
    const Profile& active() const;
    int activeId() const { return activeId_; }
    bool setActive(int id);
    const Profile* find(int id) const;

    // A new profile (not made active); nullopt when there are kMaxProfiles already.
    std::optional<int> add(const std::string& name);
    // The last profile cannot be removed; removing the active one activates the first other.
    bool remove(int id);
    bool rename(int id, const std::string& name);
    bool setPicture(int id, const std::string& picture);

    // Where a profile's scores live.
    static std::string scoresPath(int id);
    static std::string cleanName(const std::string& name);  // trimmed, at most kMaxNameLength, "Player" if empty

private:
    std::vector<Profile> profiles_;
    int activeId_ = 0;
    Profile* findMutable(int id);
};

} // namespace odv::data
