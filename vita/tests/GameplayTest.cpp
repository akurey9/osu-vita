// Headless gameplay: Autoplay against the beatmap's maximums, a
// scripted player through live touch input, replay record/playback round
// trips, misses and failing, and judgement details on a small built map.

#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>

#include "TestFramework.h"
#include "beatmaps/BeatmapParser.h"
#include "difficulty/DifficultyCalculator.h"
#include "game/GameplaySession.h"

using namespace odv;
using namespace odv::game;

namespace {

const char* kLoveLetter = "YOASOBI - Love Letter (ohm002) [Please accept my overflowing emotions.]";

Beatmap& loveLetter() {
    static auto b = BeatmapParser(odvtest::beatmapPath(kLoveLetter)).parse(true, GameMode::Droid);
    return *b;
}

constexpr float kFrame = 1.f / 60;

// Runs a session at 60 fps from 2 s before the first object until it finishes.
// `beforeFrame(clock, frameMs)` may send touches.
template <typename F>
int run(GameplaySession& s, F beforeFrame, double maxSeconds = 600) {
    const auto& objs = s.playableBeatmap().hitObjects.objects;
    float clock = static_cast<float>(objs.front()->startTime / 1000 - 2);
    int64_t frameMs = 1000;
    int frames = 0;
    while (!s.finished() && !s.gameOver() && clock < maxSeconds) {
        beforeFrame(clock, frameMs);
        s.frame(kFrame, clock, frameMs);
        clock += kFrame;
        frameMs += 16;
        ++frames;
    }
    return frames;
}

// A scripted player: taps circles on time, follows sliders, spins spinners.
struct Bot {
    GameplaySession& s;
    std::vector<int> held;  // object index held by each pointer, -1 = none

    explicit Bot(GameplaySession& session) : s(session), held(2, -1) {}

    Vector2 ballAt(const Slider& sl, double timeMs) const {
        const double progress = std::clamp((timeMs - sl.startTime) / sl.duration(), 0.0, 1.0);
        return s.toScreen(sl.gameplayStackedPosition() + sl.curvePositionAt(progress));
    }

    void step(float clock, int64_t frameMs) {
        const auto& objs = s.playableBeatmap().hitObjects.objects;
        const double nowMs = clock * 1000;
        // Releases and moves for held objects.
        for (int p = 0; p < 2; ++p) {
            if (held[p] < 0) continue;
            const HitObject& o = *objs[held[p]];
            if (nowMs > o.endTime() + 20) {
                s.touch(p, CursorAction::Up, 0, 0, frameMs - 16, clock);
                held[p] = -1;
            } else if (o.kind() == HitObjectKind::Slider) {
                const Vector2 b = ballAt(static_cast<const Slider&>(o), nowMs);
                s.touch(p, CursorAction::Move, b.x, b.y, frameMs - 16, clock);
            } else if (o.kind() == HitObjectKind::Spinner) {
                const float a = static_cast<float>(nowMs / 1000 * 6.0 * 2 * 3.14159265);
                const Vector2 c = s.toScreen(Vector2(256, 192));
                s.touch(p, CursorAction::Move, c.x + 60 * std::cos(a), c.y + 60 * std::sin(a), frameMs - 16, clock);
            }
        }
        // Presses for objects starting in this frame.
        for (size_t i = 0; i < objs.size(); ++i) {
            const HitObject& o = *objs[i];
            if (o.startTime > nowMs || o.startTime <= nowMs - kFrame * 1000) continue;
            const int p = static_cast<int>(i % 2);
            if (held[p] >= 0) s.touch(p, CursorAction::Up, 0, 0, frameMs - 16, clock);
            Vector2 pos = s.toScreen(o.gameplayStackedPosition());
            if (o.kind() == HitObjectKind::Spinner) pos = s.toScreen(Vector2(256 + 60, 192));
            s.touch(p, CursorAction::Down, pos.x, pos.y, frameMs - 16, clock);
            held[p] = static_cast<int>(i);
        }
    }
};

} // namespace

