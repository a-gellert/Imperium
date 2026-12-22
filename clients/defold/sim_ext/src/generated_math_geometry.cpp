#include "math/geometry.hpp"

#include <algorithm>
#include <cstdlib>

namespace sim::math {

namespace {
// Forward unit vector Q1e9 of a heading (uses the discrete table).
inline Vec2 fwd_q(std::int32_t heading_mdeg) {
    return dir_vector(dir_index_from_heading(heading_mdeg));
}

// Right unit vector Q1e9 = forward rotated by -90 degrees: (fy, -fx).
inline Vec2 right_q(std::int32_t heading_mdeg) {
    const Vec2 f = fwd_q(heading_mdeg);
    return Vec2{f.y, -f.x};
}

inline std::int64_t abs64(std::int64_t v) { return v < 0 ? -v : v; }

int sign64(std::int64_t v) { return v > 0 ? 1 : (v < 0 ? -1 : 0); }
}  // namespace

std::int32_t normalize_heading(std::int64_t mdeg) {
    mdeg %= kFullTurnMdeg;
    if (mdeg < 0) mdeg += kFullTurnMdeg;
    return static_cast<std::int32_t>(mdeg);
}

std::int32_t heading_delta(std::int32_t from, std::int32_t to) {
    std::int64_t d = static_cast<std::int64_t>(normalize_heading(to)) - normalize_heading(from);
    if (d >= kHalfTurnMdeg) d -= kFullTurnMdeg;
    if (d < -kHalfTurnMdeg) d += kFullTurnMdeg;
    return static_cast<std::int32_t>(d);
}

std::uint16_t dir_index_from_heading(std::int32_t mdeg) {
    const std::int64_t h = normalize_heading(mdeg);
    const std::int64_t idx = (h * static_cast<std::int64_t>(kDirCount) + kHalfTurnMdeg) / kFullTurnMdeg;
    return static_cast<std::uint16_t>(idx % kDirCount);
}

std::int32_t heading_from_dir_index(std::uint16_t idx) {
    const std::int64_t h = (static_cast<std::int64_t>(idx % kDirCount) * kFullTurnMdeg + kDirCount / 2) / kDirCount;
    return static_cast<std::int32_t>(h % kFullTurnMdeg);
}

Vec2 dir_vector(std::uint16_t idx) {
    const DirEntry& e = kDirectionTable[idx % kDirCount];
    return Vec2{e.cos_q, e.sin_q};
}

Vec2 heading_vector(std::int32_t mdeg) { return dir_vector(dir_index_from_heading(mdeg)); }

std::int32_t rotate_toward(std::int32_t heading, std::int32_t desired, std::int32_t max_step, bool& reached) {
    const std::int32_t delta = heading_delta(heading, desired);
    if (std::abs(delta) <= max_step) {
        reached = true;
        return normalize_heading(desired);
    }
    reached = false;
    return normalize_heading(static_cast<std::int64_t>(heading) + (delta > 0 ? max_step : -max_step));
}

std::uint64_t isqrt_u64(std::uint64_t v) {
    // Bit-by-bit integer square root (deterministic, no floating point).
    std::uint64_t res = 0;
    std::uint64_t bit = 1ULL << 62;
    while (bit > v) bit >>= 2;
    std::uint64_t n = v;
    while (bit != 0) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

std::int32_t heading_between(Vec2 from, Vec2 to) {
    const std::int64_t dx = to.x - from.x;
    const std::int64_t dy = to.y - from.y;
    if (dx == 0 && dy == 0) return 0;
    // Maximise the dot product with the discrete table (ties: smaller index). Along the circle it has one
    // peak, so a sparse look at the table finds the place and only its surroundings are searched in full.
    constexpr std::uint32_t kSparse = 64;
    static_assert(kDirCount % kSparse == 0, "the sparse steps must close the circle");
    std::int64_t best = INT64_MIN;
    std::uint32_t best_idx = 0;
    auto look = [&](std::uint32_t i) {
        const DirEntry& e = kDirectionTable[i];
        const std::int64_t d = dx * static_cast<std::int64_t>(e.cos_q) + dy * static_cast<std::int64_t>(e.sin_q);
        if (d > best || (d == best && i < best_idx)) {
            best = d;
            best_idx = i;
        }
    };
    for (std::uint32_t i = 0; i < kDirCount; i += kSparse) look(i);
    const std::uint32_t around = best_idx + kDirCount;
    for (std::uint32_t i = around - kSparse; i <= around + kSparse; ++i) look(i % kDirCount);
    return heading_from_dir_index(static_cast<std::uint16_t>(best_idx));
}

Vec2 unit_dir(Vec2 delta, std::int64_t& length_mm) {
    const std::uint64_t len = isqrt_u64(static_cast<std::uint64_t>(delta.x) * static_cast<std::uint64_t>(delta.x) +
                                        static_cast<std::uint64_t>(delta.y) * static_cast<std::uint64_t>(delta.y));
    length_mm = static_cast<std::int64_t>(len);
    if (len == 0) return Vec2{0, 0};
    const std::int64_t scale = static_cast<std::int64_t>(kDirScale);
    return Vec2{(delta.x * scale) / static_cast<std::int64_t>(len), (delta.y * scale) / static_cast<std::int64_t>(len)};
}

Rect make_rect(std::int64_t cx, std::int64_t cy, std::int64_t half_w, std::int64_t half_d, std::int32_t heading_mdeg) {
    Rect r;
    r.center = Vec2{cx, cy};
    r.half_w = half_w;
    r.half_d = half_d;
    r.heading_mdeg = normalize_heading(heading_mdeg);
    return r;
}

std::int64_t support_radius_mm(const Rect& r, Vec2 unit_axis_q1e9) {
    const Vec2 right = right_q(r.heading_mdeg);
    const Vec2 fwd = fwd_q(r.heading_mdeg);
    const std::int64_t s = kDirScale;
    const std::int64_t along_right = ((dot(right, unit_axis_q1e9) / s) * r.half_w) / s;
    const std::int64_t along_fwd = ((dot(fwd, unit_axis_q1e9) / s) * r.half_d) / s;
    return abs64(along_right) + abs64(along_fwd);
}

bool rects_overlap(const Rect& a, const Rect& b) {
    const Vec2 axes[4] = {right_q(a.heading_mdeg), fwd_q(a.heading_mdeg), right_q(b.heading_mdeg), fwd_q(b.heading_mdeg)};
    const Vec2 diff = b.center - a.center;
    for (const Vec2& axis : axes) {
        const std::int64_t d = abs64(dot(diff, axis));
        const std::int64_t ra = support_radius_mm(a, axis);
        const std::int64_t rb = support_radius_mm(b, axis);
        // d is scaled by kDirScale (unit axis), ra/rb are plain millimetres.
        if (d >= (ra + rb) * kDirScale) return false;  // touching (d == sum) is not overlap
    }
    return true;
}

bool rect_contains(const Rect& r, Vec2 p) {
    const Vec2 d = p - r.center;
    const std::int64_t s = kDirScale;
    return abs64(dot(d, right_q(r.heading_mdeg))) <= r.half_w * s &&
           abs64(dot(d, fwd_q(r.heading_mdeg))) <= r.half_d * s;
}

bool point_in_rect(const Rect& r, Vec2 p) { return rect_contains(r, p); }

std::int64_t rect_center_dist_mm(const Rect& a, const Rect& b) {
    const std::int64_t dx = b.center.x - a.center.x;
    const std::int64_t dy = b.center.y - a.center.y;
    return static_cast<std::int64_t>(isqrt_u64(static_cast<std::uint64_t>(dx * dx + dy * dy)));
}

namespace {
Vec2 rect_right(const Rect& r) {
    const Vec2 f = heading_vector(r.heading_mdeg);
    return Vec2{f.y, -f.x};
}
void rect_corners(const Rect& r, Vec2 out[4]) {
    const Vec2 right = rect_right(r);
    const Vec2 fwd = heading_vector(r.heading_mdeg);
    const std::int64_t s = kDirScale;
    const std::int64_t rw = r.half_w;
    const std::int64_t fd = r.half_d;
    out[0] = Vec2{r.center.x + (right.x * rw + fwd.x * fd) / s, r.center.y + (right.y * rw + fwd.y * fd) / s};
    out[1] = Vec2{r.center.x + (right.x * rw - fwd.x * fd) / s, r.center.y + (right.y * rw - fwd.y * fd) / s};
    out[2] = Vec2{r.center.x + (-right.x * rw - fwd.x * fd) / s, r.center.y + (-right.y * rw - fwd.y * fd) / s};
    out[3] = Vec2{r.center.x + (-right.x * rw + fwd.x * fd) / s, r.center.y + (-right.y * rw + fwd.y * fd) / s};
}
std::uint64_t point_seg_dist2(Vec2 p, Vec2 a, Vec2 b) {
    const std::int64_t vx = b.x - a.x;
    const std::int64_t vy = b.y - a.y;
    const std::int64_t wx = p.x - a.x;
    const std::int64_t wy = p.y - a.y;
    const std::int64_t vv = vx * vx + vy * vy;
    if (vv == 0) return static_cast<std::uint64_t>(wx * wx + wy * wy);
    const std::int64_t t = wx * vx + wy * vy;
    std::int64_t cx = a.x;
    std::int64_t cy = a.y;
    if (t <= 0) {
        // closest is a
    } else if (t >= vv) {
        cx = b.x;
        cy = b.y;
    } else {
        // ratio in Q1e6 gives sub-millimetre precision.
        const std::int64_t ratio = (t * 1000000LL) / vv;
        cx = a.x + (vx * ratio) / 1000000LL;
        cy = a.y + (vy * ratio) / 1000000LL;
    }
    const std::int64_t dx = p.x - cx;
    const std::int64_t dy = p.y - cy;
    return static_cast<std::uint64_t>(dx * dx + dy * dy);
}
std::uint64_t seg_seg_dist2(Vec2 a, Vec2 b, Vec2 c, Vec2 d) {
    if (segments_intersect(a, b, c, d)) return 0;
    std::uint64_t best = point_seg_dist2(a, c, d);
    best = std::min(best, point_seg_dist2(b, c, d));
    best = std::min(best, point_seg_dist2(c, a, b));
    best = std::min(best, point_seg_dist2(d, a, b));
    return best;
}
}  // namespace

std::int64_t rect_gap_mm(const Rect& a, const Rect& b) {
    // Exact Euclidean distance between two convex rectangles, floored to mm.
    if (rects_overlap(a, b)) return 0;
    Vec2 ca[4];
    Vec2 cb[4];
    rect_corners(a, ca);
    rect_corners(b, cb);
    std::uint64_t best = UINT64_MAX;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            best = std::min(best, seg_seg_dist2(ca[i], ca[(i + 1) % 4], cb[j], cb[(j + 1) % 4]));
            if (best == 0) return 0;
        }
    }
    return static_cast<std::int64_t>(isqrt_u64(best));
}

