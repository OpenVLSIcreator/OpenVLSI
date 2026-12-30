#include "app/static_erc.h"
#include "app/theme.h"

#include <QApplication>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    const QList<app::MosDevice> devs = {
        {"M_float", false, "g_flt", "vdd", "gnd", "gnd", 0.4, 1.32},
        {"M_ov", false, "v_hi", "gnd", "gnd", "gnd", 0.4, 1.32},
        {"M_well", false, "vdd", "v_neg", "gnd", "gnd", 0.4, 1.32},
        {"M_pass", false, "vdd", "vdd", "gnd", "gnd", 0.4, 1.32},
    };
    const QList<app::PowerMode> modes = {
        {"active", {{"vdd", 1.2}, {"gnd", 0.0}, {"v_hi", 1.8}, {"v_neg", -0.5}}},
        {"sleep", {{"vdd", 0.6}, {"gnd", 0.0}}},
    };
    const auto viols = app::runStaticErc(devs, modes);
    bool sawFloat = false, sawOv = false, sawWell = false;
    for (const auto& v : viols) {
        if (v.rule == "floating_gate") sawFloat = true;
        if (v.rule == "overvoltage") sawOv = true;
        if (v.rule == "well_bias") sawWell = true;
    }
    check(sawFloat && sawOv && sawWell, "detected floating_gate, overvoltage, and well_bias");

    app::StaticErcWidget w;
    w.setResults(viols);
    w.setModeFilter("sleep");
    check(w.visibleRowCount() < viols.size(), "mode filter narrows displayed violations");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