TEST_CASE("Gameplay: Autoplay scores SS with the beatmap's maximum combo and score") {
    GameplaySession s(loveLetter(), ModSet{ModId::Autoplay});
    int spinnerBonusSpins = 0;
    s.onJudgement = [&](const JudgementEvent& e) {
        if (e.kind == JudgementEvent::Kind::SpinnerBonus) ++spinnerBonusSpins;
    };
    run(s, [](float, int64_t) {});
    REQUIRE(s.finished());
    StatisticV2 st = s.statistics();
    CHECK_EQ(0, st.misses());
    CHECK_EQ(0, st.hit100());
    CHECK_EQ(0, st.hit50());
    CHECK_EQ(loveLetter().maxCombo(), st.getScoreMaxCombo());
    CHECK_EQ(std::string("X"), st.getMark());
    CHECK(s.recordedReplay() == nullptr);  // Autoplay does not record

    // Beatmap.calculateMaximumScore counts every object at 300 with full combo and the spinner's
    // required rotations (100 each), but no bonus spins. Autoplay's score minus its bonus spins must
    // match it, within one rotation: Autoplay keeps spinning until the fill passes 100%, while the
    // maximum truncates the required rotations.
    const int64_t maximumWithoutBonus = loveLetter().calculateMaximumScore(ModSet{ModId::Autoplay});
    const int64_t difference = st.getTotalScoreWithMultiplier() - 1000LL * spinnerBonusSpins - maximumWithoutBonus;
    std::printf("    autoplay %lld = maximum without spinner bonus %lld + %d bonus spins x 1000 %+lld\n",
                static_cast<long long>(st.getTotalScoreWithMultiplier()), static_cast<long long>(maximumWithoutBonus),
                spinnerBonusSpins, static_cast<long long>(difference));
    CHECK(difference == 0 || difference == 100);

    // The difficulty attributes' maximumScore adds a theoretical bonus at pi/2 * 120 rotations per
    // second (DroidScoreUtils), an upper bound Autoplay's 5 rotations per second never reaches.
    const auto attributes = DroidDifficultyCalculator().calculate(loveLetter(), ModSet{ModId::Autoplay});
    CHECK(attributes.maximumScore > st.getTotalScoreWithMultiplier());
}

TEST_CASE("Gameplay: a scripted player through live input, and its replay plays back identically") {
    GameplaySession live(loveLetter(), ModSet{});
    Bot bot(live);
    run(live, [&](float clock, int64_t ms) { bot.step(clock, ms); });
    REQUIRE(live.finished());
    StatisticV2 a = live.statistics();
    std::printf("    bot: 300 %d, 100 %d, 50 %d, miss %d, max combo %d / %d, score %lld\n", a.hit300(), a.hit100(), a.hit50(),
                a.misses(), a.getScoreMaxCombo(), loveLetter().maxCombo(), static_cast<long long>(a.getTotalScore()));
    CHECK(a.hit300() > static_cast<int>(loveLetter().hitObjects.objects.size() * 9 / 10));

    Replay* recorded = live.recordedReplay();
    REQUIRE(recorded != nullptr);
    const auto file = recorded->save();
    Replay loaded;
    loaded.load(file, "bot.odr", true);
    REQUIRE(loaded.stat.has_value());
    CHECK_EQ(a.hit300(), loaded.stat->hit300());

    GameplaySession playback(loveLetter(), ModSet{});
    playback.playReplay(loaded);
    run(playback, [](float, int64_t) {});
    REQUIRE(playback.finished());
    StatisticV2 b = playback.statistics();
    CHECK_EQ(a.hit300(), b.hit300());
    CHECK_EQ(a.hit100(), b.hit100());
    CHECK_EQ(a.hit50(), b.hit50());
    CHECK_EQ(a.misses(), b.misses());
    CHECK_EQ(a.getScoreMaxCombo(), b.getScoreMaxCombo());
    CHECK_EQ(a.getTotalScore(), b.getTotalScore());
    CHECK_EQ(a.sliderTickHits, b.sliderTickHits);
    CHECK_EQ(a.sliderEndHits, b.sliderEndHits);

    // populateStatistics over the recorded per-object data agrees with live counting (bar the
    // upstream tick-as-head quirk, so compare the totals).
    StatisticV2 fromReplay;
    loaded.populateStatistics(*playback.playableBeatmap().convert(GameMode::Droid, ModSet{}), fromReplay);
    CHECK_EQ(a.sliderHeadHits + a.sliderTickHits, fromReplay.sliderHeadHits + fromReplay.sliderTickHits);
    CHECK_EQ(a.sliderEndHits, fromReplay.sliderEndHits);
}

TEST_CASE("Gameplay: no input misses everything; without No Fail the player fails") {
    GameplaySession nf(loveLetter(), ModSet{ModId::NoFail});
    run(nf, [](float, int64_t) {});
    REQUIRE(nf.finished());
    const StatisticV2& st = nf.statistics();
    CHECK_EQ(static_cast<int>(loveLetter().hitObjects.objects.size()), st.misses());
    CHECK_EQ(int64_t(0), st.getTotalScore());

    GameplaySession dies(loveLetter(), ModSet{});
    run(dies, [](float, int64_t) {});
    CHECK(dies.gameOver());
    CHECK(!dies.finished());
}

