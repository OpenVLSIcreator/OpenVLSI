#pragma once
// Shapes as areas: joined, subtracted, grown and drawn again, exactly, in whole database units.
// ponytail: right-angled shapes only (regionOf says when one is not); a sweep over slanted edges is the upgrade.
#include "layout/pcell.h"

#include <optional>
#include <vector>

namespace layout {

using Region = std::vector<Rect>;  // no two overlap, and none touches another at its side: only above or below
enum class Op { And, Or, Not, Xor };

std::optional<Region> regionOf(const oadb::LayoutShape& s);  // a polygon's or a path's area; none for a text, a slanted side or a round end
Region combine(const Region& a, const Region& b, Op op);      // Not: a without b. Any rectangles will do for a and b
Region sized(const Region& r, int64_t by);                    // every side moved out by so much, or in
// The area as polygons without holes: one with a hole is cut in pieces that touch
std::vector<oadb::LayoutShape> shapesOf(const Region& r, const LayerKey& layer);

}  // namespace layout
