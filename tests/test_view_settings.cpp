// test_view_settings: offscreen tests for ViewSettingRow validation, ViewSettingsStore preset
// save/load/list/delete and fail-closed refusals (path traversal, corrupt JSON, bad schema/brightness/canvas),
// ViewSettingsPanel multi-canvas targets, filter/sort, bulk actions, button API tags, theme swatches,
// and all six view_settings_* commands.
#include "app/session.h"
#include "app/theme.h"
#include "app/view_settings.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QTableWidget>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

namespace {

class MockTarget : public app::ViewSettingsTarget {
public:
    MockTarget(QString id, std::vector<app::ViewSettingRow> initial)
        : id_(std::move(id)), rows_(std::move(initial)) {}

    QString canvasId() const override { return id_; }
    std::vector<app::ViewSettingRow> readRows() const override { return rows_; }

    bool applyRow(const app::ViewSettingRow& row, QString* error = nullptr) override {
        if (rejectAll) {
            if (error) *error = "mock target rejected update";
            return false;
        }
        if (row.canvas != id_) {
            if (error) *error = "canvas mismatch";
            return false;
        }
        for (app::ViewSettingRow& existing : rows_) {
            if (existing.kind == row.kind && existing.id == row.id) {
                existing = row;
                ++singleApplies;
                return true;
            }
        }
        if (error) *error = "row not found in mock target";
        return false;
    }

    bool applyAll(const std::vector<app::ViewSettingRow>& rows, QString* error = nullptr) override {
        if (rejectAll) {
            if (error) *error = "mock target rejected batch update";
            return false;
        }
        if (!app::ViewSettingsStore::validateCanvasRows(id_, rows, error)) return false;
        rows_ = rows;
        ++batchApplies;
        return true;
    }

