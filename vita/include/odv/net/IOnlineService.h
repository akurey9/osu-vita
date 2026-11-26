#pragma once
#include "odv/core/Types.h"

namespace odv::net {

// Pluggable online backend.
//
// The OFFICIAL osudroid.moe backend gates login, submit, leaderboards and
// multiplayer behind Android Keystore hardware attestation
// (src/com/osudroid/online/HardwareAttestationManager.kt,
//  OnlineManager.java logIn/sendRecord/getTop). A Vita cannot produce a valid
// attestation chain, and forging one is out of scope. The official backend
// therefore returns Status::Unsupported unless the osu!droid maintainers
// provide a sanctioned auth path for non-Android clients.
//
// Wire formats observed in OnlineManager.java (version "67"), for reference
// by compatible community/self-hosted servers:
//   login.php  -> "SUCCESS\n<uid> <ssid> <rank> <score> <pp> <acc> <name> [avatarUrl]"
//   submit.php -> "SUCCESS\n<rank> <score> <acc> <mapRank> <pp>"
//   getrank.php-> "SUCCESS\n<row>\n<row>..."
//   failures   -> "<CODE>\n<message>"

struct UserSession {
    int64_t userId = -1;
    char    sessionId[128]{};
    char    username[64]{};
    int64_t rank = 0, score = 0;
    float   pp = 0.f, accuracy = 0.f;
    char    avatarUrl[256]{};
};

struct ScoreSubmission {
    const char* beatmapFilename;  // BeatmapInfo.getFullBeatmapName()
    const char* beatmapMd5;
    const char* scoreData;        // StatisticV2 compiled string (port in )
    float cs, ar, od, hp;
    const char* replayPath;       // .odr, streamed
};

struct SubmitResult { int64_t rank, score; float accuracy; int mapRank; float pp; };

class IOnlineService {
public:
    virtual ~IOnlineService() = default;
    virtual const char* name() const = 0;
    virtual bool   supportsRanked() const = 0;

    virtual Status login(const char* username, const char* password, UserSession& out) = 0;
    virtual Status submitScore(const UserSession& s, const ScoreSubmission& sub, SubmitResult& out) = 0;
    // Each leaderboard row is passed raw (format matches getrank.php lines).
    virtual Status fetchLeaderboard(const UserSession& s, const char* beatmapMd5, bool byPP,
                                    bool (*row)(const char* line, void* user), void* user) = 0;
    virtual Status downloadReplay(const UserSession& s, int64_t playId, bool byPP,
                                  const char* destPath) = 0;
};

// Factory: "offline" (always available), "official" (Unsupported - see above),
// "custom" (user-supplied base URL speaking the same text protocol).
IOnlineService* createOnlineService(const char* kind, const char* baseUrl = nullptr);

} // namespace odv::net
