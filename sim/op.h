#pragma once
// A run's operating point, where the design is drawn: node voltages, source currents, and each transistor's bias as the simulator gives it.
//
// An .op run asks TreeSPICE for its devices' values (.options savedevices; acutesim_engine/docs/device-values.md): threshold and saturation voltage are the model's,
// conductances and capacitances the derivatives of the currents and charges of the device's terminals. A run that did not ask, and a time of a transient, have none:
// there each transistor is simulated by itself, its terminals held at the run's node voltages.
#include "oadb/oadb.h"

#include <QJsonArray>
#include <QJsonObject>

#include <chrono>
#include <string>

namespace sim {

// The card that asks for them, for a deck with these cards: "" when it has no .op, or where TreeSPICE does not take it (.step, the hierarchical path)
std::string deviceValuesCard(const std::string& cards);

// The newest run directory under root of this design that holds what is wanted: a transient, or (transient false) an operating point; "" when none
std::string lastRun(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view, const std::string& root, bool transient);

// Where a schematic is in the newest run under root whose design holds it: [{library, cell, view (the design), run, instance ("X1/X2"; "" the design itself)}], in the design's order
QJsonArray places(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view, const std::string& root, bool transient);

// {run, time (a transient's), stale (the design has changed since), nodes: {name: V}, currents: {source: A}, devices: [...], not_available: [what some device's model does not give], note}
// A transistor: {name, cell, kind "mos", id, ig, is, ib, vgs, vds, vbs, vth, vov, vdsat, region, exchanged, gm, gds, gmb, gm_id, cgg, cgs, cgd, cgb, cdd, css, cdb, csb}; a bipolar one:
// {name, cell, kind "bjt", ic, ib, ie, vbe, vbc, vce, beta, gm, go, gpi, cbb, cbe, cbc}; or {name, cell, error}. Voltages and currents are signed as they are (a p device's
// are negative, its threshold too), currents into the terminals. region goes by vov = vgs - vth of the terminal that acts as the source, in the device's own sense:
//   off          below -10 kT/q (0.26 V under threshold at 27 C)
//   weak         from there to 0
//   linear       above 0, and |vds| below vdsat
//   saturation   above 0, and |vds| at vdsat or more
// instance: "X1/X2", what is inside that place of the design, by the names in its own schematic; "" the whole design, by the names from its top.
// time "": the operating point. Throws with the reason.
QJsonObject operatingPoint(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view, const std::string& run,
                           const std::string& time, const std::string& instance, const std::string& simulator, std::chrono::seconds timeout);

}  // namespace sim
