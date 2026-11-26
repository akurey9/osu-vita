#include "data/Profiles.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "utils/Json.h"

namespace odv::data {

ProfileStats computeProfileStats(const std::vector<ScoreInfo>& scores) {
    ProfileStats st;
    st.plays = static_cast<int>(scores.size());
    // Each beatmap's best score: by pp when known, else by score.
    std::map<std::string, const ScoreInfo*> best;
    for (const ScoreInfo& s : scores) {
        st.totalScore += s.score;
        const ScoreInfo*& b = best[s.beatmapMD5];
        if (!b) {
            b = &s;
            continue;
        }
        const double pa = s.pp.value_or(-1), pb = b->pp.value_or(-1);
        if (pa > pb || (pa == pb && s.score > b->score)) b = &s;
    }
    st.beatmaps = static_cast<int>(best.size());
    std::vector<const ScoreInfo*> top;
    top.reserve(best.size());
    for (const auto& [md5, s] : best) top.push_back(s);
    std::stable_sort(top.begin(), top.end(), [](const ScoreInfo* a, const ScoreInfo* b) {
        const double pa = a->pp.value_or(0), pb = b->pp.value_or(0);
        if (pa != pb) return pa > pb;
        return a->accuracy() > b->accuracy();
    });
    double weight = 1, accSum = 0, weightSum = 0;
    for (const ScoreInfo* s : top) {
        st.pp += s->pp.value_or(0) * weight;
        accSum += s->accuracy() * weight;
        weightSum += weight;
        weight *= 0.95;
    }
    st.accuracy = weightSum > 0 ? accSum / weightSum : 1.0;
    return st;
}

ProfileStore::ProfileStore() { profiles_.push_back(Profile{0, "Player", ""}); }

std::string ProfileStore::cleanName(const std::string& name) {
    size_t a = 0, b = name.size();
    while (a < b && static_cast<unsigned char>(name[a]) <= ' ') ++a;
    while (b > a && static_cast<unsigned char>(name[b - 1]) <= ' ') --b;
    std::string out = name.substr(a, b - a);
    if (out.size() > kMaxNameLength) {
        size_t cut = kMaxNameLength;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;  // whole UTF-8 characters
        out.resize(cut);
    }
    return out.empty() ? "Player" : out;
}

std::string ProfileStore::scoresPath(int id) {
    if (id == 0) return paths::kScores;
    return std::string(paths::kRoot) + "profiles/" + std::to_string(id) + "/scores.json";
}

const Profile& ProfileStore::active() const {
    if (const Profile* p = find(activeId_)) return *p;
    return profiles_.front();
}

const Profile* ProfileStore::find(int id) const {
    for (const Profile& p : profiles_)
        if (p.id == id) return &p;
    return nullptr;
}

Profile* ProfileStore::findMutable(int id) {
    for (Profile& p : profiles_)
        if (p.id == id) return &p;
    return nullptr;
}

bool ProfileStore::setActive(int id) {
    if (!find(id)) return false;
    activeId_ = id;
    return true;
}

std::optional<int> ProfileStore::add(const std::string& name) {
    if (profiles_.size() >= kMaxProfiles) return std::nullopt;
    int id = 0;
    for (const Profile& p : profiles_) id = std::max(id, p.id);
    ++id;
    profiles_.push_back(Profile{id, cleanName(name), ""});
    return id;
}

bool ProfileStore::remove(int id) {
    if (profiles_.size() <= 1) return false;
    const auto it = std::find_if(profiles_.begin(), profiles_.end(), [id](const Profile& p) { return p.id == id; });
    if (it == profiles_.end()) return false;
    profiles_.erase(it);
    if (activeId_ == id) activeId_ = profiles_.front().id;
    return true;
}

bool ProfileStore::rename(int id, const std::string& name) {
    Profile* p = findMutable(id);
    if (!p) return false;
    p->name = cleanName(name);
    return true;
}

bool ProfileStore::setPicture(int id, const std::string& picture) {
    Profile* p = findMutable(id);
    if (!p) return false;
    // A file name only: never a path out of the folder.
    if (picture.find('/') != std::string::npos || picture.find('\\') != std::string::npos || picture == "." || picture == "..")
        return false;
    p->picture = picture;
    return true;
}

std::string ProfileStore::serialize() const {
    json::Value root = json::Value::object();
    root.set("version", json::Value::number("1"));
    root.set("active", json::Value::number(std::to_string(activeId_)));
    json::Value list = json::Value::array();
    for (const Profile& p : profiles_) {
        json::Value row = json::Value::object();
        row.set("id", json::Value::number(std::to_string(p.id)));
        row.set("name", json::Value::string(p.name));
        row.set("picture", json::Value::string(p.picture));
        list.items.push_back(std::move(row));
    }
    root.set("profiles", std::move(list));
    return json::write(root);
}

void ProfileStore::parse(const std::string& text) {
    const json::Value root = json::parse(text);
    std::vector<Profile> loaded;
    if (const json::Value* list = root.get("profiles"); list && list->isArray()) {
        for (const json::Value& row : list->items) {
            if (!row.isObject()) continue;
            const json::Value* id = row.get("id");
            if (!id || !id->isPrimitive()) continue;
            const auto idValue = id->intOrNull();
            if (!idValue || *idValue < 0) continue;
            bool duplicate = false;
            for (const Profile& p : loaded) duplicate = duplicate || p.id == *idValue;
            if (duplicate) continue;
            Profile p;
            p.id = *idValue;
            if (const json::Value* n = row.get("name"); n && n->type == json::Value::Type::String) p.name = n->text;
            p.name = cleanName(p.name);
            if (const json::Value* pic = row.get("picture"); pic && pic->type == json::Value::Type::String) p.picture = pic->text;
            if (p.picture.find('/') != std::string::npos || p.picture.find('\\') != std::string::npos) p.picture.clear();
            loaded.push_back(std::move(p));
            if (loaded.size() >= kMaxProfiles) break;
        }
    }
    if (loaded.empty()) loaded.push_back(Profile{0, "Player", ""});
    profiles_ = std::move(loaded);
    activeId_ = profiles_.front().id;
    if (const json::Value* a = root.get("active"); a && a->isPrimitive())
        if (auto v = a->intOrNull(); v && find(*v)) activeId_ = *v;
}

bool ProfileStore::load(IFileSystem& fs, const std::string& path) {
    auto bytes = readWholeFile(fs, path.c_str());
    if (!bytes) return false;
    try {
        parse(std::string(bytes->begin(), bytes->end()));
        return true;
    } catch (const std::exception&) {
        *this = ProfileStore{};
        return false;
    }
}

bool ProfileStore::save(IFileSystem& fs, const std::string& path) const {
    const std::string text = serialize();
    const std::string tmp = path + ".tmp";
    if (writeWholeFile(fs, tmp.c_str(), std::vector<uint8_t>(text.begin(), text.end())) != Status::Ok) return false;
    fs.remove(path.c_str());
    return fs.rename(tmp.c_str(), path.c_str()) == Status::Ok;
}

} // namespace odv::data
