// Fingers -> gameplay cursors (game/TouchRouter): each finger is its own cursor, and every press and
// release passes at once, where it lands (osu!droid).

#include <vector>

#include "TestFramework.h"
#include "game/TouchRouter.h"

using namespace odv;
using game::CursorAction;
using game::TouchRouter;

namespace {
struct Ev {
    int slot;
    CursorAction action;
    float x, y;
    long long ms;
};
struct Recorder {
    std::vector<Ev> events;
    TouchRouter::Sink sink() {
        return [this](int slot, CursorAction a, float x, float y, int64_t ms) { events.push_back({slot, a, x, y, ms}); };
    }
};
} // namespace

TEST_CASE("Touch: single taps press and release at once, where they land") {
    TouchRouter r;
    Recorder rec;
    using K = TouchRouter::Kind;
    r.event(1, K::Down, 500, 300, 1000, rec.sink());
    r.event(1, K::Up, 500, 300, 1030, rec.sink());
    // Quick taps right after one another, at nearly the same spot (a stream): each is its own press.
    r.event(2, K::Down, 505, 302, 1080, rec.sink());
    r.event(2, K::Up, 505, 302, 1100, rec.sink());
    r.event(3, K::Down, 100, 100, 1150, rec.sink());  // a tap on nothing still presses there
    r.event(3, K::Up, 100, 100, 1170, rec.sink());
    REQUIRE(rec.events.size() == 6u);
    CHECK(rec.events[0].action == CursorAction::Down);
    CHECK_EQ(1000, static_cast<int>(rec.events[0].ms));
    CHECK(rec.events[1].action == CursorAction::Up);
    CHECK_EQ(1030, static_cast<int>(rec.events[1].ms));
    CHECK(rec.events[2].action == CursorAction::Down);
    CHECK_EQ(505.f, rec.events[2].x);
    CHECK_EQ(1080, static_cast<int>(rec.events[2].ms));
    CHECK_EQ(100.f, rec.events[4].x);
    CHECK_EQ(0u, r.held());
}

TEST_CASE("Touch: alternating two-finger taps and a held slider play as osu!droid") {
    TouchRouter r;
    Recorder rec;
    using K = TouchRouter::Kind;
    // Finger 1 holds (a slider), finger 2 taps the next circle: it presses where it lands, on its own cursor.
    r.event(1, K::Down, 200, 200, 0, rec.sink());
    r.event(1, K::Move, 220, 210, 16, rec.sink());
    r.event(2, K::Down, 500, 300, 30, rec.sink());
    REQUIRE(rec.events.size() == 3u);
    CHECK(rec.events[2].action == CursorAction::Down);
    CHECK(rec.events[2].slot != rec.events[0].slot);
    CHECK_EQ(500.f, rec.events[2].x);
    CHECK_EQ(300.f, rec.events[2].y);
    // Finger 1's movement moves only its own cursor.
    r.event(1, K::Move, 240, 220, 40, rec.sink());
    REQUIRE(rec.events.size() == 4u);
    CHECK_EQ(rec.events[0].slot, rec.events[3].slot);
    // Repeated identical samples are not passed on.
    r.event(1, K::Move, 240, 220, 48, rec.sink());
    CHECK_EQ(4u, rec.events.size());
    // A third finger presses where it lands too.
    r.event(3, K::Down, 900, 600, 60, rec.sink());
    CHECK_EQ(900.f, rec.events.back().x);
}

TEST_CASE("Touch: slots, unknown fingers, pause") {
    TouchRouter r;
    Recorder rec;
    using K = TouchRouter::Kind;
    r.event(7, K::Move, 1, 1, 0, rec.sink());  // never went down: ignored
    r.event(7, K::Up, 1, 1, 0, rec.sink());
    CHECK(rec.events.empty());
    for (int i = 0; i < 12; ++i) r.event(i + 10, K::Down, 10.f * i, 0, i, rec.sink());
    CHECK_EQ(10u, r.held());  // ten cursors at most
    r.event(10, K::Up, 0, 0, 20, rec.sink());
    r.event(30, K::Down, 5, 5, 21, rec.sink());
    CHECK_EQ(0, rec.events.back().slot);  // the freed slot is reused
    rec.events.clear();
    r.releaseAll(30, rec.sink());
    CHECK_EQ(10u, rec.events.size());
    for (const Ev& e : rec.events) CHECK(e.action == CursorAction::Up);
    CHECK_EQ(0u, r.held());
}
