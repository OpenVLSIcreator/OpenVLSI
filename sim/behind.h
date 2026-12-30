#pragma once
// The curves behind a number: which waveforms a calculator expression read it from, and where on their scale. It goes by the expression alone:
//   dB20(value(VF(out), 10))   dB20(VF(out)), at 10
//   ugf(VF(out))               dB20(VF(out)), at the crossing; a phase margin its phase too
//   delay(VT(a), 1, VT(b), 1)  VT(a) and VT(b), at the two crossings
//   VOP(out) * 2               none: an operating point is one number
#include "sim/calc.h"

#include <string>
#include <utility>
#include <vector>

namespace sim {

struct Behind {
    std::vector<std::string> waves;                      // calculator expressions, each a waveform
    std::vector<std::pair<std::string, double>> places;  // where the number was read: on which of them, and where on its scale; none for a mean and the like
};
// An expression that is a waveform is behind itself. A number that could not be had (no crossing) still has its curves. Throws on one that cannot be read
Behind behind(const std::string& expression, const Lookup& lookup);

}  // namespace sim
