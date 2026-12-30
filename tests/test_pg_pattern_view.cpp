#include "app/pg_pattern_view.h"

#include <QApplication>
#include <QFile>
#include <QJsonArray>
#include <QTemporaryDir>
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

    app::PowerIntentModel intent;
    intent.domains.append({"PD_CORE", "VDD", "VSS", {"u_core"}, false, "0", false});
    intent.domains.append({"PD_IO", "VDDIO", "VSS", {"u_io"}, true, "0", false});

    app::PgPatternDiagramWidget w;
    w.setData({{"VDD", "TopMetal1", 2.0, 20.0, true}, {"VSS", "TopMetal1", 2.0, 20.0, false}}, intent);
    QString emitted;
    QObject::connect(&w, &app::PgPatternDiagramWidget::domainSelected, [&](const QString& d) { emitted = d; });
    w.selectDomain("PD_IO");
    check(w.selectedDomain() == "PD_IO" && emitted == "PD_IO", "selectDomain updates selection and emits signal");
    check(w.stateJson().value("stripes").toArray().size() == 2, "stateJson reports 2 PG stripes");

    QTemporaryDir dir;
    const QString jp = dir.filePath("pg.json");
    const QString tp = dir.filePath("pdn.tcl");
    {
        QFile f(jp);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create pg json");
        f.write("{\"stripes\":[{\"net\":\"VDD\",\"layer\":\"M5\",\"widthUm\":1.5,\"pitchUm\":10.0}],\"domains\":[{\"name\":\"PD0\",\"supplyNet\":\"VDD\",\"groundNet\":\"VSS\"}]}");
    }
    check(w.loadConfigJson(jp) && w.stateJson().value("stripes").toArray().size() == 1, "loadConfigJson loads config");
    check(w.exportOpenRoadPdngenTcl(tp), "exportOpenRoadPdngenTcl writes Tcl");
    QFile tf(tp);
    check(tf.open(QIODevice::ReadOnly | QIODevice::Text) && QString::fromUtf8(tf.readAll()).contains("add_pdn_stripe"), "PDN Tcl contains add_pdn_stripe");
    check(!w.loadConfigJson(dir.filePath("missing.json")), "fails closed on missing JSON");

    if (fails == 0) std::puts("PASS: test_pg_pattern_view");
    return fails ? 1 : 0;
}
