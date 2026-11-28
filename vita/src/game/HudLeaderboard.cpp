#include "game/HudLeaderboard.h"

#include <algorithm>
#include <utility>

namespace odv::game {

std::string groupThousands(int64_t v) {
    const bool negative = v < 0;
    std::string digits = std::to_string(negative ? -v : v);
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return negative ? "-" + out : out;
}

void HudLeaderboard::setBoard(std::vector<Entry> scores, std::string playerName) {
    scores_ = std::move(scores);
    for (size_t i = 0; i < scores_.size(); ++i) scores_[i].rank = static_cast<int>(i) + 1;
    playerName_ = std::move(playerName);
    restart();
}

void HudLeaderboard::restart() {
    entries_ = scores_;
    Entry player;
    player.name = playerName_;
    player.rank = static_cast<int>(entries_.size()) + 1;
    entries_.push_back(std::move(player));
    player_ = entries_.size() - 1;
    lastChange_ = -1000000;
}

void HudLeaderboard::update(int64_t score, int combo, int64_t nowMs) {
    if (entries_.empty()) return;
    entries_[player_].score = score;
    entries_[player_].combo = combo;
    // The play takes the place of every score it reaches (equal scores included).
    while (player_ > 0 && entries_[player_].score >= entries_[player_ - 1].score) {
        std::swap(entries_[player_].rank, entries_[player_ - 1].rank);
        std::swap(entries_[player_], entries_[player_ - 1]);
        --player_;
        lastChange_ = nowMs;
    }
}

std::vector<size_t> HudLeaderboard::visibleRows() const {
    std::vector<size_t> rows;
    if (player_ < kScoreCount) {
        for (size_t i = 0; i < entries_.size() && i < kScoreCount; ++i) rows.push_back(i);
        return rows;
    }
    rows.push_back(0);
    for (size_t i = player_ - (kScoreCount - 2); i <= player_; ++i) rows.push_back(i);
    return rows;
}

void HudLeaderboard::draw(gfx::SpriteBatch& b, const gfx::BitmapFont& font, const gfx::BitmapFont& caption,
                          const gfx::TextureRegion& background, int64_t nowMs) const {
    if (entries_.empty()) return;
    b.setBlend(gfx::BlendMode::Alpha);
    const std::vector<size_t> rows = visibleRows();
    for (size_t row = 0; row < rows.size(); ++row) {
        const size_t i = rows[row];
        const Entry& e = entries_[i];
        const float x = kX, y = kY + kHeight * static_cast<float>(row);
        float r = 0.5f, g = 0.5f, bl = 0.5f, a = 0.5f;
        if (i == player_) {
            bl = 1.f;
            // A new rank flashes white and fades back over a second.
            const float elapsed = static_cast<float>(nowMs - lastChange_) * 0.001f;
            if (elapsed >= 0 && elapsed < 1) {
                r = 1 + (r - 1) * elapsed;
                g = 1 + (g - 1) * elapsed;
                bl = 1 + (bl - 1) * elapsed;
                a = 1 + (a - 1) * elapsed;
            }
        }
        const gfx::Rgba8 tint = gfx::Rgba8::fromFloat(r, g, bl, a);
        if (background.valid()) b.drawQuad(background, x, y, kWidth, kHeight, tint);
        // The rank goes under the text, as upstream attaches it first.
        const std::string rank = "#" + std::to_string(e.rank);
        caption.draw(b, rank, x + 100 - caption.measure(rank).width, y + 30, gfx::Rgba8::fromFloat(0.6f, 0.6f, 0.6f, 0.9f), 1.7f);
        const std::string info = e.name + "\n" + groupThousands(e.score) + "\n" + groupThousands(e.combo) + "x";
        font.draw(b, info, x + 10, y + 15, gfx::Rgba8::fromFloat(0.9f, 0.9f, 0.9f), 0.65f);
    }
}

} // namespace odv::game
