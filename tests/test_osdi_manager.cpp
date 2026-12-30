#include "sim/osdi_manager.h"

#include <QTemporaryDir>
#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    sim::OsdiModuleRegistry reg;
    QString err;
    check(reg.upsert({"psp103", "models/psp103.va", "cache/psp103.osdi", "arm64-darwin", "abc", true, {"d","g","s","b"}, {"vth0","kp"}}, &err), "upsert psp103");
    check(reg.enabledOsdiPaths().size() == 1, "1 enabled osdi");
    check(reg.setEnabled("psp103", false) && reg.enabledOsdiPaths().isEmpty(), "disable removes from active paths");

    QTemporaryDir dir;
    const QString path = dir.filePath("osdi_manifest.json");
    check(reg.saveManifest(path, &err), "saveManifest");
    sim::OsdiModuleRegistry loaded;
    check(loaded.loadManifest(path, &err) && loaded.find("psp103") != nullptr, "loadManifest round-trip");

    const auto diags = sim::parseOpenVafDiagnostics("models/bsim.va:42:7: error: undefined symbol foo\nmodels/bsim.va:10:2: warning: unused param");
    check(diags.size() == 2 && diags[0].line == 42 && diags[0].column == 7 && diags[0].severity == "error", "OpenVAF diag parsed");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
