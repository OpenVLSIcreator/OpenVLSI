#include "app/query_panel.h"
#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    QList<QMap<QString, QString>> objs = {
        {{"name", "u_clk_buf"}, {"area", "4.0"}, {"vt", "lvt"}},
        {{"name", "u_alu_add"}, {"area", "25.0"}, {"vt", "svt"}},
    };
    app::QueryPanelWidget w;
    w.setObjects(objs);
    check(w.runQuery("name", "glob", "*clk*") == 1, "glob query matches clk_buf");
    check(w.runQuery("area", "gt", "10") == 1, "numeric gt query matches alu_add");
    w.setAttributeGroup({"timing", {"area", "vt"}});
    check(w.stateJson().value("groups").toInt() == 1, "attribute group saved");

    QTemporaryDir dir;
    const QString jp = dir.filePath("objs.json");
    const QString csv = dir.filePath("hits.csv");
    {
        QFile f(jp);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create objs json");
        f.write("[{\"name\":\"u0\",\"vt\":\"lvt\"},{\"name\":\"u1\",\"vt\":\"hvt\"}]");
    }
    check(w.loadObjectsJson(jp) && w.runQuery("vt", "eq", "lvt") == 1, "loadObjectsJson loads records");
    check(w.exportMatchesCsv(csv), "exportMatchesCsv writes file");
    check(!w.loadObjectsJson(dir.filePath("missing.json")), "fails closed on missing JSON");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
