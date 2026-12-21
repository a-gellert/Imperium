#include "math/geometry.hpp"
#include "foundation/test.hpp"

using namespace sim::math;

SIM_TEST(headings_normalize_and_rotate) {
    SIM_CHECK_EQ(normalize_heading(-1), 359999);
    SIM_CHECK_EQ(normalize_heading(360000), 0);
    SIM_CHECK_EQ(normalize_heading(725000), 5000);
    // normalized to [-180000, 180000): a half turn resolves to -180000
    SIM_CHECK_EQ(heading_delta(90000, 270000), -180000);
    SIM_CHECK_EQ(heading_delta(270000, 90000), -180000);
    SIM_CHECK_EQ(heading_delta(350000, 10000), 20000);
    bool reached = false;
    SIM_CHECK_EQ(rotate_toward(90000, 90000, 2250, reached), 90000);
    SIM_CHECK(reached);
    SIM_CHECK_EQ(rotate_toward(0, 90000, 2250, reached), 2250);
    SIM_CHECK(!reached);
    // 45 deg/s at 50 ms = 2.25 deg = 2250 millidegrees per tick.
    SIM_CHECK_EQ(rotate_toward(0, 45000, 2250, reached), 2250);
    SIM_CHECK_EQ(rotate_toward(88000, 90000, 2250, reached), 90000);
    SIM_CHECK(reached);
}

SIM_TEST(direction_table) {
    SIM_CHECK_EQ(kDirectionTableVersion, 1U);
    SIM_CHECK_EQ(kDirCount, 4096U);
    const Vec2 north = dir_vector(dir_index_from_heading(90000));
    SIM_CHECK_EQ(north.x, 0);
    SIM_CHECK_EQ(north.y, 1000000000LL);
    const Vec2 south = heading_vector(270000);
    SIM_CHECK_EQ(south.x, 0);
    SIM_CHECK_EQ(south.y, -1000000000LL);
    const Vec2 east = heading_vector(0);
    SIM_CHECK_EQ(east.x, 1000000000LL);
    SIM_CHECK_EQ(east.y, 0);
    SIM_CHECK_EQ(heading_from_dir_index(1024), 90000);
    SIM_CHECK_EQ(heading_from_dir_index(3072), 270000);
    SIM_CHECK_EQ(heading_from_dir_index(0), 0);
    SIM_CHECK_EQ(heading_between(Vec2{0, 0}, Vec2{0, -100}), 270000);
    SIM_CHECK_EQ(heading_between(Vec2{0, 0}, Vec2{100, 0}), 0);
}

SIM_TEST(isqrt) {
    SIM_CHECK_EQ(isqrt_u64(0), 0ULL);
    SIM_CHECK_EQ(isqrt_u64(1), 1ULL);
    SIM_CHECK_EQ(isqrt_u64(15), 3ULL);
    SIM_CHECK_EQ(isqrt_u64(16), 4ULL);
    SIM_CHECK_EQ(isqrt_u64(1000000000000ULL), 1000000ULL);
}

SIM_TEST(rect_overlap_and_gap) {
    // Two 40x8 line formations side by side, 46 m apart: no overlap.
    const Rect a = make_rect(82000, 54000, 20000, 4000, 90000);
    const Rect b = make_rect(128000, 54000, 20000, 4000, 90000);
    SIM_CHECK(!rects_overlap(a, b));
    SIM_CHECK_EQ(rect_gap_mm(a, b), 6000);
    // Same centres would overlap and have zero gap.
    SIM_CHECK(rects_overlap(a, make_rect(82000, 54000, 20000, 4000, 90000)));
    SIM_CHECK_EQ(rect_gap_mm(a, make_rect(82000, 54000, 20000, 4000, 90000)), 0);
    // Facing rectangles with centres 13 m apart along Y: edges at y=124 m and y=129 m.
    const Rect s = make_rect(105000, 120000, 20000, 4000, 90000);
    const Rect t = make_rect(105000, 133000, 20000, 4000, 270000);
    SIM_CHECK(!rects_overlap(s, t));
    SIM_CHECK_EQ(rect_gap_mm(s, t), 5000);
    SIM_CHECK(rect_contains(s, Vec2{105000, 120000}));
    SIM_CHECK(!rect_contains(s, Vec2{105000, 125000}));
}

SIM_TEST(rotated_rects_overlap_diagnostic) {
    const Rect a = make_rect(105000, 119999, 20000, 4000, 256000);
    const Rect b = make_rect(105008, 119968, 20000, 4000, 283000);
    SIM_CHECK(rects_overlap(a, b));
    const Rect c = make_rect(104869, 120472, 20000, 4000, 285000);
    SIM_CHECK(rects_overlap(a, c));
    SIM_CHECK_EQ(rect_gap_mm(a, make_rect(105000, 130000, 20000, 4000, 256000)) > 0, true);
}

SIM_TEST(segments_and_crossings) {
    // Cavalry crossing y = 120 between ticks 612 and 613 at x = 270 m.
    const Vec2 line_a{245000, 120000};
    const Vec2 line_b{295000, 120000};
    SIM_CHECK(!segment_crosses_segment(Vec2{270000, 120080}, Vec2{270000, 120080}, line_a, line_b));
    SIM_CHECK(!segment_crosses_segment(Vec2{270000, 120160}, Vec2{270000, 120080}, line_a, line_b));
    SIM_CHECK(segment_crosses_segment(Vec2{270000, 120080}, Vec2{270000, 119920}, line_a, line_b));
    SIM_CHECK(!segment_crosses_segment(Vec2{240000, 120080}, Vec2{240000, 119920}, line_a, line_b));
    SIM_CHECK(segments_intersect(Vec2{0, 0}, Vec2{10, 10}, Vec2{0, 10}, Vec2{10, 0}));
    SIM_CHECK(!segments_intersect(Vec2{0, 0}, Vec2{10, 0}, Vec2{0, 10}, Vec2{10, 10}));
    const Rect r = make_rect(105000, 120000, 20000, 4000, 90000);
    SIM_CHECK(segment_intersects_rect(Vec2{105000, 0}, Vec2{105000, 240000}, r));
    SIM_CHECK(!segment_intersects_rect(Vec2{150000, 0}, Vec2{150000, 240000}, r));
}

SIM_TEST_MAIN("sim_math")
