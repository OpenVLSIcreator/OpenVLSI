#include "app/power_intent.h"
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

    app::PowerIntentModel m;
    m.domains.append({"PD_CORE", "VDD_CORE", "VSS", {"u_core"}, true, "0", true});
    m.pst.append({"ON", {{"VDD_CORE", "on_1v2"}}, true});
    m.pst.append({"BAD", {{"VDD_CORE", "over"}}, false});

    QString err;
    check(m.validate(&err), "model valid");
    const QString upf = m.exportUpf();
    check(upf.contains("create_power_domain PD_CORE") && upf.contains("set_isolation") && upf.contains("-illegal"), "UPF exported cleanly");

    app::PowerIntentModel rt;
    check(app::PowerIntentModel::fromJson(m.toJson(), &rt, &err) && rt.domains.size() == 1 && rt.pst.size() == 2, "JSON round-trip");

    app::PowerIntentWidget w;
    w.setModel(m);
    check(w.stateJson().value("upf").toString().contains("set_retention"), "stateJson includes UPF");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
