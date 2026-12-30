#include "app/constraint_forms.h"
#include "app/constraint_table.h"
#include "app/theme.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProcess>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QTreeWidget>

#include <cmath>
#include <cstdio>
#include <iostream>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const QString& msg) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "FAIL: " << msg.toStdString() << "\n";
    }
}

bool runTclParseCheck(const QString& sdcText, QString* stderrOut) {
    // Parse Tcl command syntax safely without executing SDC commands (stubbing unknown/get_* commands).
    QString script =
        "proc unknown {args} {}\n"
        "proc get_ports {args} { return [list __p__] }\n"
        "proc get_pins {args} { return [list __pin__] }\n"
        "proc get_clocks {args} { return [list __clk__] }\n"
        "proc get_cells {args} { return [list __cell__] }\n"
        "proc get_nets {args} { return [list __net__] }\n"
        "proc all_outputs {} { return [list __ao__] }\n"
        "proc all_inputs {} { return [list __ai__] }\n"
        "if {[info complete $env(SDC_DATA)] == 0} { puts stderr \"incomplete tcl\"; exit 2 }\n"
        "if {[catch {eval $env(SDC_DATA)} err]} { puts stderr $err; exit 1 }\n";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("SDC_DATA", sdcText);
    proc.setProcessEnvironment(env);
    proc.start("tclsh", {});
    if (!proc.waitForStarted(3000)) {
        if (stderrOut) *stderrOut = "tclsh failed to start";
        return false;
    }
    proc.write(script.toUtf8());
    proc.closeWriteChannel();
    proc.waitForFinished(5000);
    if (stderrOut) *stderrOut = QString::fromUtf8(proc.readAllStandardError()).trimmed();
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

int countNonBgPixels(const QImage& img) {
    if (img.isNull()) return 0;
    const QRgb bg = img.pixel(0, 0);
    int diff = 0;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            if (line[x] != bg) ++diff;
        }
    }
    return diff;
}

