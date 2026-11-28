#include "gfx/SliderGeometry.h"

#include <algorithm>
#include <cmath>

#include "math/PathApproximation.h"

namespace odv::gfx {

namespace {

const float kPi = static_cast<float>(3.14159265358979323846);       // (float) Math.PI
const float kPiHalf = static_cast<float>(3.14159265358979323846 * 0.5);  // (float) (Math.PI * 0.5)
constexpr int kMaxRes = 24;

float lengthOf(float dx, float dy) { return static_cast<float>(std::sqrt(static_cast<double>(dx * dx + dy * dy))); }
float distance(Vec2f a, Vec2f b) { return lengthOf(a.x - b.x, a.y - b.y); }

Vec2f normalized(Vec2f v) {
    const float l = lengthOf(v.x, v.y);
    return {v.x / l, v.y / l};
}

// Vec2.rotate(r) with (float) Math.cos / Math.sin.
Vec2f rotated(Vec2f v, float r) {
    const float c = static_cast<float>(std::cos(static_cast<double>(r)));
    const float s = static_cast<float>(std::sin(static_cast<double>(r)));
    return {v.x * c - v.y * s, v.y * c + v.x * s};
}

// Unit normal of the segment ps->pe: the normalised direction rotated by +pi/2.
Vec2f lineNormal(Vec2f ps, Vec2f pe) { return rotated(normalized({pe.x - ps.x, pe.y - ps.y}), kPiHalf); }

Vec2f atCircle(float angle) {
    return {static_cast<float>(std::cos(static_cast<double>(angle))), static_cast<float>(std::sin(static_cast<double>(angle)))};
}

float thetaOf(Vec2f a, Vec2f b) {
    return static_cast<float>(std::atan2(static_cast<double>(b.y - a.y), static_cast<double>(b.x - a.x)));
}

// Interpolation v1*(1-p) + v2*p, component by component as the Java code does it.
Vec2f onLine(Vec2f v1, Vec2f v2, float p) {
    Vec2f r = v1;
    r.x *= 1 - p;
    r.y *= 1 - p;
    r.x += v2.x * p;
    r.y += v2.y * p;
    return r;
}

// Thin a path: keep the first point and every point further than 0.01 from the last kept one.
LinePath thinned(const std::vector<Vec2f>& pts) {
    LinePath out;
    const Vec2f* prev = nullptr;
    for (const Vec2f& p : pts) {
        if (!prev || distance(*prev, p) > 0.01f) {
            out.add(p);
            prev = &p;
        }
    }
    return out;
}

class TriangleWriter {
public:
    TriangleWriter(TriangleList& out, float width) : out_(out), width_(width) {}

    void add(Vec2f a, Vec2f b, Vec2f c) {
        out_.vertices.push_back(a);
        out_.vertices.push_back(b);
        out_.vertices.push_back(c);
    }

    // DrawLinePath.addLineCap: a fan of up to 24 steps per half turn around `org`.
    void cap(Vec2f org, float theta, float thetaDiff) {
        const float step = kPi / kMaxRes;
        const float dir = thetaDiff > 0 ? 1.f : thetaDiff < 0 ? -1.f : thetaDiff;  // Math.signum
        thetaDiff *= dir;
        const int amountPoints = static_cast<int>(std::ceil(static_cast<double>(thetaDiff / step)));
        if (dir < 0) theta += kPi;

        Vec2f current = scaledAt(org, theta);
        for (int i = 1; i <= amountPoints; ++i) {
            const Vec2f next = scaledAt(org, theta + dir * std::min(static_cast<float>(i) * step, thetaDiff));
            add(org, current, next);
            current = next;
        }
    }

    // DrawLinePath.addLineQuads: two quads (four triangles) either side of the segment.
    void quads(Vec2f ps, Vec2f pe) {
        Vec2f n = lineNormal(ps, pe);
        n.x *= width_;
        n.y *= width_;
        const Vec2f startL{ps.x + n.x, ps.y + n.y}, startR{ps.x - n.x, ps.y - n.y};
        const Vec2f endL{pe.x + n.x, pe.y + n.y}, endR{pe.x - n.x, pe.y - n.y};
        add(ps, pe, endL);
        add(ps, endL, startL);
        add(ps, endR, pe);
        add(ps, startR, endR);
    }

private:
    TriangleList& out_;
    float width_;

