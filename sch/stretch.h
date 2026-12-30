#pragma once
// Moving a schematic's objects with the wires on them kept attached.
#include "oadb/oadb.h"

#include <string>
#include <utility>
#include <vector>

namespace sch {

// Moves objects ((kind, key)) by (dx, dy), stretching the wires attached to them at right angles, the labels with their wires; one undo step.
// Throws, and changes nothing, when no way of drawing it keeps what is connected: pins the move itself brings together may join, as a plain move's do.
void moveStretched(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view,
                   const std::vector<std::pair<std::string, std::string>>& objects, int64_t dx, int64_t dy);

}  // namespace sch