std::int64_t cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }

bool segments_intersect(Vec2 a, Vec2 b, Vec2 c, Vec2 d) {
    const std::int64_t d1 = cross(b - a, c - a);
    const std::int64_t d2 = cross(b - a, d - a);
    const std::int64_t d3 = cross(d - c, a - c);
    const std::int64_t d4 = cross(d - c, b - c);
    const int s1 = sign64(d1), s2 = sign64(d2), s3 = sign64(d3), s4 = sign64(d4);
    if (s1 * s2 < 0 && s3 * s4 < 0) return true;
    // Collinear/touching endpoints.
    auto on_seg = [](Vec2 p, Vec2 q, Vec2 r) {
        return std::min(p.x, q.x) <= r.x && r.x <= std::max(p.x, q.x) && std::min(p.y, q.y) <= r.y &&
               r.y <= std::max(p.y, q.y);
    };
    if (s1 == 0 && on_seg(a, b, c)) return true;
    if (s2 == 0 && on_seg(a, b, d)) return true;
    if (s3 == 0 && on_seg(c, d, a)) return true;
    if (s4 == 0 && on_seg(c, d, b)) return true;
    return false;
}

bool segment_crosses_segment(Vec2 p0, Vec2 p1, Vec2 a, Vec2 b) {
    const std::int64_t o0 = cross(b - a, p0 - a);
    const std::int64_t o1 = cross(b - a, p1 - a);
    if (o0 == 0 || o1 == 0) {
        // Touching the line counts only when the sides actually differ; pure
        // travel along the line is not a breakthrough crossing.
        if (o0 == 0 && o1 == 0) return false;
    }
    if ((o0 > 0 && o1 > 0) || (o0 < 0 && o1 < 0)) return false;
    const std::int64_t c0 = cross(p1 - p0, a - p0);
    const std::int64_t c1 = cross(p1 - p0, b - p0);
    if ((c0 > 0 && c1 > 0) || (c0 < 0 && c1 < 0)) return false;
    return true;
}

