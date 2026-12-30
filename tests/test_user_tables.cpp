#include "app/user_tables.h"
#include <QApplication>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    app::UserTablesWidget w;
    QString err;
    app::UserTableDef d{"cells", {"Name", "Area"}, {{"u1", "10.5"}, {"u2", "20.0"}}, "", -1, false};
    check(w.addOrReplace(d, &err) && w.tableNames().size() == 1, "table added");
    check(w.activeCsv().contains("u1,10.5"), "CSV exported");
    app::UserTablesWidget rt;
    check(rt.fromJson(w.toJson(), &err) && rt.tableNames().contains("cells"), "JSON round-trip");
    check(w.removeTable("cells") && w.tableNames().isEmpty(), "removed table");
    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