    bool rejectAll = false;
    int singleApplies = 0;
    int batchApplies = 0;

private:
    QString id_;
    std::vector<app::ViewSettingRow> rows_;
};

app::ViewSettingRow makeRow(const QString& canvas, const QString& kind, const QString& id,
                            const QString& label, bool vis, bool sel, const QString& color,
                            int brightness, int level) {
    return app::ViewSettingRow{canvas, kind, id, label, vis, sel, QColor(color), brightness, level};
}

void writeRawFile(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

}  // namespace

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("view_settings_test_" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    const QString wsDir = QString::fromStdString(dir.string());
    const QString wsFile = QString::fromStdString((dir / "openvlsi.libs").string());
    writeRawFile(dir / "openvlsi.libs", "");

    // 1. Row validation & JSON round-trip
    std::printf("ViewSettingRow validation and JSON round-trip\n");
    {
        const auto valid = makeRow("layout", "layer", "8/0", "Metal1  8/0", true, false, "#3c8ce7", 80, 2);
        QString err;
        check(valid.validate(&err), "valid row passes validation");
        const QJsonObject j = valid.toJson();
        app::ViewSettingRow parsed;
        check(app::ViewSettingRow::fromJson(j, &parsed, &err) && parsed == valid, "JSON round-trip preserves every field");

        // Alpha colour round-trip
        auto alphaRow = valid;
        alphaRow.color = QColor(0x11, 0x22, 0x33, 0x80);
        app::ViewSettingRow alphaParsed;
        check(app::ViewSettingRow::fromJson(alphaRow.toJson(), &alphaParsed, &err) && alphaParsed == alphaRow,
              "ARGB color round-trips cleanly");

        // Bad canvas
        auto badCanvas = valid;
        badCanvas.canvas = "spreadsheet";
        check(!badCanvas.validate(&err) && err.contains("unknown canvas"), "unknown canvas refused");

        // Bad brightness bounds
        auto lowB = valid;
        lowB.brightness = -1;
        check(!lowB.validate(&err) && err.contains("brightness"), "brightness -1 refused");
        auto highB = valid;
        highB.brightness = 101;
        check(!highB.validate(&err) && err.contains("brightness"), "brightness 101 refused");

        // Fractional brightness in JSON
        QJsonObject fracB = j;
        fracB.insert("brightness", 50.5);
        check(!app::ViewSettingRow::fromJson(fracB, &parsed, &err), "fractional brightness JSON refused");

        // Negative hierarchy level
        auto badLvl = valid;
        badLvl.hierarchyLevel = -1;
        check(!badLvl.validate(&err) && err.contains("hierarchy_level"), "negative hierarchy level refused");

        // Bad color
        QJsonObject badColor = j;
        badColor.insert("color", "not_a_color");
        check(!app::ViewSettingRow::fromJson(badColor, &parsed, &err), "invalid color string refused");

        // Unknown key
        QJsonObject extraKey = j;
        extraKey.insert("rogue", 1);
        check(!app::ViewSettingRow::fromJson(extraKey, &parsed, &err) && err.contains("unknown key"),
              "unknown JSON key refused");

        // Brightness swatch scaling
        const QColor scaled = app::applyViewSettingBrightness(QColor(200, 100, 50, 255), 50);
        check(scaled.red() == 100 && scaled.green() == 50 && scaled.blue() == 25 && scaled.alpha() == 255,
              "applyViewSettingBrightness scales RGB channels preserving alpha");
    }

    // 2. ViewSettingsStore presets, traversal refusal, corrupt JSON refusal
    std::printf("ViewSettingsStore presets and fail-closed checks\n");
    app::ViewSettingsStore store = app::ViewSettingsStore::fromWorkspaceFile(wsFile);
    {
        QString err;
        check(store.listPresets(&err).isEmpty() && err.isEmpty(), "empty workspace yields zero presets without error");

        app::ViewSettingsStore::RowMap map;
        map["layout"] = {
            makeRow("layout", "layer", "8/0", "Metal1  8/0", true, true, "#3c8ce7", 100, 4),
            makeRow("layout", "layer", "10/0", "Metal2  10/0", false, false, "#e76f51", 40, 1),
        };
        map["waveform"] = {
            makeRow("waveform", "trace", "VT(out)", "VT(out)", true, true, "#2a9d8f", 90, 0),
        };

        check(store.savePreset("metal_focus", map, &err), "saves valid multi-canvas preset");
        check(QFile::exists(wsDir + "/view_settings/metal_focus.json"), "writes beside workspace under view_settings/");
        check(store.savePreset("clean-base.1", map, &err), "saves second valid preset");
        check(store.listPresets(&err) == (QStringList{"clean-base.1", "metal_focus"}), "lists presets sorted");

        app::ViewSettingsStore::RowMap loaded;
        check(store.loadPreset("metal_focus", &loaded, &err) && loaded == map, "loaded preset matches saved rows exactly");

        // Path traversal & invalid names refused
        for (const QString& badName : {"../escape", "a/b", "a\\b", "..", ".", ".hidden", "foo..bar", "", "bad name", "-lead"}) {
            check(!store.savePreset(badName, map, &err), ("save refuses bad name '" + badName + "'").toStdString());
            check(!store.loadPreset(badName, &loaded, &err), ("load refuses bad name '" + badName + "'").toStdString());
            check(!store.deletePreset(badName, &err), ("delete refuses bad name '" + badName + "'").toStdString());
        }

        // Duplicate (kind, id) refused
        auto dupMap = map;
        dupMap["layout"].push_back(dupMap["layout"][0]);
        check(!store.savePreset("dup_test", dupMap, &err) && err.contains("duplicate"), "duplicate row rejected");

        // Empty canvases refused
        check(!store.savePreset("empty_test", {}, &err), "empty canvases map rejected");

        // Corrupt JSON refused without overwriting out map
        writeRawFile(dir / "view_settings" / "corrupt.json", "{ not valid json ");
        app::ViewSettingsStore::RowMap sentinel = map;
        check(!store.loadPreset("corrupt", &sentinel, &err) && err.contains("corrupt") && sentinel == map,
              "corrupt JSON refused and leaves output untouched");

        // Wrong schema version refused
        writeRawFile(dir / "view_settings" / "badver.json",
                     R"({"schema_version":2,"name":"badver","canvases":{"layout":[]}})");
        check(!store.loadPreset("badver", &sentinel, &err) && err.contains("schema_version"),
              "unsupported schema_version refused");

        // Mismatched stored name refused
        writeRawFile(dir / "view_settings" / "renamed.json",
                     R"({"schema_version":1,"name":"other","canvases":{"layout":[]}})");
        check(!store.loadPreset("renamed", &sentinel, &err) && err.contains("does not match"),
              "mismatched internal preset name refused");

        // Unknown canvas in preset refused
        writeRawFile(dir / "view_settings" / "badcanvas.json",
                     R"({"schema_version":1,"name":"badcanvas","canvases":{"plot3d":[]}})");
        check(!store.loadPreset("badcanvas", &sentinel, &err) && err.contains("unknown canvas"),
              "unknown canvas in preset refused");

        // Bad brightness inside preset JSON refused
        writeRawFile(dir / "view_settings" / "badbright.json",
                     R"({"schema_version":1,"name":"badbright","canvases":{"layout":[{"canvas":"layout","kind":"layer","id":"8/0","label":"Metal1","visible":true,"selectable":true,"color":"#ff0000","brightness":150,"hierarchy_level":0}]}})");
        check(!store.loadPreset("badbright", &sentinel, &err) && err.contains("brightness"),
              "out-of-range brightness in preset refused");

        // Delete round-trip & missing delete refusal
        check(store.deletePreset("clean-base.1", &err), "deletes existing preset");
        check(!store.deletePreset("clean-base.1", &err) && err.contains("does not exist"), "deleting missing preset refused");
        check(store.loadPreset("corrupt", &sentinel, &err) == false && store.deletePreset("corrupt", &err),
              "corrupt preset file can still be deleted explicitly");
        store.deletePreset("badver", &err);
        store.deletePreset("renamed", &err);
        store.deletePreset("badcanvas", &err);
        store.deletePreset("badbright", &err);
    }

    // 3. Multi-canvas ViewSettingsPanel: filter, sort, callbacks, bulk actions, API tags
    std::printf("ViewSettingsPanel multi-canvas UI, filter, sort, callbacks, bulk actions\n");
    MockTarget layoutTarget("layout", {
        makeRow("layout", "layer", "8/0", "Metal1  8/0", true, true, "#3c8ce7", 100, 3),
        makeRow("layout", "layer", "10/0", "Metal2  10/0", true, true, "#e76f51", 20, 10),
        makeRow("layout", "object", "via", "Vias", false, true, "#9b5de5", 5, 1),
    });
    MockTarget schTarget("schematic", {
        makeRow("schematic", "object", "instance", "Instances", true, true, "#4ea8de", 100, 2),
        makeRow("schematic", "object", "wire", "Wires", true, false, "#52b788", 85, 0),
    });
    MockTarget timingTarget("timing", {
        makeRow("timing", "overlay", "slack_bins", "Slack Histogram", true, true, "#f4a261", 95, 0),
        makeRow("timing", "path", "worst_setup", "Worst Setup Path", true, true, "#e63946", 100, 1),
    });
    MockTarget waveTarget("waveform", {
        makeRow("waveform", "trace", "VT(out)", "VT(out)", true, true, "#2a9d8f", 100, 0),
        makeRow("waveform", "trace", "VT(in)", "VT(in)", false, true, "#e9c46a", 60, 0),
    });
    MockTarget graphTarget("graph", {
        makeRow("graph", "node", "clock_root", "Clock Root", true, true, "#00b4d8", 100, 0),
        makeRow("graph", "edge", "clock_net", "Clock Edges", true, false, "#90e0ef", 70, 2),
    });

    app::ViewSettingsPanel panel(&store);
    panel.registerTarget(&layoutTarget);
    panel.registerTarget(&schTarget);
    panel.registerTarget(&timingTarget);
    panel.registerTarget(&waveTarget);
    panel.registerTarget(&graphTarget);
    panel.show();
    qapp.processEvents();

    {
        check(panel.registeredCanvases() == (QStringList{"layout", "schematic", "timing", "waveform", "graph"}),
              "all 5 canvases registered in canonical order");
        check(panel.activeCanvas() == "layout", "first registered canvas becomes active");
        check(panel.table()->columnCount() == 7, "table exposes 7 required columns");
        check(panel.table()->horizontalHeaderItem(0)->text() == "Item" &&
                  panel.table()->horizontalHeaderItem(1)->text() == "Kind" &&
                  panel.table()->horizontalHeaderItem(2)->text() == "Visible" &&
                  panel.table()->horizontalHeaderItem(3)->text() == "Selectable" &&
                  panel.table()->horizontalHeaderItem(4)->text() == "Colour" &&
                  panel.table()->horizontalHeaderItem(5)->text() == "Brightness" &&
                  panel.table()->horizontalHeaderItem(6)->text() == "Levels",
              "table headers match Item/Kind/Visible/Selectable/Colour/Brightness/Levels");

        // Every QPushButton carries a view_settings_* API tag
        const auto buttons = panel.findChildren<QPushButton*>();
        bool allTagged = !buttons.isEmpty();
        for (QPushButton* b : buttons) {
            const QString api = b->property("api").toString();
            if (!api.startsWith("view_settings_")) allTagged = false;
        }
        check(allTagged && buttons.size() == 7, "all 7 buttons carry view_settings_* api property");

        // Filter
        panel.setFilter("metal");
        check(panel.visibleRowCount() == 2, "text filter matches Metal1 and Metal2");
        panel.setFilter("via");
        check(panel.visibleRowIds() == QStringList{"via"}, "text filter isolates Vias");
        panel.setFilter("");
        check(panel.visibleRowCount() == 3, "clearing filter restores all rows");

        // Numeric sort on Brightness (5 < 20 < 100, NOT string order "100" < "20" < "5")
        panel.table()->sortItems(app::ViewSettingsPanel::ColBrightness, Qt::AscendingOrder);
        check(panel.table()->item(0, 0)->data(Qt::UserRole).toString() == "via" &&
                  panel.table()->item(1, 0)->data(Qt::UserRole).toString() == "10/0" &&
                  panel.table()->item(2, 0)->data(Qt::UserRole).toString() == "8/0",
              "Brightness column sorts numerically (5 < 20 < 100)");

        // Numeric sort on Levels (1 < 3 < 10, NOT string order "1" < "10" < "3")
        panel.table()->sortItems(app::ViewSettingsPanel::ColLevels, Qt::AscendingOrder);
        check(panel.table()->item(0, 0)->data(Qt::UserRole).toString() == "via" &&
                  panel.table()->item(1, 0)->data(Qt::UserRole).toString() == "8/0" &&
                  panel.table()->item(2, 0)->data(Qt::UserRole).toString() == "10/0",
              "Levels column sorts numerically (1 < 3 < 10)");

        // Apply callbacks for every field
        QString err;
        check(panel.setRowVisible("8/0", false, "layer", "layout", &err) && !layoutTarget.readRows()[0].visible,
              "setRowVisible invokes applyRow");
        check(panel.setRowSelectable("8/0", false, "layer", "layout", &err) && !layoutTarget.readRows()[0].selectable,
              "setRowSelectable invokes applyRow");
        check(panel.setRowColor("8/0", QColor("#123456"), "layer", "layout", &err) &&
                  layoutTarget.readRows()[0].color.name() == "#123456",
              "setRowColor invokes applyRow");
        check(panel.setRowBrightness("8/0", 65, "layer", "layout", &err) && layoutTarget.readRows()[0].brightness == 65,
              "setRowBrightness invokes applyRow");
        check(panel.setRowHierarchyLevel("8/0", 7, "layer", "layout", &err) &&
                  layoutTarget.readRows()[0].hierarchyLevel == 7,
              "setRowHierarchyLevel invokes applyRow");
        check(layoutTarget.singleApplies == 5, "each single-row edit invoked applyRow once");

        // Refusals on bad values & rejected target
        check(!panel.setRowBrightness("8/0", 120, "layer", "layout", &err), "panel refuses brightness 120");
        check(!panel.setRowHierarchyLevel("8/0", -2, "layer", "layout", &err), "panel refuses negative hierarchy level");
        layoutTarget.rejectAll = true;
        check(!panel.setRowVisible("8/0", true, "layer", "layout", &err) && !layoutTarget.readRows()[0].visible,
              "rejected target leaves state unchanged and returns error");
        layoutTarget.rejectAll = false;

        // Filtered bulk actions
        panel.setFilter("metal");
        check(panel.setVisibleAll(true, true, "layout", &err), "Show All updates filtered rows");
        check(layoutTarget.readRows()[0].visible && layoutTarget.readRows()[1].visible && !layoutTarget.readRows()[2].visible,
              "Show All with filter leaves non-matching row hidden");
        check(panel.setSelectableAll(false, true, "layout", &err), "None Selectable updates filtered rows");
        check(!layoutTarget.readRows()[0].selectable && !layoutTarget.readRows()[1].selectable && layoutTarget.readRows()[2].selectable,
              "None Selectable with filter leaves non-matching row selectable");
        panel.setFilter("");
        check(panel.setSelectableAll(true, true, "layout", &err) && layoutTarget.readRows()[0].selectable,
              "All Selectable restores all rows when unfiltered");

        // Canvas switching works across all 5
        for (const QString& c : {"schematic", "timing", "waveform", "graph", "layout"}) {
            check(panel.setCanvas(c, &err) && panel.activeCanvas() == c, ("switches to canvas " + c).toStdString());
        }
        check(!panel.setCanvas("invalid_canvas", &err), "refuses unknown canvas switch");

        // Light theme toggle refreshes swatches without crashing
        app::Theme::apply(qapp, app::Theme::Mode::Light);
        qapp.processEvents();
        app::Theme::apply(qapp, app::Theme::Mode::Dark);
        qapp.processEvents();
    }

    // 4. All 6 view_settings_* commands via Session
    std::printf("view_settings_* session commands\n");
    {
        app::Session session(wsFile);
        app::addViewSettingsCommands(session, &store, &panel);
        panel.setSession(&session);

        // Verify readOnly flags on all 6 commands
        check(session.registry().find("view_settings_get") && session.registry().find("view_settings_get")->readOnly,
              "view_settings_get is registered readOnly=true");
        check(session.registry().find("view_settings_set") && !session.registry().find("view_settings_set")->readOnly,
              "view_settings_set is registered readOnly=false");
        check(session.registry().find("view_settings_preset_save") && !session.registry().find("view_settings_preset_save")->readOnly,
              "view_settings_preset_save is registered readOnly=false");
        check(session.registry().find("view_settings_preset_load") && !session.registry().find("view_settings_preset_load")->readOnly,
              "view_settings_preset_load is registered readOnly=false");
        check(session.registry().find("view_settings_preset_list") && session.registry().find("view_settings_preset_list")->readOnly,
              "view_settings_preset_list is registered readOnly=true");
        check(session.registry().find("view_settings_preset_delete") && !session.registry().find("view_settings_preset_delete")->readOnly,
              "view_settings_preset_delete is registered readOnly=false");

        // view_settings_get (all + single + filter)
        const cmd::Result getAll = session.call("view_settings_get", {});
        check(getAll.ok && getAll.value.toObject().value("canvases").toObject().size() == 5 &&
                  getAll.value.toObject().value("count").toInt() == 11,
              "view_settings_get returns all 5 canvases and 11 rows");
        const cmd::Result getWave = session.call("view_settings_get", {{"canvas", "waveform"}, {"filter", "out"}});
        check(getWave.ok && getWave.value.toObject().value("count").toInt() == 1,
              "view_settings_get filters a single canvas");

        // view_settings_set (single row)
        const cmd::Result setOne = session.call("view_settings_set", {
            {"canvas", "schematic"},
            {"id", "wire"},
            {"visible", false},
            {"selectable", true},
            {"color", "#abcdef"},
            {"brightness", 45},
            {"hierarchy_level", 3},
        });
        check(setOne.ok && !schTarget.readRows()[1].visible && schTarget.readRows()[1].selectable &&
                  schTarget.readRows()[1].color.name() == "#abcdef" && schTarget.readRows()[1].brightness == 45 &&
                  schTarget.readRows()[1].hierarchyLevel == 3,
              "view_settings_set updates single row across all properties");

        // view_settings_set (batch rows)
        const cmd::Result setBatch = session.call("view_settings_set", {
            {"canvas", "timing"},
            {"rows", QJsonArray{
                QJsonObject{{"id", "slack_bins"}, {"visible", false}, {"brightness", 50}},
                QJsonObject{{"id", "worst_setup"}, {"hierarchy_level", 4}},
            }},
        });
        check(setBatch.ok && !timingTarget.readRows()[0].visible && timingTarget.readRows()[0].brightness == 50 &&
                  timingTarget.readRows()[1].hierarchyLevel == 4,
              "view_settings_set updates batch rows");

        // view_settings_set refusals
        check(!session.call("view_settings_set", {{"canvas", "bogus"}, {"all_visible", false}}).ok,
              "view_settings_set refuses unknown canvas");
        check(!session.call("view_settings_set", {{"canvas", "layout"}, {"id", "8/0"}, {"brightness", 101}}).ok,
              "view_settings_set refuses brightness > 100");
        check(!session.call("view_settings_set", {{"canvas", "layout"}, {"id", "8/0"}, {"hierarchy_level", -1}}).ok,
              "view_settings_set refuses hierarchy_level < 0");
        check(!session.call("view_settings_set", {{"canvas", "layout"}, {"id", "missing"}, {"visible", false}}).ok,
              "view_settings_set refuses nonexistent row id");
        check(!session.call("view_settings_set", {{"canvas", "layout"}, {"id", "8/0"}}).ok,
              "view_settings_set refuses empty patch");

        // Preset save -> mutate -> load -> verify exact restore across all 5 canvases
        const auto schBefore = schTarget.readRows();
        const auto timingBefore = timingTarget.readRows();
        const auto graphBefore = graphTarget.readRows();
        const cmd::Result pSave = session.call("view_settings_preset_save", {{"name", "session_snap"}});
        check(pSave.ok && pSave.value.toObject().value("canvases").toArray().size() == 5,
              "view_settings_preset_save writes all 5 canvases");

        // Mutate state
        check(session.call("view_settings_set", {{"canvas", "schematic"}, {"all_visible", true}}).ok,
              "mutates schematic visibility");
        check(session.call("view_settings_set", {{"canvas", "timing"}, {"all_visible", true}}).ok,
              "mutates timing visibility");
        check(session.call("view_settings_set", {{"canvas", "graph"}, {"id", "clock_root"}, {"brightness", 12}}).ok,
              "mutates graph brightness");

        const cmd::Result pList = session.call("view_settings_preset_list", {});
        check(pList.ok && pList.value.toObject().value("presets").toArray().contains("session_snap"),
              "view_settings_preset_list includes saved preset");

        const cmd::Result pLoad = session.call("view_settings_preset_load", {{"name", "session_snap"}});
        check(pLoad.ok && pLoad.value.toObject().value("applied").toArray().size() == 5 &&
                  schTarget.readRows() == schBefore && timingTarget.readRows() == timingBefore &&
                  graphTarget.readRows() == graphBefore,
              "view_settings_preset_load restores all 5 canvases exactly");

        // Traversal refusal via commands
        check(!session.call("view_settings_preset_save", {{"name", "../bad"}}).ok,
              "view_settings_preset_save refuses path traversal");
        check(!session.call("view_settings_preset_load", {{"name", "../bad"}}).ok,
              "view_settings_preset_load refuses path traversal");
        check(!session.call("view_settings_preset_delete", {{"name", "../bad"}}).ok,
              "view_settings_preset_delete refuses path traversal");

        // Delete via command
        check(session.call("view_settings_preset_delete", {{"name", "session_snap"}}).ok,
              "view_settings_preset_delete removes preset");
        check(!session.call("view_settings_preset_load", {{"name", "session_snap"}}).ok,
              "loading deleted preset fails");

        // Button click integration through Session (Show All button updates active canvas)
        panel.setCanvas("layout");
        panel.setFilter("");
        panel.setVisibleAll(false, false, "layout");
        auto btns = panel.findChildren<QPushButton*>();
        QPushButton* showAllBtn = nullptr;
        for (QPushButton* b : btns) {
            if (b->text() == "Show All") showAllBtn = b;
        }
        check(showAllBtn != nullptr, "Show All button found");
        if (showAllBtn) {
            showAllBtn->click();
            check(layoutTarget.readRows()[0].visible && layoutTarget.readRows()[1].visible && layoutTarget.readRows()[2].visible,
                  "clicking Show All button invokes view_settings_set through Session");
        }
    }

    // 5. Headless command mode (panel == nullptr)
    std::printf("Headless view_settings commands (panel == nullptr)\n");
    {
        app::Session headless(wsFile);
        app::addViewSettingsCommands(headless, &store, nullptr);
        check(!headless.call("view_settings_get", {}).ok, "headless view_settings_get fails closed");
        check(!headless.call("view_settings_set", {{"canvas", "layout"}, {"all_visible", true}}).ok,
              "headless view_settings_set fails closed");
        const cmd::Result hSave = headless.call("view_settings_preset_save", {
            {"name", "headless_ok"},
            {"canvases", QJsonObject{
                {"layout", QJsonArray{
                    makeRow("layout", "layer", "8/0", "Metal1", true, true, "#112233", 75, 2).toJson(),
                }},
            }},
        });
        check(hSave.ok, "headless preset save with explicit canvases succeeds");
        const cmd::Result hLoad = headless.call("view_settings_preset_load", {{"name", "headless_ok"}});
        check(hLoad.ok && hLoad.value.toObject().value("canvases").toObject().contains("layout"),
              "headless preset load returns canvases JSON");
        check(headless.call("view_settings_preset_delete", {{"name", "headless_ok"}}).ok,
              "headless preset delete succeeds");
    }

    fs::remove_all(dir);
    std::printf("\n%s (%d failure%s)\n", g_fail == 0 ? "ALL PASSED" : "FAILED", g_fail, g_fail == 1 ? "" : "s");
    return g_fail == 0 ? 0 : 1;
}
