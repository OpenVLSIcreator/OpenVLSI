#include "app/upf_violations.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTreeWidget>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", msg);
            ++fails;
        }
    };

    // Clean model: zero diagnostics, U6 tab disabled
    app::PowerIntentModel clean;
    clean.domains.append({"PD_TOP", "VDD", "VSS", {"u_top"}, true, "0", false});
    clean.pst.append({"ON", {{"VDD", "on_1v2"}}, true});
    check(app::checkPowerIntentRules(clean).isEmpty(), "clean model has zero diagnostics");

    app::UpfCheckerWindow win;
    win.setModel(clean);
    check(!win.tabs()->isTabEnabled(1), "U6 tab disabled when zero diagnostics");

    // Faulty model: MV-001, MV-002, UPF-003, MV-003, PST-001, PST-002, PST-003
    app::PowerIntentModel bad;
    bad.domains.append({"PD_A", "", "", {}, true, "", false});
    bad.domains.append({"PD_B", "VDD_B", "VSS", {"u_b"}, false, "0", false});
    bad.pst.append({"BAD", {{"VDD_GHOST", ""}}, false});
    const auto diags = app::checkPowerIntentRules(bad);
    check(diags.size() >= 6, "detects missing supply, empty ground, empty elements, isolation clamp, illegal PST, undeclared/empty supply");

    win.setModel(bad);
    check(win.tabs()->isTabEnabled(1), "U6 tab enabled when diagnostics exist");
    check(win.tabs()->tabText(1).contains(QString::number(diags.size())), "U6 tab badge shows exact count");
    check(win.violations()->categoryTree()->topLevelItemCount() >= 3, "U4 tree groups findings into categories");
    check(win.violations()->reportPane()->toHtml().contains("cmd:set_domain_supply_net"), "U4 report includes clickable command anchor");

    // L14: Golden UPF untouched, supplemental appended
    QTemporaryDir dir;
    check(dir.isValid(), "temp dir valid");
    const QString golden = QDir(dir.path()).filePath("golden.upf");
    const QString supp = QDir(dir.path()).filePath("supp.upf");
    {
        QFile f(golden);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "open golden");
        f.write("create_power_domain PD_TOP\n");
    }
    QString combined, err;
    check(!app::appendSupplementalUpf(golden, golden, {"# bad"}, &combined, &err), "refuses identical golden/supp path");
    check(app::appendSupplementalUpf(golden, supp, {"set_isolation iso_1 -domain PD_TOP -clamp_value 0"}, &combined, &err), "appendSupplementalUpf succeeds");
    {
        QFile f(golden);
        check(f.open(QIODevice::ReadOnly | QIODevice::Text), "re-read golden");
        check(QString::fromUtf8(f.readAll()) == "create_power_domain PD_TOP\n", "golden UPF untouched");
    }
    check(combined.contains("create_power_domain PD_TOP") && combined.contains("set_isolation iso_1"), "combined view merges golden + supplemental");

    if (fails == 0) std::puts("PASS: test_upf_violations");
    return fails ? 1 : 0;
}
