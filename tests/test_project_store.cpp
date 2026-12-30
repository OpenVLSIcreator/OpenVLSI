// test_project_store: unified on-disk project index (oadb::ProjectStore), targeted change callbacks,
// fail-closed manifest validation, and Navigator/LibraryManager reference-library collapse behavior.
#include "app/library_manager.h"
#include "app/navigator.h"
#include "app/session.h"
#include "oadb/oadb.h"
#include "oadb/project_store.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTabBar>
#include <QTabWidget>
#include <QTreeWidget>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

namespace fs = std::filesystem;

int g_fail = 0;

void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

void writeFile(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << content;
    out.close();
}

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool throwsInvalidArg(const std::function<void()>& fn) {
    try {
        fn();
        return false;
    } catch (const std::invalid_argument&) {
        return true;
    }
}

QTreeWidgetItem* findRoot(QTreeWidget* tree, const QString& label) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        if (tree->topLevelItem(i)->text(0) == label) return tree->topLevelItem(i);
    }
    return nullptr;
}

QTreeWidgetItem* findChildPrefix(QTreeWidgetItem* parent, const QString& prefix) {
    if (!parent) return nullptr;
    for (int i = 0; i < parent->childCount(); ++i) {
        if (parent->child(i)->text(0).startsWith(prefix)) return parent->child(i);
    }
    return nullptr;
}

}  // namespace

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    const fs::path dir = fs::temp_directory_path() / ("ov_project_store_" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);

    const fs::path wsPath = dir / "openvlsi.libs";
    const QString wsFile = QString::fromStdString(wsPath.string());

    // Build realistic workspace on disk
    {
        auto analog = oadb::Library::create((dir / "analogLib.oalib").string(), "analogLib");
        for (int i = 0; i < 30; ++i) {
            const std::string c = "prim_" + std::to_string(i);
            analog->createCell(c);
            analog->createView(c, "symbol", "symbol");
        }
        auto customRef = oadb::Library::create((dir / "customRef.oalib").string(), "customRef");
        customRef->setLibraryProp("role", "\"reference\"");
        customRef->createCell("ref_buf");
        customRef->createView("ref_buf", "symbol", "symbol");

        auto user = oadb::Library::create((dir / "userLib.oalib").string(), "userLib");
        user->setLibraryProp("tech", "\"generic\"");
        user->createCell("inv");
        user->setCellProp("inv", "prefix", "\"X\"");
        user->createView("inv", "schematic", "schematic");
        user->setProp("inv", "schematic", "note", "\"inverter\"");
        user->createView("inv", "symbol", "symbol");

        // Include a broken library definition to verify graceful error reporting
        writeFile(wsPath,
                  "DEFINE analogLib analogLib.oalib\n"
                  "DEFINE customRef customRef.oalib\n"
                  "DEFINE userLib userLib.oalib\n"
                  "DEFINE brokenLib missing_dir/brokenLib.oalib\n");

        // implementation/ runs: valid, corrupt JSON, missing run.json
        writeFile(dir / "implementation/gcd/run.1/run.json",
                  R"({"state":"done","design":"gcd","platform":"generic","started":1700000000,"finished":1700000120,"summary":"closed timing"})");
        writeFile(dir / "implementation/gcd/run.2/run.json", "{not valid json");
        fs::create_directories(dir / "implementation/gcd/run.3");

        // simulation/ history
        writeFile(dir / "simulation/userLib/inv/maestro/Interactive.1/history.json",
                  R"({"name":"Interactive.1","status":"done","points":[{"status":"done"},{"status":"done"}]})");

        // testing/ run + testbench source + ignored run.1 generated verilog
        writeFile(dir / "testing/gcd/run.1/run.json", R"({"state":"done","name":"gcd","passed":true,"started":1700000200})");
        writeFile(dir / "testing/gcd/run.1/generated_dump.v", "module dump; endmodule\n");
        writeFile(dir / "testing/gcd/tb_gcd.v", "module tb_gcd; endmodule\n");

        // verification/ run
        writeFile(dir / "verification/userLib_inv/drc.1/run.json",
                  R"({"state":"done","kind":"drc","violations":2,"started":1700000300})");

        // rtl/ record + files (including one missing file reference) + corrupt record
        const fs::path counterV = dir / "rtl/counter/counter.v";
        const fs::path defsVh = dir / "rtl/counter/defs.vh";
        const fs::path tbCounterV = dir / "rtl/counter/tb_counter.v";
        const fs::path missingV = dir / "rtl/counter/does_not_exist.v";
        writeFile(counterV, "module counter; endmodule\n");
        writeFile(defsVh, "`define WIDTH 8\n");
        writeFile(tbCounterV, "module tb_counter; endmodule\n");
        writeFile(dir / "rtl/counter.json",
                  QJsonDocument(QJsonObject{
                      {"design", "counter"},
                      {"top", "counter"},
                      {"platform", "generic"},
                      {"verilog", QJsonArray{QString::fromStdString(counterV.string()),
                                             QString::fromStdString(defsVh.string()),
                                             QString::fromStdString(missingV.string())}},
                      {"testbenches", QJsonArray{QString::fromStdString(tbCounterV.string())}},
                  }).toJson().toStdString());
        writeFile(dir / "rtl/broken_rtl.json", "{corrupt");
    }

    // 1. ProjectStore scan + all 4 roots
    oadb::ProjectStore store(wsFile);
    std::vector<oadb::ChangeKind> events;
    const int lid = store.addChangeListener([&](oadb::ChangeKind k) { events.push_back(k); });

    store.refresh();
    check(events.size() == 1 && events[0] == oadb::ChangeKind::All, "refresh() fires ChangeKind::All");
    check(store.libraries().size() == 4, "libraries root has 4 entries (including brokenLib)");
    check(store.isReferenceLibrary("analogLib") && store.isReferenceLibrary("customRef") && !store.isReferenceLibrary("userLib"),
          "reference library detection handles analogLib and role=reference");

    bool brokenHasErr = false, userHasViewProp = false;
    for (const auto& lib : store.libraries()) {
        if (lib.name == "brokenLib") brokenHasErr = !lib.error.empty();
        if (lib.name == "userLib" && lib.cells.size() == 1 && lib.cells[0].name == "inv") {
            for (const auto& v : lib.cells[0].views) {
                if (v.name == "schematic" && v.props.count("note") && v.props.at("note") == "\"inverter\"") userHasViewProp = true;
            }
        }
    }
    check(brokenHasErr, "unreadable library reports explicit error field");
    check(userHasViewProp, "library/cell/view properties are indexed");

    // Check designs root across all 4 categories + corrupt/missing run handling
    bool sawImplDone = false, sawImplCorrupt = false, sawImplMissing = false;
    bool sawSim = false, sawTest = false, sawVerify = false;
    for (const auto& grp : store.designs()) {
        for (const auto& r : grp.runs) {
            if (r.path == "implementation/gcd/run.1" && r.state == "done" && !r.timestamp.empty() && r.summary.find("closed timing") != std::string::npos)
                sawImplDone = true;
            if (r.path == "implementation/gcd/run.2" && r.state == "error" && !r.error.empty()) sawImplCorrupt = true;
            if (r.path == "implementation/gcd/run.3" && r.state == "error" && !r.error.empty()) sawImplMissing = true;
            if (r.path == "simulation/userLib/inv/maestro/Interactive.1" && r.state == "done" && r.summary == "2 of 2 points") sawSim = true;
            if (r.path == "testing/gcd/run.1" && r.state == "done" && r.summary == "passed") sawTest = true;
            if (r.path == "verification/userLib_inv/drc.1" && r.state == "done" && r.summary == "2 violations") sawVerify = true;
        }
    }
    check(sawImplDone && sawImplCorrupt && sawImplMissing, "implementation runs parse valid metadata and flag corrupt/missing metadata as error");
    check(sawSim && sawTest && sawVerify, "simulation, testing, and verification runs are all indexed");

    // Check hdl_libraries root
    bool sawCounter = false, sawMissingHdl = false, sawHeaderRole = false, sawTbRole = false, sawBrokenRtl = false, sawTestTb = false, skippedRunGen = true;
    for (const auto& grp : store.hdlLibraries()) {
        if (grp.sourceRoot == "rtl" && grp.name == "counter" && grp.top == "counter") {
            sawCounter = true;
            for (const auto& f : grp.files) {
                if (f.path.find("does_not_exist.v") != std::string::npos && !f.error.empty()) sawMissingHdl = true;
                if (f.path.find("defs.vh") != std::string::npos && f.role == "header") sawHeaderRole = true;
                if (f.path.find("tb_counter.v") != std::string::npos && f.role == "testbench") sawTbRole = true;
            }
        }
        if (grp.sourceRoot == "rtl" && grp.name == "broken_rtl" && !grp.error.empty()) sawBrokenRtl = true;
        if (grp.sourceRoot == "testing" && grp.name == "gcd") {
            for (const auto& f : grp.files) {
                if (f.path.find("tb_gcd.v") != std::string::npos && f.role == "testbench") sawTestTb = true;
                if (f.path.find("generated_dump.v") != std::string::npos) skippedRunGen = false;
            }
        }
    }
    check(sawCounter && sawHeaderRole && sawTbRole && sawMissingHdl, "rtl/ HDL group classifies source/header/testbench and flags missing file");
    check(sawBrokenRtl, "corrupt rtl/<name>.json reports explicit error");
    check(sawTestTb && skippedRunGen, "testing/ testbench is indexed while run.N generated .v is skipped");

    // Check object_types root
    std::vector<std::string> kinds;
    for (const auto& ot : store.objectTypes()) kinds.push_back(ot.kind);
    auto hasKind = [&](const std::string& k) { return std::find(kinds.begin(), kinds.end(), k) != kinds.end(); };
    check(hasKind("schematic") && hasKind("symbol") && hasKind("layout") && hasKind("extracted") && hasKind("config") &&
              hasKind("spice") && hasKind("verilog") && hasKind("ade") && hasKind("run") && hasKind("waveform"),
          "object_types catalog includes all core OpenVLSI view/object kinds");

    // 2. toJson() filtering & fail-closed invalid root
    const QJsonObject fullJson = store.toJson();
    check(fullJson.value("schema_version").toInt() == 1 && fullJson.contains("libraries") && fullJson.contains("designs") &&
              fullJson.contains("hdl_libraries") && fullJson.contains("object_types"),
          "toJson() exposes schema_version 1 and all 4 roots");
    const QJsonObject onlyDesigns = store.toJson("designs");
    check(onlyDesigns.contains("designs") && !onlyDesigns.contains("libraries") && !onlyDesigns.contains("hdl_libraries"),
          "toJson('designs') returns only the requested root");
    check(throwsInvalidArg([&] { (void)store.toJson("nonexistent"); }), "toJson() refuses unknown rootFilter");

    // 3. query() wildcard, substring, kind filters & fail-closed invalid kind
    check(store.query("inv", "cell").size() == 1, "query('inv', 'cell') finds userLib/inv");
    check(store.query("userLib/*", "view").size() == 2, "query('userLib/*', 'view') finds both views");
    check(store.query("*.vh", "hdl_file").size() == 1, "query('*.vh', 'hdl_file') matches header");
    check(store.query("*gcd*", "run").size() == 4, "query('*gcd*', 'run') finds all 4 gcd runs (3 impl + 1 test)");
    check(store.query("waveform", "object_type").size() == 1, "query('waveform', 'object_type') matches catalog");
    check(throwsInvalidArg([&] { (void)store.query("*", "bogus_kind"); }), "query() refuses unknown kindFilter");

    // 4. Deterministic manifest save/reload/resave round-trip
    QString err;
    check(store.saveManifest(&err), "saveManifest() writes project.index.json atomically");
    const std::string saved1 = readFile(dir / "project.index.json");
    check(store.saveManifest(&err) && readFile(dir / "project.index.json") == saved1, "saveManifest() output is byte-for-byte deterministic");

    oadb::ProjectStore loaded(wsFile);
    check(loaded.loadManifest(&err), "loadManifest() reloads saved manifest cleanly");
    check(loaded.toJson() == fullJson, "save/reload round-trip preserves exact JSON across all 4 roots");
    check(loaded.saveManifest(&err) && readFile(dir / "project.index.json") == saved1, "resaving reloaded store stays byte-for-byte identical");

    // 5. Fail-closed manifest validation (does not mutate state on error)
    const QJsonObject snapshot = loaded.toJson();
    writeFile(dir / "project.index.json", "{broken");
    check(!loaded.loadManifest(&err) && !err.isEmpty() && loaded.toJson() == snapshot, "loadManifest() refuses corrupt JSON and keeps state");
    writeFile(dir / "project.index.json",
              R"({"schema_version":2,"workspace_file":"openvlsi.libs","libraries":[],"designs":[],"hdl_libraries":[],"object_types":[]})");
    check(!loaded.loadManifest(&err) && err.contains("schema_version") && loaded.toJson() == snapshot, "loadManifest() refuses wrong schema_version");
    writeFile(dir / "project.index.json",
              R"({"schema_version":1,"workspace_file":"openvlsi.libs","libraries":[],"hdl_libraries":[],"object_types":[]})");
    check(!loaded.loadManifest(&err) && err.contains("designs") && loaded.toJson() == snapshot, "loadManifest() refuses missing root array");
    writeFile(dir / "project.index.json",
              R"({"schema_version":1,"workspace_file":"openvlsi.libs","extra":true,"libraries":[],"designs":[],"hdl_libraries":[],"object_types":[]})");
    check(!loaded.loadManifest(&err) && err.contains("Unexpected") && loaded.toJson() == snapshot, "loadManifest() refuses unexpected top-level key");
    // Restore valid manifest
    check(store.saveManifest(&err), "restored valid manifest");

    // 6. Targeted ChangeKind callbacks
    events.clear();
    store.refreshLibraries();
    store.refreshDesigns();
    store.refreshHdl();
    store.refreshObjectTypes();
    store.registerObjectType({"spice_model", "hdl", "SPICE model", {".lib"}, {"simulate"}});
    check(events == std::vector<oadb::ChangeKind>{oadb::ChangeKind::Libraries, oadb::ChangeKind::Designs, oadb::ChangeKind::Hdl,
                                                  oadb::ChangeKind::ObjectTypes, oadb::ChangeKind::ObjectTypes},
          "targeted refresh methods and registerObjectType fire exact ChangeKind");
    store.removeChangeListener(lid);
    events.clear();
    store.refreshDesigns();
    check(events.empty(), "removeChangeListener() stops notifications");

    // 7. Navigator visual defect #1 fix (legacy mode + store mode) & targeted refresh
    {
        app::Session session(wsFile);
        app::Navigator::Actions actions{[](const QString&, const QString&, const QString&, const QString&) {},
                                        [](const QString&, const QJsonObject&) {},
                                        [](const QString&, const QJsonObject&) {}};

        // Legacy mode (no ProjectStore attached)
        app::Navigator legacyNav(session, app::Navigator::Mode::Design, actions);
        QTreeWidgetItem* legacyAnalog = findRoot(legacyNav.tree(), "analogLib");
        QTreeWidgetItem* legacyUser = findRoot(legacyNav.tree(), "userLib");
        check(legacyAnalog != nullptr && !legacyAnalog->isExpanded() && legacyAnalog->childCount() == 30,
              "legacy Navigator keeps analogLib (30 items) collapsed by default");
        check(legacyUser != nullptr && legacyUser->isExpanded(), "legacy Navigator expands user library by default");

        // Store mode (ProjectStore attached)
        app::Navigator storeNav(session, app::Navigator::Mode::Design, actions);
        storeNav.setProjectStore(&store);
        QTreeWidgetItem* libsRoot = findRoot(storeNav.tree(), "Libraries");
        QTreeWidgetItem* designsRoot = findRoot(storeNav.tree(), "Designs");
        QTreeWidgetItem* hdlRoot = findRoot(storeNav.tree(), "HDL Libraries");
        QTreeWidgetItem* typesRoot = findRoot(storeNav.tree(), "Object Types");
        check(libsRoot && designsRoot && hdlRoot && typesRoot, "store Navigator exposes all 4 roots");
        QTreeWidgetItem* storeAnalog = findChildPrefix(libsRoot, "analogLib");
        QTreeWidgetItem* storeCustomRef = findChildPrefix(libsRoot, "customRef");
        QTreeWidgetItem* storeUser = findChildPrefix(libsRoot, "userLib");
        check(libsRoot->isExpanded() && storeAnalog && !storeAnalog->isExpanded() && storeCustomRef && !storeCustomRef->isExpanded() &&
                  storeUser && storeUser->isExpanded() && !typesRoot->isExpanded(),
              "store Navigator keeps analogLib/customRef/Object Types collapsed and expands Libraries/userLib");

        // Targeted refresh: adding a new design run must NOT rebuild Libraries items
        writeFile(dir / "implementation/gcd/run.4/run.json", R"({"state":"running","design":"gcd","platform":"generic"})");
        store.refreshDesigns();
        check(findChildPrefix(libsRoot, "analogLib") == storeAnalog, "Navigator targeted Designs refresh preserves Libraries item pointers");
        QTreeWidgetItem* implGcd = findChildPrefix(designsRoot, "implementation/gcd");
        check(implGcd && findChildPrefix(implGcd, "run.4") != nullptr, "Navigator targeted Designs refresh shows new run.4");

        // Select + selection() compatibility
        check(storeNav.select("userLib", "inv", "schematic"), "store Navigator select() finds library/cell/view");
        const QJsonObject sel = storeNav.selection();
        check(sel.value("library").toString() == "userLib" && sel.value("cell").toString() == "inv" && sel.value("view").toString() == "schematic",
              "store Navigator selection() returns {library, cell, view}");

        // 8. LibraryManager compatibility + ProjectStore + analogLib collapsed
        app::LibraryManager lm(session);
        auto* lmTabs = lm.findChild<QTabWidget*>();
        check(lmTabs && !lmTabs->tabBar()->isVisibleTo(&lm), "LibraryManager hides Project Tree tab bar when no store is attached");
        check(lm.libraries().contains("analogLib") && lm.libraries().contains("userLib"), "LibraryManager lists libraries normally");

        lm.setProjectStore(&store);
        QTreeWidgetItem* lmLibsRoot = findRoot(lm.projectTree(), "Libraries");
        QTreeWidgetItem* lmDesignsRoot = findRoot(lm.projectTree(), "Designs");
        QTreeWidgetItem* lmAnalog = findChildPrefix(lmLibsRoot, "analogLib");
        check(lmLibsRoot && lmDesignsRoot && findRoot(lm.projectTree(), "HDL Libraries") && findRoot(lm.projectTree(), "Object Types"),
              "LibraryManager exposes all 4 roots when ProjectStore is attached");
        check(!lm.isLibraryExpanded("analogLib") && !lm.isLibraryExpanded("customRef") && lm.isLibraryExpanded("userLib"),
              "LibraryManager keeps analogLib/customRef collapsed and expands userLib by default");
        writeFile(dir / "implementation/gcd/run.5/run.json", R"({"state":"done","design":"gcd","platform":"generic"})");
        store.refreshDesigns();
        check(findChildPrefix(lmLibsRoot, "analogLib") == lmAnalog, "LibraryManager targeted Designs refresh preserves Libraries item pointers");
        QTreeWidgetItem* lmGcd = findChildPrefix(lmDesignsRoot, "implementation/gcd");
        check(lmGcd && findChildPrefix(lmGcd, "run.5") != nullptr, "LibraryManager targeted Designs refresh shows new run.5");

        lm.setProjectStore(nullptr);
        check(lm.projectTree()->topLevelItemCount() == 0, "detaching ProjectStore clears Project Tree cleanly");
    }

    fs::remove_all(dir);
    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
