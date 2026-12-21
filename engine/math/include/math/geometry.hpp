#pragma once
// Integer geometry for the 2D tactical layer.
// Coordinates are millimetres, headings are millidegrees CCW from +X.
// Direction vectors are rounded to the discrete table (table version 1).

#include <cstdint>

#include "math/direction_table.inc"

namespace sim::math {

struct Vec2 {
    std::int64_t x = 0;
    std::int64_t y = 0;
};

inline bool operator==(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(Vec2 a, Vec2 b) { return !(a == b); }
inline Vec2 operator+(Vec2 a, Vec2 b) { return Vec2{a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return Vec2{a.x - b.x, a.y - b.y}; }

constexpr std::int32_t kFullTurnMdeg = 360000;
constexpr std::int32_t kHalfTurnMdeg = 180000;

// Wraps any millidegree value to [0, 360000).
std::int32_t normalize_heading(std::int64_t mdeg);
// Signed shortest rotation from `from` to `to`, in [-180000, 180000).
std::int32_t heading_delta(std::int32_t from, std::int32_t to);

std::uint16_t dir_index_from_heading(std::int32_t mdeg);
std::int32_t heading_from_dir_index(std::uint16_t idx);
// Unit vector scaled by 1e9 (kDirScale).
Vec2 dir_vector(std::uint16_t idx);
Vec2 heading_vector(std::int32_t mdeg);

// Rotates heading toward desired by at most max_step. Sets reached when the
// desired heading is attained this call.
std::int32_t rotate_toward(std::int32_t heading, std::int32_t desired, std::int32_t max_step, bool& reached);

// Closest discrete-table heading to the direction (to - from). Returns 0 when equal.
std::int32_t heading_between(Vec2 from, Vec2 to);

std::uint64_t isqrt_u64(std::uint64_t v);

// Returns the unit vector (Q1e9) of delta and writes its integer length in mm.
Vec2 unit_dir(Vec2 delta, std::int64_t& length_mm);

// Oriented rectangle: half_w along the right axis, half_d along the forward axis.
struct Rect {
    Vec2 center;
    std::int64_t half_w = 0;
    std::int64_t half_d = 0;
    std::int32_t heading_mdeg = 0;
};

Rect make_rect(std::int64_t cx, std::int64_t cy, std::int64_t half_w, std::int64_t half_d, std::int32_t heading_mdeg);

bool rects_overlap(const Rect& a, const Rect& b);
bool rect_contains(const Rect& r, Vec2 p);
// Upper-bound approximation of the Euclidean gap between two rectangles,
// measured along the centre-to-centre direction (0 when they overlap).
std::int64_t rect_gap_mm(const Rect& a, const Rect& b);
std::int64_t rect_center_dist_mm(const Rect& a, const Rect& b);
// Support radius of the rectangle along a unit axis (Q1e9), in mm.
std::int64_t support_radius_mm(const Rect& r, Vec2 unit_axis_q1e9);

std::int64_t cross(Vec2 a, Vec2 b);

bool point_in_rect(const Rect& r, Vec2 p);

bool segments_intersect(Vec2 a, Vec2 b, Vec2 c, Vec2 d);
// True when the moving point p0 -> p1 properly crosses the segment a-b.
bool segment_crosses_segment(Vec2 p0, Vec2 p1, Vec2 a, Vec2 b);
bool segment_intersects_rect(Vec2 p0, Vec2 p1, const Rect& r);

// Vector helpers.
inline std::int64_t dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }

}  // namespace sim::math
