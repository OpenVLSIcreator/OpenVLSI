#include "app/corner_perf.h"
#include "app/theme.h"

#include <QApplication>
#include <QFile>
#include <QJsonArray>
#include <QTemporaryDir>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    const QList<app::CornerDef> corners = {
        {"tt", "tt", 1.2, 27.0, true},
        {"ss", "ss", 1.08, 125.0, true},
        {"ff_off", "ff", 1.32, -40.0, false},
    };
    const QList<app::PerfSpec> specs = {{"gain_db", 40.0, 35.0, std::nullopt}};
    const QMap<QString, QMap<QString, double>> vals = {
        {"tt", {{"gain_db", 41.0}}},
        {"ss", {{"gain_db", 32.0}}},
        {"ff_off", {{"gain_db", 45.0}}},
    };
    app::CornerPerfWidget w;
    w.setData(corners, specs, vals);
    check(w.failCount() == 1, "ss fails gain_db < 35");
    check(w.stateJson().value("rows").toArray().size() == 2, "disabled ff_off skipped");

    QTemporaryDir dir;
    const QString csvPath = dir.filePath("corners.csv");
    const QString jsonPath = dir.filePath("corners.json");
    check(w.exportCsv(csvPath), "exportCsv writes CSV");
    {
        QFile cf(csvPath);
        check(cf.open(QIODevice::ReadOnly | QIODevice::Text), "open exported CSV");
        const QString csv = QString::fromUtf8(cf.readAll());
        check(csv.contains("ss,gain_db,32,FAIL"), "CSV includes ss failure row");
    }
    check(w.saveJson(jsonPath), "saveJson writes JSON");
    app::CornerPerfWidget w2;
    check(w2.loadJson(jsonPath), "loadJson reads JSON back");
    check(w2.failCount() == 1 && w2.stateJson().value("rows").toArray().size() == 2, "reloaded CornerPerf matches");
    check(!w2.loadJson(dir.filePath("missing.json")), "loadJson fails closed on missing file");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
