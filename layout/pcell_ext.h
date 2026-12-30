#pragma once
// Extended kit-driven RF & narrow-finger PCell generators (Virtuoso Layout-XL layer).
// Strictly PDK-neutral: caller passes layer numbers and physical rules in database units (1 dbu = 1 nm default).
#include "layout/pcell.h"

#include <cstdint>
#include <string>

namespace layout {

struct SpiralInductorSpec {
    int topLayer = 20;
    int underpassLayer = 18;
    int viaLayer = 19;
    int datatype = 0;
    int64_t innerRadiusDbu = 20000;   // 20 um
    int64_t traceWidthDbu = 2000;     // 2 um
    int64_t traceSpaceDbu = 2000;     // 2 um
    int turns = 3;
};

struct SpiralInductorResult {
    Generated layout;
    double estInductanceNh = 0.0;     // Modified Wheeler planar spiral formula
    double outerWidthUm = 0.0;
};

struct MomCapSpec {
    int metalLayer = 10;
    int datatype = 0;
    int fingers = 8;                  // >= 2
    int64_t fingerLenDbu = 10000;     // 10 um
    int64_t fingerWidthDbu = 300;     // 0.3 um
    int64_t fingerSpaceDbu = 300;     // 0.3 um
    int64_t busWidthDbu = 500;        // 0.5 um
};

struct MomCapResult {
    Generated layout;
    double estCapFf = 0.0;            // first-order fringe estimate (eps_r=3.9, t=0.4 um)
};

struct DogboneMosSpec {
    int activeLayer = 1;
    int polyLayer = 2;
    int contactLayer = 3;
    int metal1Layer = 4;
    int datatype = 0;
    int64_t channelWidthDbu = 120;    // narrow finger < contact + 2*enc
    int64_t gateLengthDbu = 130;
    int64_t contactSizeDbu = 160;
    int64_t enclosureDbu = 60;
    int64_t gatePolyExtDbu = 180;
    int64_t sToGateSpaceDbu = 200;
};

SpiralInductorResult spiralInductorCell(const SpiralInductorSpec& spec);
MomCapResult momFringeCapCell(const MomCapSpec& spec);
Generated dogboneMosCell(const DogboneMosSpec& spec);

}  // namespace layout
