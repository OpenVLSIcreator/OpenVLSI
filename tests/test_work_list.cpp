// test_work_list: cross-view SelectionBus + WorkList panel + worklist_* commands, offscreen.
#include "app/session.h"
#include "app/theme.h"
#include "app/work_list.h"

#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTreeWidget>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static QPushButton* findButton(QWidget* root, const char* api) {
    for (QPushButton* b : root->findChildren<QPushButton*>())
        if (b->property("api").toString() == api) return b;
    return nullptr;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("worklist_test_" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    const QString ws = QString::fromStdString((dir / "openvlsi.libs").string());
    {
        app::Session session(ws);
        app::SelectionBus bus;
        app::WorkList panel(&bus);
        app::addWorkListCommands(session, &bus, &panel);

        // API property checks (test_api contract)
        check(findButton(&panel, "worklist_add") && findButton(&panel, "worklist_remove") &&
                  findButton(&panel, "worklist_clear") && findButton(&panel, "worklist_select") &&
                  findButton(&panel, "worklist_run"),
              "all work list buttons carry their worklist_* api property");
        bool allRegistered = true;
        for (const char* name : {"worklist_list", "worklist_add", "worklist_remove", "worklist_clear",
                                 "worklist_select", "worklist_export", "worklist_import", "worklist_run"}) {
            if (!session.registry().find(name)) allRegistered = false;
        }
        check(allRegistered, "all worklist_* commands are registered");
        check(session.registry().find("worklist_list")->readOnly, "worklist_list is read-only");

        // Initial empty state
        check(bus.isEmpty() && panel.tree()->topLevelItemCount() == 0 && panel.countLabel()->text() == "0 items",
              "empty work list starts at 0 items");

        // Deduplication and deterministic insertion order
        int changedCount = 0;
        QObject::connect(&bus, &app::SelectionBus::changed, [&] { ++changedCount; });

        const app::WorkItem m1{"lib/amp/schematic", "instance", "M1", "M1 (nmos)", {{"cell", "nmos"}, {"net", "in"}}};
        const app::WorkItem m1Dup{"lib/amp/schematic", "instance", "M1", "M1 renamed", {{"cell", "other"}}};
        const app::WorkItem s1{"lib/amp/layout", "shape", "42", "Metal1 rect", {{"layer", "Metal1"}}};
        const app::WorkItem n1{"lib/amp/schematic", "net", "out", "out", {{"detail", "output node"}}};

        QString err;
        check(bus.add(m1, &err) && err.isEmpty(), "add inserts first item");
        check(!bus.add(m1Dup, &err) && err.isEmpty() && bus.count() == 1 && changedCount == 1,
              "duplicate (viewKey, kind, id) is ignored without emitting changed()");
        check(bus.items().at(0).label == "M1 (nmos)", "original item is kept on duplicate insert");
        check(!bus.add({"", "instance", "X1", {}, {}}, &err) && !err.isEmpty(), "empty viewKey is refused");
        check(!bus.add({"lib/a/s", "  ", "X1", {}, {}}, &err) && !err.isEmpty(), "blank kind is refused");
        check(!bus.add({"lib/a/s", "instance", "", {}, {}}, &err) && !err.isEmpty(), "empty id is refused");

        int added = 0;
        check(!bus.addMany({s1, {"lib/a/s", "", "bad", {}, {}}}, &added, &err) && bus.count() == 1 && added == 0 && !err.isEmpty(),
              "addMany is atomic and refuses batch containing an invalid item");
        check(bus.addMany({s1, m1Dup, n1}, &added, &err) && added == 2 && bus.count() == 3,
              "addMany skips duplicates and appends in order");
        check(bus.items().at(0).sameKey(m1) && bus.items().at(1).sameKey(s1) && bus.items().at(2).sameKey(n1),
              "insertion order is deterministic across views");
        check(panel.countLabel()->text() == "3 items", "count badge updates to 3 items");
        check(panel.tree()->topLevelItem(0)->text(0) == "lib/amp/schematic" &&
                  panel.tree()->topLevelItem(0)->text(1) == "instance" &&
                  panel.tree()->topLevelItem(0)->text(2) == "M1 (nmos)" &&
                  panel.tree()->topLevelItem(0)->text(3).contains("cell=nmos") &&
                  panel.tree()->topLevelItem(2)->text(3) == "output node",
              "columns show View, Kind, Item, and Detail");

        // Persistence across simulated tab switches + Add Selection button from two different views
        QStackedWidget views;
        views.addWidget(new QWidget);  // schematic tab
        views.addWidget(new QWidget);  // layout tab
        int activeView = 0;
        panel.setSelectionProvider([&]() -> QList<app::WorkItem> {
            if (activeView == 0) return {{"lib/top/schematic", "pin", "CLK", "CLK", {{"dir", "input"}}}};
            return {{"lib/top/layout", "shape", "99", "Via1", {{"layer", "Via1"}}}};
        });
        views.setCurrentIndex(0);
        findButton(&panel, "worklist_add")->click();
        activeView = 1;
        views.setCurrentIndex(1);
        findButton(&panel, "worklist_add")->click();
        activeView = 0;
        views.setCurrentIndex(0);
        check(bus.count() == 5 && panel.tree()->topLevelItemCount() == 5,
              "items gathered from two views persist across view switches");

        // Filter box + count badge + visible count
        panel.setFilterText("layout");
        check(panel.visibleCount() == 2 && panel.countLabel()->text() == "2 of 5 items",
              "filter narrows rows and updates count badge to '2 of 5 items'");
        panel.setFilterText("output node");
        check(panel.visibleCount() == 1 && panel.tree()->topLevelItem(2)->isHidden() == false,
              "filter matches Detail column text");
        panel.setFilterText("42");
        check(panel.visibleCount() == 1 && panel.tree()->topLevelItem(1)->isHidden() == false,
              "filter matches raw id even when label differs");
        panel.setFilterText("");
        check(panel.visibleCount() == 5 && panel.countLabel()->text() == "5 items",
              "clearing filter restores all rows");

        // Double-click emits focusRequested
        app::WorkItem focused;
        int focusCount = 0;
        QObject::connect(&bus, &app::SelectionBus::focusRequested, [&](const app::WorkItem& item) {
            focused = item;
            ++focusCount;
        });
        emit panel.tree()->itemDoubleClicked(panel.tree()->topLevelItem(1), 2);
        check(focusCount == 1 && focused == s1, "double-click emits focusRequested with exact WorkItem");

        // Select in View button acts on selected rows only, grouped by viewKey
        QList<std::pair<QString, QList<app::WorkItem>>> reselects;
        QObject::connect(&bus, &app::SelectionBus::reselectRequested, [&](const QString& viewKey, const QList<app::WorkItem>& items) {
            reselects.append({viewKey, items});
        });
        panel.selectKeys({m1.key(), s1.key()});
        findButton(&panel, "worklist_select")->click();
        check(reselects.size() == 2 &&
                  reselects.at(0).first == "lib/amp/schematic" && reselects.at(0).second.size() == 1 && reselects.at(0).second.at(0) == m1 &&
                  reselects.at(1).first == "lib/amp/layout" && reselects.at(1).second.size() == 1 && reselects.at(1).second.at(0) == s1,
              "Select in View emits reselectRequested grouped by viewKey for selected rows");

        // Filter leaving 0 matches must not reselect hidden items
        panel.selectKeys({});
        panel.setFilterText("no_such_item_xyz");
        reselects.clear();
        findButton(&panel, "worklist_select")->click();
        check(reselects.isEmpty(), "Select in View does nothing when filter leaves no visible items");
        panel.setFilterText("");

        // Command callback invocation
        QString seenCmd;
        QList<app::WorkItem> seenItems;
        panel.setCommandRunner([&](const QString& cmd, const QList<app::WorkItem>& items) {
            seenCmd = cmd;
            seenItems = items;
            return QString("Ran %1 on %2").arg(cmd).arg(items.size());
        });
        panel.selectKeys({s1.key(), n1.key()});
        const QString runOut = panel.runCommand("highlight {worklist}");
        check(seenCmd == "highlight {worklist}" && seenItems.size() == 2 && seenItems.at(0) == s1 && seenItems.at(1) == n1 &&
                  runOut == "Ran highlight {worklist} on 2",
              "command callback receives command text and exact selected items");
        check(panel.runCommand("   ") == "Command cannot be empty.", "blank command is refused");

        // Remove button removes only selected rows and keeps rest
        panel.selectKeys({m1.key(), n1.key()});
        findButton(&panel, "worklist_remove")->click();
        check(bus.count() == 3 && !bus.find(m1.viewKey, m1.kind, m1.id) && bus.find(s1.viewKey, s1.kind, s1.id),
              "Remove deletes selected rows and leaves remaining items");

        // JSON round-trip & malformed JSON refusal
        const QJsonObject exported = bus.toJson();
        app::SelectionBus loaded;
        check(loaded.fromJson(exported, &err) && loaded.items() == bus.items(), "SelectionBus JSON round-trips exactly");

        const QJsonObject beforeBad = loaded.toJson();
        const std::vector<QJsonObject> badDocs = {
            QJsonObject{{"version", 2}, {"items", QJsonArray{}}},
            QJsonObject{{"version", 1.5}, {"items", QJsonArray{}}},
            QJsonObject{{"version", 1}},
            QJsonObject{{"version", 1}, {"items", "not-an-array"}},
            QJsonObject{{"version", 1}, {"items", QJsonArray{}}, {"extra", true}},
            QJsonObject{{"version", 1}, {"items", QJsonArray{123}}},
            QJsonObject{{"version", 1}, {"items", QJsonArray{QJsonObject{{"viewKey", "a"}, {"kind", "b"}}}}},
            QJsonObject{{"version", 1}, {"items", QJsonArray{QJsonObject{{"viewKey", " "}, {"kind", "b"}, {"id", "c"}}}}},
            QJsonObject{{"version", 1}, {"items", QJsonArray{QJsonObject{{"viewKey", "a"}, {"kind", "b"}, {"id", "c"}, {"label", 42}}}}},
            QJsonObject{{"version", 1}, {"items", QJsonArray{QJsonObject{{"viewKey", "a"}, {"kind", "b"}, {"id", "c"}, {"meta", "bad"}}}}},
            QJsonObject{{"version", 1}, {"items", QJsonArray{QJsonObject{{"viewKey", "a"}, {"kind", "b"}, {"id", "c"}, {"bogus", 1}}}}},
        };
        bool allRefused = true;
        for (const QJsonObject& bad : badDocs) {
            err.clear();
            if (loaded.fromJson(bad, &err) || err.isEmpty() || loaded.toJson() != beforeBad) {
                allRefused = false;
                std::printf("    failed to refuse: %s\n", QJsonDocument(bad).toJson(QJsonDocument::Compact).constData());
            }
        }
        check(allRefused, "malformed JSON inputs are refused with error text and leave bus unchanged");

        // Clear button
        findButton(&panel, "worklist_clear")->click();
        check(bus.isEmpty() && panel.countLabel()->text() == "0 items", "Clear empties the work list");

        // Commands: worklist_add, worklist_list, worklist_select, worklist_run, worklist_remove, worklist_export, worklist_import, worklist_clear
        int dbChanges = 0;
        QObject::connect(&session, &app::Session::changed, [&] { ++dbChanges; });

        cmd::Result r = session.call("worklist_add", {{"viewKey", "l/c/sch"}, {"kind", "instance"}, {"id", "M2"}, {"label", "M2"}, {"meta", QJsonObject{{"w", "2u"}}}});
        check(r.ok && r.value.toObject().value("added").toInt() == 1 && bus.count() == 1, "worklist_add single item works");
        r = session.call("worklist_add", {{"items", QJsonArray{QJsonObject{{"viewKey", "l/c/lay"}, {"kind", "shape"}, {"id", "7"}},
                                                             QJsonObject{{"viewKey", "l/c/sch"}, {"kind", "instance"}, {"id", "M2"}}}}});
        check(r.ok && r.value.toObject().value("added").toInt() == 1 && bus.count() == 2, "worklist_add batch deduplicates");
        check(!session.call("worklist_add", {}).ok, "worklist_add refuses empty arguments");
        check(!session.call("worklist_add", {{"viewKey", "a"}, {"kind", "b"}, {"id", "c"}, {"items", QJsonArray{}}}).ok,
              "worklist_add refuses mixing items and single-item fields");
        check(!session.call("worklist_add", {{"viewKey", "a"}, {"kind", ""}, {"id", "c"}}).ok,
              "worklist_add refuses empty kind");

        r = session.call("worklist_list", {});
        check(r.ok && r.value.toObject().value("count").toInt() == 2 && r.value.toObject().value("total").toInt() == 2,
              "worklist_list returns all items");
        r = session.call("worklist_list", {{"viewKey", "l/c/lay"}});
        check(r.ok && r.value.toObject().value("count").toInt() == 1, "worklist_list filters by viewKey");
        r = session.call("worklist_list", {{"filter", "2u"}});
        check(r.ok && r.value.toObject().value("count").toInt() == 1, "worklist_list filters by detail text");

        reselects.clear();
        r = session.call("worklist_select", {{"items", QJsonArray{QJsonObject{{"viewKey", "l/c/lay"}, {"kind", "shape"}, {"id", "7"}}}}});
        check(r.ok && r.value.toObject().value("count").toInt() == 1 && reselects.size() == 1 && reselects.at(0).first == "l/c/lay",
              "worklist_select reselects requested key");
        check(!session.call("worklist_select", {{"items", QJsonArray{QJsonObject{{"viewKey", "l/c/lay"}, {"kind", "shape"}, {"id", "missing"}}}}}).ok,
              "worklist_select refuses unknown key");

        r = session.call("worklist_run", {{"command", "report {worklist}"}, {"items", QJsonArray{QJsonObject{{"viewKey", "l/c/sch"}, {"kind", "instance"}, {"id", "M2"}}}}});
        check(r.ok && r.value.toObject().value("output").toString() == "Ran report {worklist} on 1" && seenItems.size() == 1,
              "worklist_run invokes callback on exact keys");
        check(!session.call("worklist_run", {{"command", "   "}}).ok, "worklist_run refuses blank command");

        const QString jsonFile = QString::fromStdString((dir / "worklist.json").string());
        const cmd::Result expMem = session.call("worklist_export", {});
        check(expMem.ok && expMem.value.toObject().value("items").toArray().size() == 2, "worklist_export returns inline JSON");
        const cmd::Result expFile = session.call("worklist_export", {{"path", jsonFile}});
        check(expFile.ok && expFile.value.toObject().value("count").toInt() == 2 && fs::exists(jsonFile.toStdString()),
              "worklist_export writes JSON file");
        check(!session.call("worklist_export", {{"path", "  "}}).ok, "worklist_export refuses blank path");

        r = session.call("worklist_remove", {{"viewKey", "l/c/sch"}, {"kind", "instance"}, {"id", "M2"}});
        check(r.ok && r.value.toObject().value("removed").toInt() == 1 && bus.count() == 1, "worklist_remove removes single key");
        check(!session.call("worklist_remove", {{"rows", QJsonArray{99}}}).ok && bus.count() == 1,
              "worklist_remove refuses out-of-range row without mutating");
        check(!session.call("worklist_remove", {}).ok, "worklist_remove refuses empty arguments");
        r = session.call("worklist_remove", {{"rows", QJsonArray{0}}});
        check(r.ok && r.value.toObject().value("removed").toInt() == 1 && bus.isEmpty(), "worklist_remove removes by row index");

        // Import from inline JSON, from file, merge, and malformed refusal
        r = session.call("worklist_import", {{"worklist", expMem.value.toObject()}});
        check(r.ok && r.value.toObject().value("count").toInt() == 2 && bus.count() == 2, "worklist_import restores from inline JSON");
        r = session.call("worklist_clear", {});
        check(r.ok && r.value.toObject().value("removed").toInt() == 2 && bus.isEmpty(), "worklist_clear empties bus");
        r = session.call("worklist_import", {{"path", jsonFile}});
        check(r.ok && r.value.toObject().value("count").toInt() == 2 && bus.count() == 2, "worklist_import restores from file");
        r = session.call("worklist_import", {{"worklist", QJsonObject{{"version", 1}, {"items", QJsonArray{QJsonObject{{"viewKey", "x/y/z"}, {"kind", "net"}, {"id", "vdd"}}}}}}, {"merge", true}});
        check(r.ok && r.value.toObject().value("added").toInt() == 1 && bus.count() == 3, "worklist_import merge adds new item while keeping existing");
        check(!session.call("worklist_import", {{"worklist", QJsonObject{{"version", 9}, {"items", QJsonArray{}}}}}).ok && bus.count() == 3,
              "worklist_import refuses wrong version and leaves bus unchanged");
        check(!session.call("worklist_import", {{"worklist", expMem.value.toObject()}, {"path", jsonFile}}).ok,
              "worklist_import refuses providing both worklist and path");
        const fs::path badFile = dir / "bad.json";
        std::ofstream(badFile) << "{not json";
        check(!session.call("worklist_import", {{"path", QString::fromStdString(badFile.string())}}).ok && bus.count() == 3,
              "worklist_import refuses malformed JSON file");
        const fs::path arrayFile = dir / "arr.json";
        std::ofstream(arrayFile) << "[]";
        const cmd::Result arrRes = session.call("worklist_import", {{"path", QString::fromStdString(arrayFile.string())}});
        check(!arrRes.ok && arrRes.error.contains("JSON object") && bus.count() == 3,
              "worklist_import refuses non-object JSON file with plain-word error");
        check(dbChanges == 0, "worklist_* commands do not trigger design-database reloads");

        // Headless addWorkListCommands(session, &bus, nullptr): worklist_run refuses cleanly without a panel
        app::Session headlessSession(ws);
        app::SelectionBus headlessBus;
        app::addWorkListCommands(headlessSession, &headlessBus, nullptr);
        check(headlessSession.call("worklist_add", {{"viewKey", "a/b/c"}, {"kind", "net"}, {"id", "clk"}}).ok,
              "headless worklist_add works without a panel");
        check(!headlessSession.call("worklist_run", {{"command", "echo {worklist}"}}).ok,
              "headless worklist_run refuses when no panel is attached");
        check(headlessSession.call("worklist_select", {}).value.toObject().value("count").toInt() == 1,
              "headless worklist_select targets all bus items when no panel is attached");
    }
    fs::remove_all(dir);
    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
