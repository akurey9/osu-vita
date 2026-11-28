#pragma once
// Slider body geometry, reproducing what osu!droid draws:
//  - LinePath: a polyline with cumulative lengths, length queries and
//    cutPath (snaking), following the behaviour of EdlJavaExt's
//    LinePath/PathMeasurer (reimplemented here, not copied).
//  - buildLineTriangles: com.edlplan.osu.support.slider.DrawLinePath, a
//    "fat line" of quads plus round caps/joins (24 steps per half circle).
//  - buildSliderBody: SliderBody's three layers (hint, body at the playable
//    width, border at the full width) for a start/end length.
//  - toRenderPath: GameHelper.convertSliderPath (screen-space points, with
//    osu!stable's 6/32 osu!px point thinning unless snaking out).
//
// The renderer draws the layers with depth testing so each layer fills its
// own area once: border first fills the full width, the body covers the
// inside, the hint sits on top (SliderBody's ClearInfo/DepthInfo settings).
//
// All math is float, with trig and sqrt through double as the JVM does
// ((float) Math.cos(...)), so vertices match the Android client.

#include <vector>

#include "beatmaps/SliderPath.h"

namespace odv::gfx {

struct Vec2f {
    float x = 0.f, y = 0.f;
};

class LinePath {
public:
    void add(Vec2f p) { points_.push_back(p); }
    void clear() { points_.clear(); lengths_.clear(); }
    size_t size() const { return points_.size(); }
    const Vec2f& operator[](size_t i) const { return points_[i]; }
    const std::vector<Vec2f>& points() const { return points_; }

    // Cumulative lengths and the end direction. Call after adding points.
    void measure();
    float maxLength() const { return lengths_.empty() ? 0.f : lengths_.back(); }
    // The point at arc length l (extrapolated along the last segment past the end).
    Vec2f atLength(float l) const;
    // Index of the last point whose cumulative length is <= l (binary search as PathMeasurer).
    int binarySearch(float l) const;
    // The part between two arc lengths, with near-duplicate points (< 0.01) dropped. Measured.
    LinePath cutPath(float start, float end) const;

private:
    std::vector<Vec2f> points_;
    std::vector<float> lengths_;
    Vec2f endDirection_;
};

struct TriangleList {
    std::vector<Vec2f> vertices;  // three per triangle
    size_t triangleCount() const { return vertices.size() / 3; }
};

// DrawLinePath.computeTriangles for one width.
void buildLineTriangles(const LinePath& path, float width, TriangleList& out);

struct SliderBodyStyle {
    float bodyWidth = 0.f;    // OsuSkin.sliderBodyWidth * scale (the full width, border included)
    float borderWidth = 0.f;  // OsuSkin.sliderBorderWidth * scale
    float hintWidth = 0.f;
    bool hintVisible = false;
};

struct SliderBodyLayers {
    TriangleList hint;    // empty unless hintVisible
    TriangleList body;    // playable width: bodyWidth - clamp(borderWidth, 0, bodyWidth)
    TriangleList border;  // full width
};

// SliderBody.onManagedUpdate's exact path: the whole path when the range
// covers it (within 0.001), else cutPath(start, end) thinned to points more
// than 0.01 apart. `source` must be measured.
SliderBodyLayers buildSliderBody(const LinePath& source, const SliderBodyStyle& style, float startLength, float endLength);

// A slider body triangulated once for its whole length, with where each point's triangles start, so a
// snaking body (sliderBodyRange) reuses the inner triangles and builds only its two moving ends instead
// of the whole slider every frame.
struct SliderBodyMesh {
    bool valid = false;
    SliderBodyStyle style;
    SliderBodyLayers full;
    // Per layer: blocks[k] (k = 1 .. n-2) is the first vertex of point k's join and the quads after it;
    // blocks[n-1] is the first vertex of the end cap.
    std::vector<size_t> hintBlocks, bodyBlocks, borderBlocks;
};
void buildSliderBodyMesh(const LinePath& source, const SliderBodyStyle& style, SliderBodyMesh& out);

// The body between two arc lengths, like buildSliderBody, from a mesh of the same path. Returns the
// mesh's own layers for the whole range, else `scratch` (filled reusing its storage).
const SliderBodyLayers& sliderBodyRange(const LinePath& source, const SliderBodyMesh& mesh, float startLength, float endLength,
                                        SliderBodyLayers& scratch);

// GameHelper.convertSliderPath(Slider) + convertSliderPath(SliderPath): the
// slider's calculated path scaled to screen space (mapActualWidth/Height =
// Constants.MAP_ACTUAL_WIDTH/HEIGHT), thinned, and measured.
LinePath toRenderPath(const SliderPath& path, int mapActualWidth, int mapActualHeight, bool snakingOutSliders);

} // namespace odv::gfx
