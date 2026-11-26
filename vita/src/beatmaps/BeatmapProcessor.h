#pragma once
// Port of com.osudroid.beatmaps.BeatmapProcessor (combo info + object stacking).

namespace odv {

class Beatmap;

class BeatmapProcessor {
public:
    explicit BeatmapProcessor(Beatmap& beatmap) : beatmap_(beatmap) {}

    void preProcess();
    void postProcess();

private:
    Beatmap& beatmap_;

    void applyStacking();
    void applyStackingOld();
};

} // namespace odv