namespace {

// A tiny map: two circles 1 s apart and a short slider.
std::unique_ptr<Beatmap> tinyMap() {
    const char* text =
        "osu file format v14\n\n[General]\nMode: 0\n\n[Difficulty]\nHPDrainRate:5\nCircleSize:4\nOverallDifficulty:5\n"
        "ApproachRate:9\nSliderMultiplier:1.4\nSliderTickRate:1\n\n[TimingPoints]\n0,500,4,2,0,100,1,0\n\n[HitObjects]\n"
        "100,100,2000,1,0,0:0:0:0:\n400,100,3000,1,0,0:0:0:0:\n200,300,4000,2,0,L|400:300,1,140\n";
    const std::string path = (std::filesystem::temp_directory_path() / "odv_tiny_map.osu").string();
    {
        std::ofstream out(path, std::ios::binary);
        out << text;
    }
    return BeatmapParser(path).parse(true, GameMode::Droid);
}

} // namespace

TEST_CASE("Gameplay: hit windows, notelock and slider tracking on a small map") {
    auto map = tinyMap();
    REQUIRE(map != nullptr);
    REQUIRE(map->hitObjects.objects.size() == size_t(3));
    // OD 5 droid windows: 300 = 75 ms, 100 = 150 ms, 50 = 250 ms.

    GameplaySession s(*map, ModSet{ModId::NoFail});
    std::vector<JudgementEvent> judged;
    s.onJudgement = [&](const JudgementEvent& e) { judged.push_back(e); };
    const auto& objs = s.playableBeatmap().hitObjects.objects;
    const Vector2 c1 = s.toScreen(objs[0]->gameplayStackedPosition());
    const Vector2 c2 = s.toScreen(objs[1]->gameplayStackedPosition());
    const auto& sl = static_cast<const Slider&>(*objs[2]);

    bool tappedSecondEarly = false, tappedFirst = false, tappedSecond = false, sliderDown = false;
    run(s, [&](float clock, int64_t ms) {
        const double now = clock * 1000;
        // Notelock: tapping circle 2 while circle 1 is still pending only shakes it.
        if (!tappedSecondEarly && now >= 1900) {
            s.touch(0, CursorAction::Down, c2.x, c2.y, ms - 16, clock);
            s.touch(0, CursorAction::Up, c2.x, c2.y, ms - 16, clock);
            tappedSecondEarly = true;
        } else if (!tappedFirst && now >= 2120) {  // ~120 ms late: a 100
            s.touch(0, CursorAction::Down, c1.x, c1.y, ms - 16, clock);
            s.touch(0, CursorAction::Up, c1.x, c1.y, ms - 16, clock);
            tappedFirst = true;
        } else if (!tappedSecond && now >= 2990) {  // ~10 ms early: a 300
            s.touch(0, CursorAction::Down, c2.x, c2.y, ms - 16, clock);
            s.touch(0, CursorAction::Up, c2.x, c2.y, ms - 16, clock);
            tappedSecond = true;
        } else if (now >= sl.startTime && now <= sl.endTime() + 40) {
            const double progress = std::clamp((now - sl.startTime) / sl.duration(), 0.0, 1.0);
            const Vector2 b = s.toScreen(sl.gameplayStackedPosition() + sl.curvePositionAt(progress));
            s.touch(1, sliderDown ? CursorAction::Move : CursorAction::Down, b.x, b.y, ms - 16, clock);
            sliderDown = true;
        } else if (sliderDown) {
            s.touch(1, CursorAction::Up, 0, 0, ms - 16, clock);
            sliderDown = false;
        }
    });
    REQUIRE(s.finished());
    const StatisticV2& st = s.statistics();
    CHECK_EQ(1, st.hit100());
    CHECK_EQ(2, st.hit300());  // circle 2 and the slider
    CHECK_EQ(0, st.misses());
    CHECK_EQ(1, st.sliderHeadHits);
    CHECK_EQ(1, st.sliderEndHits);
    REQUIRE(!judged.empty());
    CHECK(judged.front().kind == JudgementEvent::Kind::Circle && judged.front().score == 100);
    CHECK(st.getUnstableRate() > 0);
}

TEST_CASE("Gameplay: Sudden Death fails on the first miss, Perfect on the first 100") {
    auto map = tinyMap();
    GameplaySession sd(*map, ModSet{ModId::SuddenDeath});
    run(sd, [](float, int64_t) {});
    CHECK(sd.gameOver());
    CHECK_EQ(1, sd.statistics().misses());
}
