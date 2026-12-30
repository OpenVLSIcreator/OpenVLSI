#include "app/power_diagram.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };

    app::PowerIntentModel m;
    m.domains.append({"PD_TOP", "VDD", "VSS", {"u0"}, false, "0", false});
    m.domains.append({"PD_SW", "VDD_SW", "VSS", {"u1"}, true, "0", true});
    app::PowerDiagramWidget w;
    w.setModel(m);
    w.resize(720, 380);

    QTemporaryDir dir;
    const QString svg = QDir(dir.path()).filePath("power.svg");
    QString err;
    check(w.exportSvg(svg, &err), "exportSvg succeeds");
    QFile f(svg);
    check(f.open(QIODevice::ReadOnly), "svg readable");
    const QByteArray bytes = f.readAll();
    check(bytes.contains("<svg") && bytes.contains("PD_TOP") && bytes.contains("PD_SW"), "svg contains domain labels");

    const QString upf = QDir(dir.path()).filePath("p.upf");
    {
        QFile uf(upf);
        check(uf.open(QIODevice::WriteOnly | QIODevice::Text), "create upf");
        uf.write("create_power_domain PD_U1\nset_domain_supply_net PD_U1 -primary_power_net VDD1 -primary_ground_net VSS\nset_isolation iso1 -domain PD_U1\n");
    }
    check(w.loadUpfFile(upf) && w.stateJson().value("domains").toInt() == 1, "loadUpfFile updates diagram");
    check(!w.loadUpfFile(QDir(dir.path()).filePath("missing.upf")), "fails closed on missing UPF");

    if (fails == 0) std::puts("PASS: test_power_diagram");
    return fails ? 1 : 0;
}
