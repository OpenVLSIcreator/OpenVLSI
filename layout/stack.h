// Where a process's layers lie, one above the other: what a 3D view raises a layout by.
#pragma once
#include "layout/tech.h"

#include <map>

namespace layout {
struct Level {
    std::string name;
    double z0 = 0, z1 = 0;  // um above the silicon's surface; below it for what is in the silicon
    enum Kind { kSilicon, kGate, kCut, kMetal, kPlate } kind = kMetal;
    int metal = -1;         // which, or for a cut the one below it
};
// Metals and the cuts between them by the kit's heights (or, where it gives none, a height like most processes'), the rest by what they are: wells and diffusion
// in the silicon, gates on it, contacts from it to the first metal, a capacitor's plate between its metals. A layer with no thickness of its own (an implant, a
// marker, a text) is not here.
std::map<LayerKey, Level> stackOf(const Tech& t);
}  // namespace layout
