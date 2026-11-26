#pragma once
// .osz import: FileUtils.extractBeatmapset and MainActivity's scan.
//
//  - The destination folder is the archive name without its 4-character
//    extension, with a trailing " [no video]" removed (case-insensitive), so a
//    no-video download and its video counterpart share a folder.
//  - Every entry is extracted under Songs/<folder>/ (zip4j extractAll);
//    entries that would escape the folder are skipped.
//  - An invalid archive is renamed to "<name>.badzip" and its folder removed;
//    a read error mid-way renames "x.osz" to "x.badosz".
//  - The archive is deleted afterwards when deleteArchive is set
//    (Config.isDELETE_OSZ, default true).

#include <string>
#include <vector>

#include "odv/platform/IFileSystem.h"

namespace odv::content {

struct ImportResult {
    bool ok = false;
    std::string folder;    // set directory name under Songs
    int filesWritten = 0;
    int entriesSkipped = 0;  // unsafe paths
    std::string error;
};

// FileUtils.extractBeatmapset's folder name for an archive file name.
std::string beatmapsetFolderName(const std::string& archiveFileName);

ImportResult importBeatmapset(IFileSystem& fs, const std::string& archivePath, const std::string& songsDir,
                              bool deleteArchive = true);

// .osz files in the given folders (MainActivity scans Songs and the download folder; the
// Vita adds ux0:data/osudroid/import/). Full paths.
std::vector<std::string> findBeatmapArchives(IFileSystem& fs, const std::vector<std::string>& folders);

// Recursive delete (FilesKt.deleteRecursively).
void removeRecursive(IFileSystem& fs, const std::string& path);

} // namespace odv::content