bool segment_intersects_rect(Vec2 p0, Vec2 p1, const Rect& r) {
    if (rect_contains(r, p0) || rect_contains(r, p1)) return true;
    const Vec2 right = right_q(r.heading_mdeg);
    const Vec2 fwd = fwd_q(r.heading_mdeg);
    const std::int64_t s = kDirScale;
    const std::int64_t rw = r.half_w * s;
    const std::int64_t fd = r.half_d * s;
    const Vec2 corners[4] = {
        Vec2{r.center.x + (right.x * r.half_w + fwd.x * r.half_d) / s, r.center.y + (right.y * r.half_w + fwd.y * r.half_d) / s},
        Vec2{r.center.x + (right.x * r.half_w - fwd.x * r.half_d) / s, r.center.y + (right.y * r.half_w - fwd.y * r.half_d) / s},
        Vec2{r.center.x + (-right.x * r.half_w + fwd.x * r.half_d) / s, r.center.y + (-right.y * r.half_w + fwd.y * r.half_d) / s},
        Vec2{r.center.x + (-right.x * r.half_w - fwd.x * r.half_d) / s, r.center.y + (-right.y * r.half_w - fwd.y * r.half_d) / s},
    };
    (void)rw;
    (void)fd;
    for (int i = 0; i < 4; ++i) {
        if (segments_intersect(p0, p1, corners[i], corners[(i + 1) % 4])) return true;
    }
    return false;
}

}  // namespace sim::math
