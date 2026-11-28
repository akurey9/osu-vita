#pragma once
// The in-game leaderboard (HUDLeaderboard, local scores): the beatmap's scores in the top-left corner
// with the play in progress among them, climbing as its score passes theirs. Five rows at most; once
// the play is below fifth, the first score stays on top and the play sits at the bottom with the
// three scores just above it in between. A watched replay leaves its own score out.

#include <cstdint>
#include <string>
#include <vector>

#include "gfx/BitmapFont.h"
#include "gfx/DrawList.h"

namespace odv::game {

class HudLeaderboard {
public:
    struct Entry {
        std::string name;
        int64_t score = 0;
        int combo = 0;
        int rank = 0;
    };

    // The beatmap's scores, best first, and the player's name. Restarts the play at the bottom.
    void setBoard(std::vector<Entry> scores, std::string playerName);
    // A retry: the play starts over at the bottom, with no score.
    void restart();
    // The play's live score and max combo; `nowMs` times the rank-change flash.
    void update(int64_t score, int combo, int64_t nowMs);
    bool empty() const { return entries_.empty(); }

    void draw(gfx::SpriteBatch& b, const gfx::BitmapFont& font, const gfx::BitmapFont& caption,
              const gfx::TextureRegion& background, int64_t nowMs) const;

    // For tests: the rows drawn, top to bottom (index into entries()), and every entry in rank order.
    std::vector<size_t> visibleRows() const;
    const std::vector<Entry>& entries() const { return entries_; }
    size_t playerIndex() const { return player_; }

    static constexpr float kX = 0, kY = 83, kWidth = 130, kHeight = 90;
    static constexpr size_t kScoreCount = 5;

private:
    std::vector<Entry> scores_;  // the board without the play
    std::vector<Entry> entries_;
    std::string playerName_;
    size_t player_ = 0;
    int64_t lastChange_ = -1000000;
};

// NumberFormat.getNumberInstance(Locale.US): 1234567 -> "1,234,567".
std::string groupThousands(int64_t v);

} // namespace odv::game
