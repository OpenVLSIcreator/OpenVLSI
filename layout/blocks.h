// Wires as blocks: a layout raised by its process's heights, a few examples and packages to look at, and a cut through them with the field about its conductors.
#pragma once
#include "layout/field.h"
#include "layout/tech.h"
#include "oadb/oadb.h"

#include <QString>

#include <string>
#include <vector>

namespace layout {

struct Box3D {
    QString label;
    QString layerName;
    int metalIndex = 0;       // -1 = substrate/poly/via, 0..N = metal level
    bool isVia = false;
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;  // um
    double z0 = 0.0, z1 = 0.0;                      // um
    double sheetOhm = 0.08;
    QString color;  // #rrggbb
};

struct CutSliceResult {
    double cutCoordUm = 0.0;
    bool cutAlongX = true;   // true: Y = cutCoordUm (X-Z section); false: X = cutCoordUm (Y-Z section)
    std::vector<Bar> bars;
    std::vector<QString> barLabels;
    std::vector<double> barSheetOhm;
    std::vector<QString> barColors;
    int more = 0;  // conductors the cut meets and the field leaves out, for it is solved for twelve
    CrossSectionField field;
    QString error;
};

std::vector<Box3D> buildPreset3DLayout(int presetIndex);
std::vector<Box3D> extrudeCellView3D(oadb::Workspace& ws,
                                     const std::string& lib,
                                     const std::string& cell,
                                     const std::string& view,
                                     const Tech* tech = nullptr);
CutSliceResult sliceAndSolveCrossSection(const std::vector<Box3D>& boxes,
                                         double cutFrac01,
                                         bool cutAlongX,
                                         double epsR,
                                         int excitedBar = 0);
// 0 a die on its package, 1 memory beside logic on silicon, 2 a stack of memory, 3 two dies face to face
std::vector<Box3D> packageBlocks(int mode);

}  // namespace layout
