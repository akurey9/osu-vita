#include "data/BeatmapProperties.h"

#include <algorithm>

#include "utils/Json.h"

namespace odv::data {

BeatmapOptions BeatmapProperties::get(const std::string& setDirectory) const {
    auto it = options_.find(setDirectory);
    return it == options_.end() ? BeatmapOptions{} : it->second;
}

void BeatmapProperties::set(const std::string& setDirectory, BeatmapOptions options) {
    options.offset = std::clamp(options.offset, kMinOffset, kMaxOffset);
    if (options.isDefault()) options_.erase(setDirectory);
    else options_[setDirectory] = options;
}

std::string BeatmapProperties::serialize() const {
    json::Value root = json::Value::object();
    root.set("version", json::Value::number("1"));
    json::Value list = json::Value::array();
    for (const auto& [dir, o] : options_) {
        json::Value row = json::Value::object();
        row.set("setDirectory", json::Value::string(dir));
        row.set("isFavorite", json::Value::boolean(o.favorite));
        row.set("offset", json::Value::number(std::to_string(o.offset)));
        list.items.push_back(std::move(row));
    }
    root.set("options", std::move(list));
    return json::write(root);
}

void BeatmapProperties::parse(const std::string& text) {
    options_.clear();
    const json::Value root = json::parse(text);
    const json::Value* list = root.get("options");
    if (!list || !list->isArray()) return;
    for (const json::Value& row : list->items) {
        if (!row.isObject()) continue;
        const json::Value* dir = row.get("setDirectory");
        if (!dir || !dir->isPrimitive() || dir->isNull()) continue;
        BeatmapOptions o;
        if (const json::Value* f = row.get("isFavorite")) o.favorite = f->booleanOrNull().value_or(false);
        if (const json::Value* off = row.get("offset")) o.offset = off->intOrNull().value_or(0);
        set(dir->content(), o);
    }
}

bool BeatmapProperties::load(IFileSystem& fs, const std::string& path) {
    auto bytes = readWholeFile(fs, path.c_str());
    if (!bytes) return false;
    try {
        parse(std::string(bytes->begin(), bytes->end()));
        return true;
    } catch (const std::exception&) {
        options_.clear();  // a damaged file: start over rather than fail
        return false;
    }
}

bool BeatmapProperties::save(IFileSystem& fs, const std::string& path) const {
    const std::string text = serialize();
    const std::string tmp = path + ".tmp";
    if (writeWholeFile(fs, tmp.c_str(), std::vector<uint8_t>(text.begin(), text.end())) != Status::Ok) return false;
    fs.remove(path.c_str());
    return fs.rename(tmp.c_str(), path.c_str()) == Status::Ok;
}

} // namespace odv::data