int countImageDiffPixels(const QImage& a, const QImage& b) {
    if (a.size() != b.size()) return a.width() * a.height();
    int diff = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* la = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const QRgb* lb = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if (la[x] != lb[x]) ++diff;
        }
    }
    return diff;
}

}  // namespace

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);

    // 1. CRUD + duplicate + move + enable/disable + undo/redo
    {
        app::ConstraintStore store;
        int changes = 0;
        QObject::connect(&store, &app::ConstraintStore::changed, [&] { ++changes; });

        auto c1 = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        c1.name = "core_clk";
        c1.period = 10.0;
        c1.ports = {"clk"};
        const int id1 = store.addConstraint(c1, "Main clock", true);
        check(id1 > 0, "addConstraint returns positive id");

        auto c2 = app::TimingConstraint::makeDefault(app::ConstraintKind::InputDelay);
        c2.delay = 2.0;
        c2.clock = "core_clk";
        c2.ports = {"din"};
        const int id2 = store.addConstraint(c2, "Input arrival", true);
        check(id2 > id1, "second id increases");
        check(store.rowCount() == 2, "rowCount == 2");

        const int id3 = store.duplicateConstraint(id1);
        check(id3 > 0 && store.rowCount() == 3, "duplicateConstraint adds row");
        check(store.moveConstraint(id3, 0), "moveConstraint to index 0");
        check(store.rows().at(0).id == id3, "duplicated row moved to front");
        check(store.setEnabled(id2, false), "setEnabled(false)");
        check(!store.findById(id2)->enabled, "enabled updated to false");
        check(store.removeConstraint(id3), "removeConstraint");
        check(store.rowCount() == 2, "rowCount back to 2 after remove");

        check(store.canUndo(), "canUndo after mutations");
        check(store.undo(), "undo removeConstraint");
        check(store.rowCount() == 3, "rowCount == 3 after undo");
        check(store.canRedo(), "canRedo after undo");
        check(store.redo(), "redo removeConstraint");
        check(store.rowCount() == 2, "rowCount == 2 after redo");
        check(changes > 0, "changed signal emitted");
    }

    // 2. Round-trip all 10 ConstraintKinds + passthrough + comments + continuations + tclsh
    {
        app::ConstraintStore store;
        for (app::ConstraintKind k : app::allConstraintKinds()) {
            auto c = app::TimingConstraint::makeDefault(k);
            QString err;
            check(c.validate(&err), QString("default %1 valid: %2").arg(app::constraintKindName(k), err));
            check(store.addConstraint(c) > 0, QString("added default %1").arg(app::constraintKindName(k)));
        }
        // Special Tcl quoting row
        auto nasty = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        nasty.name = "clk $a [exit 1]";
        nasty.period = 8.0;
        nasty.useWaveform = true;
        nasty.riseEdge = 0.0;
        nasty.fallEdge = 4.0;
        nasty.ports = {"port a", "bus[0]"};
        check(store.addConstraint(nasty) > 0, "added special-char clock");
        // Passthrough unknown command
        check(store.addPassthrough("set_load 0.05 [all_outputs]") > 0, "added passthrough");

        QString err;
        const QString sdc1 = store.exportSdcText(&err);
        check(!sdc1.isEmpty() && err.isEmpty(), "exportSdcText succeeds: " + err);

        QString tclErr;
        check(runTclParseCheck(sdc1, &tclErr), "tclsh parses exported SDC cleanly: " + tclErr);

        app::ConstraintStore reimported;
        app::SdcImportResult res;
        check(reimported.importSdcText(sdc1, &res, true), "reimport exported SDC: " + res.firstError());
        check(res.errorCount == 0, "zero import errors");
        check(res.passthroughCount >= 1, "passthrough preserved count >= 1");

        const QString sdc2 = reimported.exportSdcText(&err);
        check(err.isEmpty(), "second exportSdcText succeeds: " + err);
        check(sdc2 == sdc1, "SDC round-trip is identical");

        // Disabled row exports as commented line
        const int firstId = store.rows().first().id;
        store.setEnabled(firstId, false);
        const QString sdcDisabled = store.exportSdcText(&err);
        check(sdcDisabled.contains("# [disabled] "), "disabled row commented in SDC");

        // Backslash continuation + comments + semicolons
        const QString multi =
            "# Header comment\n"
            "create_clock -name sys_clk \\\n"
            "  -period 12.5 [get_ports {clk_in}]\n"
            "set_input_delay -clock sys_clk 1.5 [get_ports in_a]; set_output_delay -clock sys_clk 2.0 [get_ports out_a]\n"
            "set_load 0.02 [all_outputs]\n";
        app::ConstraintStore multiStore;
        app::SdcImportResult multiRes;
        check(multiStore.importSdcText(multi, &multiRes, true), "import multiline/semicolon SDC: " + multiRes.firstError());
        check(multiRes.importedCount == 3, QString("expected 3 imported rows, got %1").arg(multiRes.importedCount));
        check(multiRes.passthroughCount == 1, QString("expected 1 passthrough, got %1").arg(multiRes.passthroughCount));
        check(multiRes.commentCount == 1, QString("expected 1 comment, got %1").arg(multiRes.commentCount));
    }

    // 3. Fail-closed malformed SDC rejection (must not corrupt existing store)
    {
        app::ConstraintStore store;
        auto good = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        good.name = "keep_me";
        store.addConstraint(good);

        app::SdcImportResult res;
        const bool ok = store.importSdcText("create_clock -name bad -period -5 [get_ports clk]\n", &res, true);
        check(!ok, "malformed negative period SDC rejected");
        check(res.errorCount > 0, "errorCount > 0 on malformed SDC");
        check(store.rowCount() == 1 && store.rows().first().constraint.name == "keep_me",
              "store left untouched on failed import");

        app::TimingConstraint parsed;
        QString err;
        check(!app::parseSdcCommand("create_clock -name x -period abc [get_ports clk]", &parsed, &err),
              "parseSdcCommand rejects non-numeric period");
        check(!err.isEmpty(), "parseSdcCommand sets plain-word error");
    }

    // 4. Atomic JSON & SDC file round-trip
    {
        QTemporaryDir dir;
        check(dir.isValid(), "temp dir valid");
        app::ConstraintStore store;
        store.addConstraint(app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock));
        store.addConstraint(app::TimingConstraint::makeDefault(app::ConstraintKind::MulticyclePath));
        store.addPassthrough("set_driving_cell -lib_cell BUF [all_inputs]");

        QString err;
        const QString jsonPath = dir.filePath("constraints.json");
        check(store.saveJsonFile(jsonPath, &err), "saveJsonFile: " + err);
        app::ConstraintStore loadedJson;
        check(loadedJson.loadJsonFile(jsonPath, &err), "loadJsonFile: " + err);
        check(loadedJson.rowCount() == store.rowCount(), "JSON round-trip row count matches");

        // Reject wrong schema version
        QJsonObject badObj{{"schemaVersion", 99}, {"rows", QJsonArray{}}};
        check(!loadedJson.fromJson(badObj, &err), "fromJson rejects bad schemaVersion");
        check(loadedJson.rowCount() == store.rowCount(), "loadedJson untouched on bad schemaVersion");

        const QString sdcPath = dir.filePath("constraints.sdc");
        check(store.saveSdcFile(sdcPath, &err), "saveSdcFile: " + err);
        app::ConstraintStore loadedSdc;
        app::SdcImportResult res;
        check(loadedSdc.loadSdcFile(sdcPath, &res, true), "loadSdcFile: " + res.firstError());
        check(loadedSdc.rowCount() == store.rowCount(), "SDC file round-trip row count matches");
    }

    // 5. ConstraintTableWidget offscreen UI, tree filtering, adder row, inline edit, context menu, theme render
    {
        app::ConstraintStore store;
        auto clk = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        clk.name = "main_clk";
        clk.period = 10.0;
        clk.ports = {"clk"};
        const int clkId = store.addConstraint(clk);
        auto inD = app::TimingConstraint::makeDefault(app::ConstraintKind::InputDelay);
        inD.clock = "main_clk";
        inD.delay = 1.5;
        inD.ports = {"in_data"};
        store.addConstraint(inD);
        store.addPassthrough("set_max_fanout 8 [current_design]");

        app::ConstraintTableWidget widget(&store);
        widget.resize(1120, 640);
        widget.show();
        qapp.processEvents();

        check(widget.visibleRowIds().size() == 3, "all 3 rows initially visible");

        widget.selectCategory(app::ConstraintCategory::Clocks);
        check(widget.visibleRowIds().size() == 1 && widget.visibleRowIds().first() == clkId,
              "Clocks category filters to 1 row");

        widget.selectCategory(app::ConstraintCategory::Passthrough);
        check(widget.visibleRowIds().size() == 1, "Passthrough category filters to 1 row");

        widget.selectCategory(app::ConstraintCategory::All);
        widget.setFilterText("in_data");
        check(widget.visibleRowIds().size() == 1, "search filter narrows to in_data");
        widget.setFilterText("");
        check(widget.visibleRowIds().size() == 3, "clearing filter restores 3 rows");

        // Inline adder row: valid SDC succeeds, invalid fails closed
        widget.setAdderConstraintKind(0);
        widget.setAdderSdcText("create_clock -name aux_clk -period 20 [get_ports aux]");
        QString err;
        check(widget.commitAdderRow(&err), "adder row commits valid SDC: " + err);
        check(store.rowCount() == 4, "rowCount increased to 4");

        widget.setAdderConstraintKind(0);
        widget.setAdderSdcText("create_clock -name bad_clk -period 0 [get_ports bad]");
        check(!widget.commitAdderRow(&err), "adder row rejects zero-period clock");
        check(!widget.adderError().isEmpty(), "adderError populated on invalid row");
        check(store.rowCount() == 4, "rowCount stays 4 after rejected adder row");

        // Inline edit SDC cell & Key Params cell
        check(widget.selectRowById(clkId), "selectRowById(clkId)");
        QTableWidget* tw = widget.tableWidget();
        tw->item(0, app::ConstraintTableWidget::ColParams)->setText("period=8.0");
        qapp.processEvents();
        check(std::fabs(store.findById(clkId)->constraint.period - 8.0) < 1e-9,
              "inline Key Params edit updated clock period to 8.0");

        tw->item(0, app::ConstraintTableWidget::ColSdc)->setText("create_clock -name main_clk -period -2 [get_ports clk]");
        qapp.processEvents();
        check(std::fabs(store.findById(clkId)->constraint.period - 8.0) < 1e-9,
              "invalid inline SDC edit does NOT overwrite valid period");
        check(!widget.inlineEditError(clkId).isEmpty(), "invalid inline SDC flags row error");

        // Actions & context menu
        check(widget.duplicateSelected() > 0, "duplicateSelected adds row");
        check(widget.copySelectedSdc(), "copySelectedSdc succeeds");
        check(!QApplication::clipboard()->text().isEmpty(), "clipboard has SDC text");
        check(widget.deleteSelected(), "deleteSelected removes duplicated row");

        QMenu* menu = widget.buildContextMenu(clkId, &widget);
        check(menu && menu->actions().size() >= 6, "context menu builds expected actions");
        delete menu;

        const QJsonObject st = widget.stateJson();
        check(st.value("count").toInt() == store.rowCount(), "stateJson count matches store");

        // Dark + Light offscreen renders
        app::Theme::apply(qapp, app::Theme::Mode::Dark);
        widget.applyTheme();
        qapp.processEvents();
        QImage darkImg(widget.size(), QImage::Format_ARGB32);
        widget.render(&darkImg);
        check(countNonBgPixels(darkImg) > 5000, "dark render is non-blank");

        app::Theme::apply(qapp, app::Theme::Mode::Light);
        widget.applyTheme();
        qapp.processEvents();
        QImage lightImg(widget.size(), QImage::Format_ARGB32);
        widget.render(&lightImg);
        check(countNonBgPixels(lightImg) > 5000, "light render is non-blank");
        check(countImageDiffPixels(darkImg, lightImg) > 5000, "dark and light renders differ");
    }

    std::cout << "PASS=" << g_pass << " FAIL=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
