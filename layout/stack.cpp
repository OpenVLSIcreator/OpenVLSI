#include "layout/stack.h"

#include <algorithm>

namespace layout {
std::map<LayerKey, Level> stackOf(const Tech& t) {
    std::map<LayerKey, Level> out;
    std::vector<std::pair<double, double>> at;  // each metal's
    for (size_t k = 0; k < t.metals.size(); ++k) {
        const TechMetal& m = t.metals[k];
        const double low = m.height > 0 ? m.height : k ? at.back().second + 0.6 : 0.9;
        at.push_back({low, low + (m.thickness > 0 ? m.thickness : 0.4)});
        out[m.layer] = {m.name, at[k].first, at[k].second, Level::kMetal, (int)k};
        for (const TechLayer& l : t.layers)  // the metal a foundry fills gaps with is metal too
            if (l.name == m.name + ".filler") out[{l.layer, l.datatype}] = {l.name, at[k].first, at[k].second, Level::kMetal, (int)k};
    }
    const auto metal = [&](int k) { return k >= 0 && k < (int)at.size(); };
    for (const TechVia& v : t.vias)
        if (metal(v.lower) && metal(v.upper)) out[v.cutLayer] = {v.name, at[v.lower].second, std::max(at[v.lower].second, at[v.upper].first), Level::kCut, v.lower};
    if (at.empty()) return out;
    const double first = at[0].first, gate = std::min(0.2, first / 3);  // a gate's top
    const auto named = [&](const LayerKey& k, const char* other) {
        for (const TechLayer& l : t.layers) if (LayerKey{l.layer, l.datatype} == k) return l.name;
        return std::string(other);
    };
    if (t.planar) {
        const DeviceRules& d = *t.planar;
        if (d.well) out[*d.well] = {named(*d.well, "well"), -1.2, -0.3, Level::kSilicon};
        out[d.active] = {named(d.active, "active"), -0.3, 0, Level::kSilicon};
        out[d.gate] = {named(d.gate, "gate"), 0.01, gate, Level::kGate};
        out[d.contact] = {named(d.contact, "contact"), 0, first, Level::kCut};
    }
    for (const DeviceSpec& d : t.devices) {
        if (d.make == "resistor" && !out.count(d.strip)) out[d.strip] = {named(d.strip, "strip"), 0.01, gate, Level::kGate};
        if (d.make != "capacitor" || !metal(d.bottom) || !metal(d.top)) continue;
        const double low = at[d.bottom].second, high = at[d.top].first, plate = std::min(0.15, (high - low) / 4);
        if (high <= low) continue;
        if (!out.count(d.plate)) out[d.plate] = {named(d.plate, "plate"), low + plate / 3, low + plate, Level::kPlate, d.bottom};
        if (!out.count(d.cut)) out[d.cut] = {named(d.cut, "cut"), low + plate, high, Level::kCut, d.bottom};
    }
    return out;
}
}  // namespace layout