    Vec2f scaledAt(Vec2f org, float angle) const {
        Vec2f v = atCircle(angle);
        v.x *= width_;
        v.y *= width_;
        v.x += org.x;
        v.y += org.y;
        return v;
    }
};

} // namespace

// ---------------------------------------------------------------------------
// LinePath
// ---------------------------------------------------------------------------

void LinePath::measure() {
    lengths_.clear();
    if (points_.empty()) return;
    float l = 0.f;
    lengths_.push_back(l);
    for (size_t i = 1; i < points_.size(); ++i) {
        l += distance(points_[i - 1], points_[i]);
        lengths_.push_back(l);
    }
    endDirection_ = points_.size() >= 2
                        ? normalized({points_.back().x - points_[points_.size() - 2].x,
                                      points_.back().y - points_[points_.size() - 2].y})
                        : Vec2f{0.f, 0.f};
}

int LinePath::binarySearch(float l) const {
    if (l >= maxLength()) return static_cast<int>(lengths_.size()) - 1;
    int start = 0, end = static_cast<int>(lengths_.size()) - 1;
    while (end - start > 1) {
        const int m = (start + end) / 2;
        if (lengths_[m] <= l) start = m;
        else end = m;
    }
    return start;
}

Vec2f LinePath::atLength(float l) const {
    const float max = maxLength();
    if (l >= max) {
        Vec2f d = endDirection_;
        d.x *= l - max;
        d.y *= l - max;
        return {points_.back().x + d.x, points_.back().y + d.y};
    }
    const int s = binarySearch(l);
    const Vec2f& v1 = points_[s];
    const Vec2f& v2 = points_[s + 1];
    const float ll = distance(v1, v2);
    if (ll <= 0.0000001f) return v1;
    return onLine(v1, v2, (l - lengths_[s]) / ll);
}

LinePath LinePath::cutPath(float start, float end) const {
    const int s = binarySearch(start) + 1;
    const int e = binarySearch(end);
    std::vector<Vec2f> pts;
    pts.push_back(atLength(start));
    for (int i = s; i <= e; ++i) pts.push_back(points_[i]);
    pts.push_back(atLength(end));
    LinePath out = thinned(pts);
    out.measure();
    return out;
}

// ---------------------------------------------------------------------------
// Triangles
// ---------------------------------------------------------------------------

void buildLineTriangles(const LinePath& path, float width, TriangleList& out) {
    out.vertices.clear();
    TriangleWriter w(out, width);
    const size_t n = path.size();

    if (n < 2) {
        if (n == 1) {
            w.cap(path[0], kPi, kPi);
            w.cap(path[0], 0, kPi);
        }
        return;
    }

    std::vector<float> thetas(n - 1);
    for (size_t i = 0; i + 1 < n; ++i) thetas[i] = thetaOf(path[i], path[i + 1]);

    float theta = thetas[0];
    w.cap(path[0], theta + kPiHalf, kPi);
    w.quads(path[0], path[1]);
    if (n == 2) {
        w.cap(path[1], theta - kPiHalf, kPi);
        return;
    }

    Vec2f now = path[1];
    float preTheta = theta;
    for (size_t i = 2; i < n; ++i) {
        const Vec2f next = path[i];
        const float nextTheta = thetas[i - 1];
        w.cap(now, preTheta - kPiHalf, nextTheta - preTheta);  // join
        w.quads(now, next);
        now = next;
        preTheta = nextTheta;
    }
    w.cap(path[n - 1], preTheta - kPiHalf, kPi);
}

SliderBodyLayers buildSliderBody(const LinePath& source, const SliderBodyStyle& style, float startLength, float endLength) {
    SliderBodyLayers layers;
    if (source.size() == 0) return layers;

    constexpr float kEpsilon = 0.001f;
    const float maxLength = source.maxLength();
    const float start = std::clamp(startLength, 0.f, maxLength);
    const float end = std::clamp(endLength, start, maxLength);

    const float background = std::max(0.f, style.bodyWidth);
    const float playable = background - std::clamp(style.borderWidth, 0.f, background);
    const float hint = std::clamp(style.hintWidth, 0.f, playable);

    LinePath cut;
    const LinePath* path = &source;
    if (!(start <= kEpsilon && std::fabs(end - maxLength) <= kEpsilon)) {
        // SliderBody.fitToCachedPath: also keeps the last point.
        const LinePath raw = source.cutPath(start, end);
        const Vec2f* prev = nullptr;
        for (size_t i = 0; i < raw.size(); ++i) {
            if (!prev || i == raw.size() - 1 || distance(*prev, raw[i]) > 0.01f) {
                cut.add(raw[i]);
                prev = &raw[i];
            }
        }
        cut.measure();
        path = &cut;
    }

    if (style.hintVisible) buildLineTriangles(*path, hint, layers.hint);
    buildLineTriangles(*path, playable, layers.body);
    buildLineTriangles(*path, background, layers.border);
    return layers;
}

LinePath toRenderPath(const SliderPath& sliderPath, int mapActualWidth, int mapActualHeight, bool snakingOutSliders) {
    // convertSliderPath(Slider): osu!px -> screen px.
    const float widthScale = static_cast<float>(mapActualWidth) / 512;
    const float heightScale = static_cast<float>(mapActualHeight) / 384;
    const auto& calculated = sliderPath.calculatedPath();

    LinePath render;
    if (calculated.empty()) return render;

    // osu!stable keeps only points 6 osu!px apart (32 for linear paths) unless snaking out is on.
    int threshold = 0;
    if (!snakingOutSliders) threshold = sliderPath.pathType == SliderPathType::Linear ? 32 : 6;
    const float thresholdSquared = static_cast<float>(threshold * threshold);
    const float invX = static_cast<float>(512) / mapActualWidth;
    const float invY = static_cast<float>(384) / mapActualHeight;
    const bool isCatmull = sliderPath.pathType == SliderPathType::Catmull;
    const size_t catmullSegmentLength = static_cast<size_t>(path_approximation::CATMULL_DETAIL) * 2;

    for (size_t i = 0; i < calculated.size(); ++i) {
        const Vec2f v{calculated[i].x * widthScale, calculated[i].y * heightScale};
        if (render.size() == 0) {
            render.add(v);
            continue;
        }
        const Vec2f& last = render[render.size() - 1];
        const float dx = (v.x - last.x) * invX;
        const float dy = (v.y - last.y) * invY;
        if (dx * dx + dy * dy > thresholdSquared || i == calculated.size() - 1 ||
            (isCatmull && (i + 1) % catmullSegmentLength == 0)) {
            render.add(v);
        }
    }
    render.measure();
    return render;
}

// ---------------------------------------------------------------------------
// Reusable body meshes (snaking without rebuilding the whole slider)
// ---------------------------------------------------------------------------

namespace {

// The cut path's points, kept between calls (the renderer runs on one thread) so snaking allocates nothing.
std::vector<Vec2f>& scratchPoints() {
    static std::vector<Vec2f> points;
    return points;
}

// buildLineTriangles, also recording where each point's block starts (see SliderBodyMesh).
void buildLineTrianglesWithBlocks(const LinePath& path, float width, TriangleList& out, std::vector<size_t>& blocks) {
    out.vertices.clear();
    const size_t n = path.size();
    blocks.assign(n, 0);
    TriangleWriter w(out, width);
    if (n < 2) {
        buildLineTriangles(path, width, out);
        return;
    }
    float theta = thetaOf(path[0], path[1]);
    w.cap(path[0], theta + kPiHalf, kPi);
    w.quads(path[0], path[1]);
    float preTheta = theta;
    for (size_t i = 2; i < n; ++i) {
        const float nextTheta = thetaOf(path[i - 1], path[i]);
        blocks[i - 1] = out.vertices.size();
        w.cap(path[i - 1], preTheta - kPiHalf, nextTheta - preTheta);  // join
        w.quads(path[i - 1], path[i]);
        preTheta = nextTheta;
    }
    blocks[n - 1] = out.vertices.size();
    w.cap(path[n - 1], preTheta - kPiHalf, kPi);
}

// One layer of a partial body: the cut path is `pts` (its first and last points may be cut points; the
// rest are source points s, s+1, ...). Blocks whose join has source neighbours on both sides are copied
// from the full mesh; the rest is built here.
void rangeLayer(const std::vector<Vec2f>& pts, size_t firstSource, size_t lastSource, size_t s, float width, const TriangleList& full,
                const std::vector<size_t>& blocks, TriangleList& out) {
    out.vertices.clear();
    TriangleWriter w(out, width);
    const size_t n = pts.size();
    const float theta0 = thetaOf(pts[0], pts[1]);
    w.cap(pts[0], theta0 + kPiHalf, kPi);
    w.quads(pts[0], pts[1]);
    if (n == 2) {
        w.cap(pts[1], theta0 - kPiHalf, kPi);
        return;
    }
    // Reusable joins: pts[j] with pts[j-1] and pts[j+1] all source points.
    const size_t reuseFrom = firstSource + 1, reuseTo = lastSource >= 1 ? lastSource - 1 : 0;
    float preTheta = theta0;
    size_t j = 1;
    while (j + 1 < n) {
        if (j >= reuseFrom && j <= reuseTo && reuseFrom <= reuseTo) {
            // Source blocks k = s + j - firstSource .. up to the last reusable one, in one copy.
            const size_t kFrom = s + (j - firstSource);
            const size_t kTo = s + (reuseTo - firstSource) + 1;  // exclusive: the block after the last copied
            out.vertices.insert(out.vertices.end(), full.vertices.begin() + static_cast<std::ptrdiff_t>(blocks[kFrom]),
                                full.vertices.begin() + static_cast<std::ptrdiff_t>(blocks[kTo]));
            j = reuseTo + 1;
            preTheta = thetaOf(pts[j - 1], pts[j]);
            continue;
        }
        const float nextTheta = thetaOf(pts[j], pts[j + 1]);
        w.cap(pts[j], preTheta - kPiHalf, nextTheta - preTheta);
        w.quads(pts[j], pts[j + 1]);
        preTheta = nextTheta;
        ++j;
    }
    w.cap(pts[n - 1], preTheta - kPiHalf, kPi);
}

} // namespace

void buildSliderBodyMesh(const LinePath& source, const SliderBodyStyle& style, SliderBodyMesh& out) {
    out = SliderBodyMesh{};
    out.style = style;
    const float background = std::max(0.f, style.bodyWidth);
    const float playable = background - std::clamp(style.borderWidth, 0.f, background);
    const float hint = std::clamp(style.hintWidth, 0.f, playable);
    if (style.hintVisible) buildLineTrianglesWithBlocks(source, hint, out.full.hint, out.hintBlocks);
    buildLineTrianglesWithBlocks(source, playable, out.full.body, out.bodyBlocks);
    buildLineTrianglesWithBlocks(source, background, out.full.border, out.borderBlocks);
    out.valid = true;
}

const SliderBodyLayers& sliderBodyRange(const LinePath& source, const SliderBodyMesh& mesh, float startLength, float endLength,
                                        SliderBodyLayers& scratch) {
    constexpr float kEpsilon = 0.001f;
    const float maxLength = source.maxLength();
    const float start = std::clamp(startLength, 0.f, maxLength);
    const float end = std::clamp(endLength, start, maxLength);
    if (source.size() < 2 || (start <= kEpsilon && std::fabs(end - maxLength) <= kEpsilon)) return mesh.full;

    // The cut path as buildSliderBody makes it: the point at `start`, the source points strictly after it
    // up to `end`, and the point at `end`. A cut point within 0.01 of its neighbouring source point is
    // dropped (the source point stands in for it).
    const size_t s = static_cast<size_t>(source.binarySearch(start) + 1);
    const size_t e = static_cast<size_t>(source.binarySearch(end));
    std::vector<Vec2f>& pts = scratchPoints();
    pts.clear();
    const Vec2f a = source.atLength(start), z = source.atLength(end);
    size_t firstSource;
    if (s <= e && distance(a, source[s]) <= 0.01f) {
        firstSource = 0;
    } else {
        pts.push_back(a);
        firstSource = 1;
    }
    for (size_t i = s; i <= e; ++i) pts.push_back(source[i]);
    const size_t lastSource = pts.empty() ? 0 : pts.size() - 1;
    const bool anySource = s <= e;
    if (!anySource || distance(z, pts.back()) > 0.01f) pts.push_back(z);
    if (pts.size() < 2 || !anySource) {
        scratch = buildSliderBody(source, mesh.style, startLength, endLength);
        return scratch;
    }

    const float background = std::max(0.f, mesh.style.bodyWidth);
    const float playable = background - std::clamp(mesh.style.borderWidth, 0.f, background);
    const float hint = std::clamp(mesh.style.hintWidth, 0.f, playable);
    if (mesh.style.hintVisible) rangeLayer(pts, firstSource, lastSource, s, hint, mesh.full.hint, mesh.hintBlocks, scratch.hint);
    else scratch.hint.vertices.clear();
    rangeLayer(pts, firstSource, lastSource, s, playable, mesh.full.body, mesh.bodyBlocks, scratch.body);
    rangeLayer(pts, firstSource, lastSource, s, background, mesh.full.border, mesh.borderBlocks, scratch.border);
    return scratch;
}

} // namespace odv::gfx
