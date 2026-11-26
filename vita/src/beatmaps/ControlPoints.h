#pragma once
// Ports of com.osudroid.beatmaps.timings.* and sections.BeatmapControlPoints.
//
// Kotlin compares control points by identity when removing; here points are
// stored by value and identity is replaced by an index (-1 = default point).

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "beatmaps/Constants.h"
#include "beatmaps/HitSampleInfo.h"
#include "math/KotlinCompat.h"
#include "math/Precision.h"

namespace odv {

struct TimingControlPoint {
    double time;
    double msPerBeat;
    int timeSignature;
    double bpm;

    TimingControlPoint(double t, double ms, int sig) : time(t), msPerBeat(ms), timeSignature(sig), bpm(60000 / ms) {}
    // Timing points are never redundant as they can change the time signature.
    bool isRedundant(const TimingControlPoint&) const { return false; }
};

struct DifficultyControlPoint {
    double time;
    double speedMultiplier;
    bool generateTicks;

    DifficultyControlPoint(double t, double speed, bool ticks) : time(t), speedMultiplier(speed), generateTicks(ticks) {}
    bool isRedundant(const DifficultyControlPoint& e) const {
        return speedMultiplier == e.speedMultiplier && generateTicks == e.generateTicks;
    }
};

struct EffectControlPoint {
    double time;
    bool isKiai;

    EffectControlPoint(double t, bool kiai) : time(t), isKiai(kiai) {}
    bool isRedundant(const EffectControlPoint& e) const { return isKiai == e.isKiai; }
};

struct SampleControlPoint {
    double time;
    SampleBank sampleBank;
    int sampleVolume;
    int customSampleBank;

    SampleControlPoint(double t, SampleBank bank, int vol, int custom)
        : time(t), sampleBank(bank), sampleVolume(vol), customSampleBank(custom) {}

    bool isRedundant(const SampleControlPoint& e) const {
        return sampleBank == e.sampleBank && sampleVolume == e.sampleVolume && customSampleBank == e.customSampleBank;
    }

    HitSampleInfo applyTo(const HitSampleInfo& h) const {
        HitSampleInfo out = h;
        out.volume = h.volume > 0 ? h.volume : sampleVolume;
        if (h.kind == HitSampleInfo::Kind::Bank) {
            out.bank = h.bank != SampleBank::None ? h.bank : sampleBank;
            out.customSampleBank = h.customSampleBank > 0 ? h.customSampleBank : customSampleBank;
        }
        return out;
    }
};

template <typename T>
class ControlPointManager {
public:
    // fallbackToFirst: Timing/Sample managers return the first point (not the
    // default) for times before it.
    ControlPointManager(T defaultPoint, bool fallbackToFirst)
        : defaultControlPoint(defaultPoint), fallbackToFirst_(fallbackToFirst) {}

    T defaultControlPoint;
    std::vector<T> controlPoints;

    const T& controlPointAt(double time) const {
        int idx = indexAt(time);
        return idx < 0 ? defaultControlPoint : controlPoints[idx];
    }

    bool add(const T& cp) {
        int idx = indexAt(cp.time);
        if (cp.isRedundant(idx < 0 ? defaultControlPoint : controlPoints[idx])) return false;

        // Remove the existing control point if the new one overrides it at the same time.
        while (cp.time == (idx < 0 ? defaultControlPoint : controlPoints[idx]).time) {
            if (idx < 0) break;  // the default point is not in the list
            controlPoints.erase(controlPoints.begin() + idx);
            idx = indexAt(cp.time);
        }

        controlPoints.insert(controlPoints.begin() + findInsertionIndex(cp.time), cp);
        return true;
    }

    bool removeAt(int index) {
        if (index < 0 || index >= static_cast<int>(controlPoints.size())) return false;
        controlPoints.erase(controlPoints.begin() + index);
        return true;
    }

    void clear() { controlPoints.clear(); }

    std::vector<T> between(double start, double end) const {
        if (controlPoints.empty()) return {defaultControlPoint};
        if (start > end) return {controlPointAt(start)};

        int startIndex = std::max(0, findInsertionIndex(start) - 1);
        int endIndex = kt::coerceIn(findInsertionIndex(end), startIndex + 1, static_cast<int>(controlPoints.size()));
        return std::vector<T>(controlPoints.begin() + startIndex, controlPoints.begin() + endIndex);
    }

private:
    bool fallbackToFirst_;

    // Index of the control point active at `time`; -1 means the default point.
    int indexAt(double time) const {
        int found = binarySearch(time);
        if (found >= 0) return found;
        return (fallbackToFirst_ && !controlPoints.empty()) ? 0 : -1;
    }

    int binarySearch(double time) const {
        if (controlPoints.empty() || time < controlPoints[0].time) return -1;

        int last = static_cast<int>(controlPoints.size()) - 1;
        if (time >= controlPoints[last].time) return last;

        int l = 0;
        int r = last - 1;
        while (l <= r) {
            int pivot = l + ((r - l) >> 1);
            double t = controlPoints[pivot].time;
            if (t < time) l = pivot + 1;
            else if (t > time) r = pivot - 1;
            else return pivot;
        }
        return l - 1;
    }

    int findInsertionIndex(double time) const {
        if (controlPoints.empty() || time < controlPoints[0].time) return 0;

        int size = static_cast<int>(controlPoints.size());
        if (time >= controlPoints[size - 1].time) return size;

        int l = 0;
        int r = size - 2;
        while (l <= r) {
            int pivot = l + ((r - l) >> 1);
            double t = controlPoints[pivot].time;
            if (t < time) l = pivot + 1;
            else if (t > time) r = pivot - 1;
            else return pivot + 1;  // insert after equal-time points
        }
        return l;
    }
};

struct TimingControlPointManager : ControlPointManager<TimingControlPoint> {
    TimingControlPointManager() : ControlPointManager({0.0, 1000.0, 4}, true) {}
};
struct DifficultyControlPointManager : ControlPointManager<DifficultyControlPoint> {
    DifficultyControlPointManager() : ControlPointManager({0.0, 1.0, true}, false) {}
};
struct EffectControlPointManager : ControlPointManager<EffectControlPoint> {
    EffectControlPointManager() : ControlPointManager({0.0, false}, false) {}
};
struct SampleControlPointManager : ControlPointManager<SampleControlPoint> {
    SampleControlPointManager() : ControlPointManager({0.0, SampleBank::Normal, 100, 0}, true) {}
};

struct BeatmapControlPoints {
    TimingControlPointManager timing;
    DifficultyControlPointManager difficulty;
    EffectControlPointManager effect;
    SampleControlPointManager sample;

    static constexpr int PREDEFINED_DIVISORS[] = {1, 2, 3, 4, 6, 8, 12, 16};

    int getClosestBeatDivisor(double time) const {
        const TimingControlPoint& tp = timing.controlPointAt(time);
        int closestDivisor = 0;
        double closestTime = std::numeric_limits<double>::max();

        for (int divisor : PREDEFINED_DIVISORS) {
            double distance = std::fabs(time - closestSnappedTime(tp, time, divisor));
            if (precision::definitelyBigger(closestTime, distance)) {
                closestDivisor = divisor;
                closestTime = distance;
            }
        }
        return closestDivisor;
    }

private:
    static double closestSnappedTime(const TimingControlPoint& tp, double time, int divisor) {
        double beatLength = tp.msPerBeat / divisor;
        int beats = kt::roundToInt((std::max(time, 0.0) - tp.time) / beatLength);
        double snapped = tp.time + beats * beatLength;
        return snapped + (snapped >= 0 ? 0.0 : beatLength);
    }
};

} // namespace odv
