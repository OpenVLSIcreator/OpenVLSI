#include "app/mmmc_editor.h"
#include <QApplication>
#include <QTemporaryFile>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    app::MmmcConfig cfg;
    cfg.views.append({"func_ss", "func", "dc_ss", "lib_ss", "rc_max", true, false});
    cfg.views.append({"func_ff", "func", "dc_ff", "lib_ff", "rc_min", false, true});

    QString err;
    app::MmmcEditorWidget w;
    check(w.setConfig(cfg, &err), "valid MMMC config accepted");
    const QString tcl = cfg.exportTcl();
    check(tcl.contains("-setup {func_ss}") && tcl.contains("-hold {func_ff}"), "setup/hold views emitted in Tcl");

    app::MmmcConfig rt;
    check(app::MmmcConfig::fromJson(cfg.toJson(), &rt, &err) && rt.views.size() == 2, "MMMC JSON round-trip");
    QTemporaryFile jf("mmmc_XXXXXX.json"), tf("mmmc_XXXXXX.tcl");
    if (jf.open() && tf.open()) {
        check(w.saveConfigJson(jf.fileName()), "saves MMMC JSON file");
        app::MmmcEditorWidget w2;
        check(w2.loadConfigJson(jf.fileName(), &err) && w2.config().views.size() == 2, "loads MMMC JSON file");
        check(w.exportTclFile(tf.fileName()), "exports MMMC Tcl file");
    } else check(false, "failed to create temp MMMC files");
    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
