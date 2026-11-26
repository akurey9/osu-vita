#include "content/BeatmapImporter.h"

#include <algorithm>
#include <cctype>

#include "content/ZipArchive.h"

namespace odv::content {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string fileNameOf(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string parentOf(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string joinPath(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    return dir.back() == '/' ? dir + name : dir + "/" + name;
}

std::vector<DirEntry> list(IFileSystem& fs, const std::string& path) {
    std::vector<DirEntry> entries;
    fs.listDir(
        path.c_str(),
        [](const DirEntry& e, void* user) {
            static_cast<std::vector<DirEntry>*>(user)->push_back(e);
            return true;
        },
        &entries);
    return entries;
}

} // namespace

std::string beatmapsetFolderName(const std::string& archiveFileName) {
    std::string name = archiveFileName.size() >= 4 ? archiveFileName.substr(0, archiveFileName.size() - 4) : archiveFileName;
    // replaceAll("(?i) \\[no video]$", "")
    const std::string suffix = " [no video]";
    if (name.size() >= suffix.size() && lower(name.substr(name.size() - suffix.size())) == suffix)
        name.erase(name.size() - suffix.size());
    return name;
}

void removeRecursive(IFileSystem& fs, const std::string& path) {
    for (const DirEntry& e : list(fs, path)) {
        const std::string child = joinPath(path, e.name);
        if (e.isDir) removeRecursive(fs, child);
        else fs.remove(child.c_str());
    }
    fs.remove(path.c_str());
}

ImportResult importBeatmapset(IFileSystem& fs, const std::string& archivePath, const std::string& songsDir,
                              bool deleteArchive) {
    ImportResult result;
    const std::string archiveName = fileNameOf(archivePath);
    result.folder = beatmapsetFolderName(archiveName);
    const std::string folder = joinPath(songsDir, result.folder);
    fs.makeDirs(folder.c_str());

    auto in = fs.openRead(archivePath.c_str());
    if (!in) {
        result.error = "cannot open " + archivePath;
        return result;
    }

    std::unique_ptr<ZipArchive> zip;
    try {
        zip = std::make_unique<ZipArchive>(*in);
    } catch (const std::exception& e) {
        // !zip.isValidZipFile(): rename to .badzip and drop the folder.
        in.reset();
        fs.rename(archivePath.c_str(), joinPath(parentOf(archivePath), archiveName + ".badzip").c_str());
        removeRecursive(fs, folder);
        result.error = std::string("invalid archive: ") + e.what();
        return result;
    }

    try {
        for (const ZipEntryInfo& entry : zip->entries()) {
            const std::string relative = safeEntryPath(entry.name);
            if (relative.empty()) {
                ++result.entriesSkipped;
                continue;
            }
            const std::string target = joinPath(folder, relative);
            if (entry.isDirectory()) {
                fs.makeDirs(target.c_str());
                continue;
            }
            const std::string dir = parentOf(target);
            if (!dir.empty()) fs.makeDirs(dir.c_str());
            const std::vector<uint8_t> data = zip->read(entry);
            if (writeWholeFile(fs, target.c_str(), data) != Status::Ok) throw zip::ZipError("cannot write " + target);
            ++result.filesWritten;
        }
    } catch (const std::exception& e) {
        // IOException: "x.osz" -> "x.badosz"; the partly extracted folder stays, as upstream.
        zip.reset();
        in.reset();
        const size_t dot = archiveName.find_last_of('.');
        const std::string bad = dot == std::string::npos ? archiveName + ".bad"
                                                         : archiveName.substr(0, dot) + ".bad" + archiveName.substr(dot + 1);
        fs.rename(archivePath.c_str(), joinPath(parentOf(archivePath), bad).c_str());
        result.error = e.what();
        return result;
    }

    zip.reset();
    in.reset();
    const std::string lowerName = lower(archiveName);
    if ((deleteArchive && lowerName.size() >= 4 && lowerName.compare(lowerName.size() - 4, 4, ".osz") == 0) ||
        (lowerName.size() >= 4 && lowerName.compare(lowerName.size() - 4, 4, ".osk") == 0))
        fs.remove(archivePath.c_str());
    result.ok = true;
    return result;
}

std::vector<std::string> findBeatmapArchives(IFileSystem& fs, const std::vector<std::string>& folders) {
    std::vector<std::string> found;
    for (const std::string& folder : folders)
        for (const DirEntry& e : list(fs, folder)) {
            const std::string name = e.name;
            // FileUtils.listFiles(dir, ".osz"): a case-insensitive suffix match.
            if (!e.isDir && name.size() > 4 && lower(name.substr(name.size() - 4)) == ".osz") found.push_back(joinPath(folder, name));
        }
    std::sort(found.begin(), found.end());
    return found;
}

} // namespace odv::content
