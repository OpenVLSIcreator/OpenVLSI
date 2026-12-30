// test_equiv_debug: equivalence debug model validation, strict JSON round-trip, deterministic
// candidate scoring, Verilog testbench export (verified with iverilog/vvp and verilator when installed),
// and EquivDebugPanel offscreen widget behavior.
#include "app/equiv_debug.h"
#include "app/theme.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTreeWidget>

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

static int g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static bool near(double a, double b, double tol = 1e-12) {
    return std::abs(a - b) <= tol;
}

static QTreeWidgetItem* findTreeItem(QTreeWidget* tree, const QString& nodeId) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        QList<QTreeWidgetItem*> stack{tree->topLevelItem(i)};
        while (!stack.isEmpty()) {
            QTreeWidgetItem* item = stack.takeLast();
            if (item->data(0, Qt::UserRole).toString() == nodeId) return item;
            for (int c = 0; c < item->childCount(); ++c) stack.append(item->child(c));
        }
    }
    return nullptr;
}

static app::EquivCone makeSampleCone() {
    app::EquivCone cone;
    cone.comparePoint = "u_ctrl/out_valid";
    cone.goldenName = "rtl_top";
    cone.revisedName = "netlist_top";
    cone.status = app::EquivStatus::NonEquivalent;
    cone.message = "Counterexample found at cycle 2.";
    cone.summary = {14, 2, 1, 3, 0};

    cone.goldenNodes = {
        {"g_out", "out_valid", "output", "BUF", "r_out", false, false, {"g_mux"}, {}, "rtl/ctrl.v", 42, "u_ctrl.out_valid"},
        {"g_mux", "n_mux", "gate", "MUX2", "r_mux", false, false, {"g_sel", "g_a", "g_b"}, {"g_out"}, "rtl/ctrl.v", 35, "u_ctrl.g_mux"},
        {"g_sel", "sel", "input", "", "r_sel", true, false, {}, {"g_mux"}, "rtl/ctrl.v", 12, "u_ctrl.sel"},
        {"g_a", "data_a", "input", "", "r_a", true, false, {}, {"g_mux"}, "rtl/ctrl.v", 13, "u_ctrl.data_a"},
        {"g_b", "state_q", "register", "DFF", "r_b", true, true, {}, {"g_mux"}, "rtl/ctrl.v", 20, "u_ctrl.state_reg"},
    };
    cone.revisedNodes = {
        {"r_out", "out_valid", "output", "sky_buf_1", "g_out", false, false, {"r_mux"}, {}, "net/ctrl.v", 104, "u_ctrl/_04_"},
        {"r_mux", "n_mux_inv", "gate", "sky_nand2", "g_mux", false, false, {"r_sel", "r_a", "r_b"}, {"r_out"}, "net/ctrl.v", 98, "u_ctrl/_03_"},
        {"r_sel", "sel", "input", "", "g_sel", true, false, {}, {"r_mux"}, "net/ctrl.v", 10, "sel"},
        {"r_a", "data_a", "input", "", "g_a", true, false, {}, {"r_mux"}, "net/ctrl.v", 11, "data_a"},
        {"r_b", "state_q", "register", "sky_dff", "g_b", true, true, {}, {"r_mux"}, "net/ctrl.v", 40, "state_reg"},
        {"r_spare", "spare_inv", "gate", "sky_inv", "", false, false, {"r_a"}, {}, "net/ctrl.v", 120, "u_ctrl/_09_"},
    };
    cone.supportPoints = {"g_sel", "g_a", "g_b"};
    cone.cutPoints = {"g_b", "r_b"};

    cone.counterExamples = {
        {"cex_0", {"sel", "data_a", "state_q"}, {1, 0, 1}, 0, 1, 2},
        {"cex_1", {"sel", "data_a", "state_q"}, {1, 1, 0}, 1, 0, 2},
        {"cex_2", {"sel", "data_a", "state_q"}, {0, 0, 0}, 0, 0, 1},
        {"cex_3", {"sel", "data_a", "state_q"}, {0, 1, 1}, 1, 1, 1},
    };
    return cone;
}

static int runTool(const QString& program, const QStringList& args, QString* output) {
    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(program, args);
    if (!proc.waitForStarted(5000) || !proc.waitForFinished(15000)) {
        if (output) *output = "process failed to run or timed out";
        return -1;
    }
    if (output) *output = QString::fromUtf8(proc.readAll());
    return proc.exitCode();
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);

    std::printf("=== 1. Status helpers ===\n");
    {
        app::EquivStatus st = app::EquivStatus::Error;
        QString err;
        check(app::equivStatusName(app::EquivStatus::Equivalent) == "equivalent" &&
                  app::equivStatusLabel(app::EquivStatus::NonEquivalent) == "Non-Equivalent",
              "canonical names and plain-word labels");
        check(app::parseEquivStatus("aborted", &st, &err) && st == app::EquivStatus::Aborted,
              "parseEquivStatus accepts canonical 'aborted'");
        check(app::parseEquivStatus("unmapped", &st, &err) && st == app::EquivStatus::Unmapped,
              "parseEquivStatus accepts canonical 'unmapped'");
        check(!app::parseEquivStatus("Equivalent", &st, &err) && !err.isEmpty(),
              "parseEquivStatus rejects non-canonical casing");
        check(!app::parseEquivStatus("unknown", &st, &err) && !err.isEmpty(),
              "parseEquivStatus rejects invalid status");
        check(app::equivStatusColor(app::EquivStatus::Equivalent).isValid(),
              "equivStatusColor returns valid theme color");
    }

    std::printf("=== 2. Deterministic candidate scoring ===\n");
    {
        const QList<app::CounterExample> patterns = {
            {"p0", {"a", "b"}, {0, 1}, 0, 1, 0},  // failing
            {"p1", {"a", "b"}, {1, 0}, 1, 0, 0},  // failing
            {"p2", {"a", "b"}, {1, 1}, 1, 0, 0},  // failing
            {"p3", {"a", "b"}, {0, 0}, 0, 0, 0},  // passing
            {"p4", {"a", "b"}, {0, 1}, 1, 1, 0},  // passing
        };
        const QList<app::SuspectNode> suspects = {
            {"n_unrel", "z_unrelated", {false, false, false, true, false}, "rtl/ctrl.v", 9, "c0"},     // TP=0 FN=3 FP=1 -> 0.0
            {"n_noisy", "b_noisy_out", {true, true, true, true, true}, "rtl/ctrl.v", 50, "c1"},        // TP=3 FN=0 FP=2 -> 3/5 = 0.6
            {"n_part", "c_downstream", {true, true, false, false, false}, "rtl/ctrl.v", 44, "c2"},     // TP=2 FN=1 FP=0 -> 2/3
            {"n_root", "a_root_mux", {true, true, true, false, false}, "rtl/ctrl.v", 35, "u_mux"},     // TP=3 FN=0 FP=0 -> 1.0
        };
        QList<app::ErrorCandidate> ranked;
        QString err;
        check(app::scoreErrorCandidates(patterns, suspects, &ranked, &err), "scoreErrorCandidates succeeds on valid input");
        check(ranked.size() == 4, "returns all 4 scored candidates");
        check(ranked[0].nodeId == "n_root" && near(ranked[0].score, 1.0) &&
                  ranked[0].hitCount == 3 && ranked[0].missCount == 0 && ranked[0].falseAlarmCount == 0,
              "root-cause node ranks #1 with exact score 1.0 (3/0/0)");
        check(ranked[1].nodeId == "n_part" && near(ranked[1].score, 2.0 / 3.0) &&
                  ranked[1].hitCount == 2 && ranked[1].missCount == 1 && ranked[1].falseAlarmCount == 0,
              "partial downstream node ranks #2 with exact score 2/3 (2/1/0)");
        check(ranked[2].nodeId == "n_noisy" && near(ranked[2].score, 0.6) &&
                  ranked[2].hitCount == 3 && ranked[2].missCount == 0 && ranked[2].falseAlarmCount == 2,
              "noisy node ranks #3 with exact score 3/5 (3/0/2)");
        check(ranked[3].nodeId == "n_unrel" && near(ranked[3].score, 0.0) &&
                  ranked[3].hitCount == 0 && ranked[3].missCount == 3 && ranked[3].falseAlarmCount == 1,
              "unrelated node ranks #4 with exact score 0.0 (0/3/1)");

        // Exact rational tie-breaking: 1/2 (1 hit, 1 miss, 0 fp) vs 2/4 (2 hit, 0 miss, 2 fp) -> break by signalName ascending!
        const QList<app::CounterExample> tiePatterns = {
            {"t0", {"a"}, {0}, 0, 1, 0},  // failing
            {"t1", {"a"}, {1}, 1, 0, 0},  // failing
            {"t2", {"a"}, {0}, 0, 0, 0},  // passing
            {"t3", {"a"}, {1}, 1, 1, 0},  // passing
        };
        const QList<app::SuspectNode> tieSuspects = {
            {"id_z", "beta_sig", {true, true, true, true}, "", 0, ""},    // TP=2 FN=0 FP=2 -> 2/4 = 0.5
            {"id_b", "alpha_sig", {true, false, false, false}, "", 0, ""}, // TP=1 FN=1 FP=0 -> 1/2 = 0.5
            {"id_a", "alpha_sig", {true, false, false, false}, "", 0, ""}, // TP=1 FN=1 FP=0 -> 1/2 = 0.5
        };
        QList<app::ErrorCandidate> tieRanked;
        check(app::scoreErrorCandidates(tiePatterns, tieSuspects, &tieRanked, &err) &&
                  tieRanked.size() == 3 &&
                  tieRanked[0].nodeId == "id_a" && tieRanked[1].nodeId == "id_b" && tieRanked[2].nodeId == "id_z",
              "exact rational ties break deterministically by signalName then nodeId");

        // All-passing patterns give score 0.0 cleanly
        const QList<app::CounterExample> passOnly = {{"ok0", {"a"}, {0}, 1, 1, 0}};
        QList<app::ErrorCandidate> passRanked;
        check(app::scoreErrorCandidates(passOnly, {{"x", "sig_x", {false}, "", 0, ""}}, &passRanked, &err) &&
                  passRanked.size() == 1 && passRanked[0].score == 0.0,
              "all-passing pattern produces score 0.0 without divide-by-zero");

        // Fail-closed scoring refusals
        check(!app::scoreErrorCandidates({}, suspects, &ranked, &err), "refuses empty patterns");
        check(!app::scoreErrorCandidates(patterns, {{"bad", "bad", {true}, "", 0, ""}}, &ranked, &err),
              "refuses mismatched observedMismatches length");
        check(!app::scoreErrorCandidates(patterns,
                                         {{"dup", "s1", {true, true, true, false, false}, "", 0, ""},
                                          {"dup", "s2", {false, false, false, false, false}, "", 0, ""}},
                                         &ranked, &err),
              "refuses duplicate suspect node ids");
    }

    std::printf("=== 3. JSON round-trip and fail-closed validation ===\n");
    {
        app::EquivCone cone = makeSampleCone();
        const QList<app::SuspectNode> suspects = {
            {"g_mux", "n_mux", {true, true, false, false}, "rtl/ctrl.v", 35, "u_ctrl.g_mux"},
            {"g_out", "out_valid", {true, false, false, false}, "rtl/ctrl.v", 42, "u_ctrl.out_valid"},
            {"g_a", "data_a", {false, false, false, true}, "rtl/ctrl.v", 13, "u_ctrl.data_a"},
        };
        QString err;
        check(app::scoreErrorCandidates(cone.counterExamples, suspects, &cone.candidates, &err),
              "scored candidates attached to sample cone");
        check(cone.validate(&err), "sample cone validates cleanly");

        const QJsonObject j1 = cone.toJson();
        const QByteArray raw = QJsonDocument(j1).toJson(QJsonDocument::Compact);
        const QJsonDocument parsedDoc = QJsonDocument::fromJson(raw);
        app::EquivCone roundTrip;
        check(parsedDoc.isObject() && app::EquivCone::fromJson(parsedDoc.object(), &roundTrip, &err),
              "JSON round-trip succeeds");
        check(roundTrip.toJson() == j1, "JSON round-trip preserves exact object");

        // Malformed refusals (must also leave sentinel object untouched)
        app::EquivCone sentinel = cone;
        auto refuse = [&](QJsonObject bad, const std::string& label) {
            QString e;
            const bool ok = app::EquivCone::fromJson(bad, &sentinel, &e);
            check(!ok && !e.isEmpty() && sentinel.comparePoint == cone.comparePoint, label);
        };

        QJsonObject badVer = j1;
        badVer.insert("schema_version", 2);
        refuse(badVer, "refuses unsupported schema_version");

        QJsonObject unknownKey = j1;
        unknownKey.insert("extra_field", 123);
        refuse(unknownKey, "refuses unknown top-level key");

        QJsonObject badStatus = j1;
        badStatus.insert("status", "maybe");
        refuse(badStatus, "refuses invalid status");

        QJsonObject badScore = j1;
        QJsonArray cands = badScore.value("candidates").toArray();
        QJsonObject c0 = cands.at(0).toObject();
        c0.insert("score", 1.25);
        cands.replace(0, c0);
        badScore.insert("candidates", cands);
        refuse(badScore, "refuses candidate score > 1.0");

        QJsonObject badCexLen = j1;
        QJsonArray cexs = badCexLen.value("counter_examples").toArray();
        QJsonObject x0 = cexs.at(0).toObject();
        x0.insert("input_bits", QJsonArray{1, 0});
        cexs.replace(0, x0);
        badCexLen.insert("counter_examples", cexs);
        refuse(badCexLen, "refuses unequal support_names and input_bits lengths");

        QJsonObject badBit = j1;
        cexs = badBit.value("counter_examples").toArray();
        x0 = cexs.at(0).toObject();
        x0.insert("input_bits", QJsonArray{1, 2, 0});
        cexs.replace(0, x0);
        badBit.insert("counter_examples", cexs);
        refuse(badBit, "refuses input bit outside {0, 1}");

        QJsonObject badNodeUnknown = j1;
        QJsonArray gnodes = badNodeUnknown.value("golden_nodes").toArray();
        QJsonObject gn0 = gnodes.at(0).toObject();
        gn0.insert("bogus", true);
        gnodes.replace(0, gn0);
        badNodeUnknown.insert("golden_nodes", gnodes);
        refuse(badNodeUnknown, "refuses unknown key in LogicNode");

        app::EquivCone badScoreInf = cone;
        badScoreInf.candidates[0].score = std::numeric_limits<double>::quiet_NaN();
        check(!badScoreInf.validate(&err), "validate() refuses NaN candidate score");

        app::EquivCone badPair = cone;
        badPair.goldenNodes[0].pairedId = "r_mux";  // r_mux pairs back to g_mux!
        check(!badPair.validate(&err), "validate() refuses conflicting node pairing");

        app::EquivCone badSupport = cone;
        badSupport.supportPoints.append("missing_node");
        check(!badSupport.validate(&err), "validate() refuses dangling support point");
    }

    std::printf("=== 4. Verilog testbench export ===\n");
    {
        QTemporaryDir tmpDir;
        check(tmpDir.isValid(), "temp dir created for testbench checks");

        QString esc, err;
        check(app::formatVerilogIdentifier("plain_sig_0", &esc, &err) && esc == "plain_sig_0",
              "plain identifier stays unescaped");
        check(app::formatVerilogIdentifier("u_ctrl/sel[0]", &esc, &err) && esc == "\\u_ctrl/sel[0] ",
              "hierarchical/indexed identifier is Verilog-escaped");
        check(app::formatVerilogIdentifier("input", &esc, &err) && esc == "\\input ",
              "Verilog keyword is escaped");
        check(!app::formatVerilogIdentifier("bad name", &esc, &err),
              "identifier with space is refused");
        check(!app::formatVerilogIdentifier("bad\nname", &esc, &err),
              "identifier with newline is refused");

        app::EquivCone cone = makeSampleCone();
        app::CounterExample escapedFail{"cex_esc", {"u_ctrl/sel[0]", "a.b", "input"}, {1, 0, 1}, 0, 1, 3};
        QString tb1, tb2;
        check(app::formatEquivTestbench(cone, escapedFail, &tb1, &err) &&
                  app::formatEquivTestbench(cone, escapedFail, &tb2, &err) &&
                  tb1 == tb2,
              "testbench generation is deterministic");
        check(tb1.contains("\\u_ctrl/sel[0] ") && tb1.contains("\\a.b ") && tb1.contains("\\input ") &&
                  tb1.contains("$display(\"FAIL:") && tb1.contains("$display(\"PASS:") && tb1.contains("$finish;"),
              "testbench contains escaped ids, PASS/FAIL $display, and $finish");

        const QString failPath = tmpDir.filePath("equiv_tb_u_ctrl_out_valid.v");
        const QString passPath = tmpDir.filePath("equiv_tb_pass.v");
        app::CounterExample plainPass{"cex_ok", {"sel", "data_a"}, {0, 1}, 1, 1, 1};
        check(app::exportEquivTestbench(cone, escapedFail, failPath, &err), "exportEquivTestbench writes failing TB");
        check(app::exportEquivTestbench(cone, plainPass, passPath, &err), "exportEquivTestbench writes passing TB");
        check(!app::exportEquivTestbench(cone, plainPass, tmpDir.filePath("no_such_dir/tb.v"), &err),
              "exportEquivTestbench refuses missing output directory");

        const QString iverilog = QStandardPaths::findExecutable("iverilog");
        const QString vvp = QStandardPaths::findExecutable("vvp");
        const QString verilator = QStandardPaths::findExecutable("verilator");
        if (!iverilog.isEmpty() && !vvp.isEmpty()) {
            QString out;
            const QString simFail = tmpDir.filePath("fail.vvp");
            check(runTool(iverilog, {"-Wall", "-o", simFail, failPath}, &out) == 0 && out.trimmed().isEmpty(),
                  "iverilog -Wall compiles escaped failing TB with zero warnings");
            out.clear();
            check(runTool(vvp, {simFail}, &out) == 0 && out.contains("FAIL: u_ctrl/out_valid (cex_esc) cycle=3 golden=0 revised=1"),
                  "vvp runs failing TB and prints exact FAIL verdict");

            const QString simPass = tmpDir.filePath("pass.vvp");
            out.clear();
            check(runTool(iverilog, {"-Wall", "-o", simPass, passPath}, &out) == 0 && out.trimmed().isEmpty(),
                  "iverilog -Wall compiles plain passing TB with zero warnings");
            out.clear();
            check(runTool(vvp, {simPass}, &out) == 0 && out.contains("PASS: u_ctrl/out_valid (cex_ok) cycle=1 value=1"),
                  "vvp runs passing TB and prints exact PASS verdict");
        } else {
            std::printf("  [INFO] iverilog/vvp not found; skipping simulation check\n");
        }
        if (!verilator.isEmpty()) {
            QString out;
            const int rc = runTool(verilator, {"--lint-only", "-Wall", failPath}, &out);
            if (rc != 0) std::printf("    verilator output:\n%s\n", out.toUtf8().constData());
            check(rc == 0, "verilator --lint-only -Wall accepts escaped failing TB cleanly");
        } else {
            std::printf("  [INFO] verilator not found; skipping lint check\n");
        }
    }

    std::printf("=== 5. EquivDebugPanel offscreen widget ===\n");
    {
        app::EquivDebugPanel panel;
        panel.resize(1100, 760);
        check(!panel.hasCone(), "panel starts empty");
        check(!panel.openSourceButton()->isEnabled() && !panel.exportTestbenchButton()->isEnabled(),
              "action buttons start disabled before loading a cone");
        check(panel.openSourceButton()->property("api").toString() == "equiv_open_source" &&
                  panel.exportTestbenchButton()->property("api").toString() == "equiv_export_testbench",
              "action buttons expose equiv_* api properties");

        app::EquivCone cone = makeSampleCone();
        const QList<app::SuspectNode> suspects = {
            {"g_mux", "n_mux", {true, true, false, false}, "rtl/ctrl.v", 35, "u_ctrl.g_mux"},
            {"g_a", "data_a", {false, false, false, true}, "rtl/ctrl.v", 13, "u_ctrl.data_a"},
        };
        QString err;
        check(app::scoreErrorCandidates(cone.counterExamples, suspects, &cone.candidates, &err), "panel candidates scored");
        check(panel.setCone(cone, &err), "panel.setCone accepts valid cone");
        check(panel.summaryLabel()->text() == "Equivalent: 14  |  Non-Equivalent: 2  |  Aborted: 1  |  Unmapped: 3",
              "summary bar shows exact paired counts");
        check(panel.goldenTree()->topLevelItemCount() == 1 && panel.revisedTree()->topLevelItemCount() == 2,
              "golden and revised cone trees build root hierarchy cleanly");

        QString lastPairG, lastPairR;
        QObject::connect(&panel, &app::EquivDebugPanel::pairSelected,
                         [&](const QString& g, const QString& r) { lastPairG = g; lastPairR = r; });

        check(panel.selectNode(true, "g_mux"), "selectNode selects golden keypoint");
        check(panel.selectedGoldenNodeId() == "g_mux" && panel.selectedRevisedNodeId() == "r_mux",
              "selecting golden node highlights paired revised counterpart");
        check(lastPairG == "g_mux" && lastPairR == "r_mux", "pairSelected signal emitted");
        QTreeWidgetItem* revMux = findTreeItem(panel.revisedTree(), "r_mux");
        check(revMux && panel.revisedTree()->currentItem() == revMux && revMux->background(0).style() != Qt::NoBrush,
              "revised counterpart item is current and highlighted");

        check(panel.selectNode(false, "r_spare"), "selectNode selects unpaired revised node");
        check(panel.selectedGoldenNodeId().isEmpty() && panel.selectedRevisedNodeId() == "r_spare" &&
                  panel.goldenTree()->currentItem() == nullptr,
              "selecting unpaired node clears opposite selection");

        // Pattern table checks: 4 rows, differing Golden/Revised highlighted
        check(panel.patternTable()->rowCount() == 4, "pattern table has 4 rows");
        check(panel.patternTable()->columnCount() == 8, "pattern table has Pattern, Cycle, 3 supports, Golden, Revised, Result");
        check(panel.patternTable()->item(0, 7)->text() == "Mismatch" &&
                  panel.patternTable()->item(0, 5)->background().style() != Qt::NoBrush &&
                  panel.patternTable()->item(0, 6)->background().style() != Qt::NoBrush,
              "failing pattern highlights Golden and Revised differing bits");
        check(panel.patternTable()->item(2, 7)->text() == "Match" &&
                  panel.patternTable()->item(2, 5)->background().style() == Qt::NoBrush,
              "passing pattern is not mismatch-highlighted");

        // Candidate table checks: score bar widget + Open Source + Export Testbench signals
        check(panel.candidateTable()->rowCount() == 2, "candidate table has 2 ranked rows");
        auto* scoreBar = qobject_cast<QProgressBar*>(panel.candidateTable()->cellWidget(0, 2));
        check(scoreBar && scoreBar->value() == 1000 && scoreBar->text() == "100.0%",
              "top candidate shows 100.0% score progress bar");

        QString jumpFile, jumpCell;
        int jumpLine = 0;
        QObject::connect(&panel, &app::EquivDebugPanel::jumpRequested,
                         [&](const QString& f, int l, const QString& c) { jumpFile = f; jumpLine = l; jumpCell = c; });
        panel.selectCandidate(0);
        check(panel.openSourceButton()->isEnabled() && panel.openSelectedSource() &&
                  jumpFile == "rtl/ctrl.v" && jumpLine == 35 && jumpCell == "u_ctrl.g_mux",
              "Open Source emits exact jumpRequested(file, line, cell)");

        QTemporaryDir tmpDir;
        QString exportedPath;
        QObject::connect(&panel, &app::EquivDebugPanel::testbenchExported,
                         [&](const QString& p) { exportedPath = p; });
        const QString tbOut = tmpDir.filePath("exported_tb.v");
        panel.selectCounterExample(1);
        check(panel.exportSelectedTestbench(tbOut) && exportedPath == tbOut && QFile::exists(tbOut),
              "Export Testbench writes selected counterexample and emits testbenchExported");

        // Theme switch preserves current table row selections
        app::Theme::apply(qapp, app::Theme::Mode::Light);
        check(panel.selectedCandidate() == 0 && panel.selectedCounterExample() == 1,
              "theme switch preserves active candidate and pattern row selection");
        app::Theme::apply(qapp, app::Theme::Mode::Dark);

        // JSON file load + fail-closed invalid setCone preserving state
        const QString jsonPath = tmpDir.filePath("cone.json");
        {
            QFile f(jsonPath);
            check(f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(cone.toJson()).toJson()) > 0,
                  "wrote sample cone JSON file");
        }
        panel.clear();
        check(!panel.hasCone() && panel.goldenTree()->topLevelItemCount() == 0, "clear resets panel");
        check(panel.loadJsonFile(jsonPath, &err) && panel.hasCone() && panel.goldenTree()->topLevelItemCount() == 1,
              "loadJsonFile loads valid cone JSON");

        app::EquivCone invalid = cone;
        invalid.comparePoint.clear();
        check(!panel.setCone(invalid, &err) && panel.cone().comparePoint == cone.comparePoint,
              "setCone refuses invalid cone without clobbering loaded cone");

        // Cyclic fanin graph must build safely without infinite recursion
        app::EquivCone cyclic;
        cyclic.comparePoint = "cyc_out";
        cyclic.goldenName = "g";
        cyclic.revisedName = "r";
        cyclic.status = app::EquivStatus::Aborted;
        cyclic.summary = {0, 0, 1, 0, 1};
        cyclic.goldenNodes = {
            {"a", "na", "gate", "INV", "", false, false, {"b"}, {"b"}, "", 0, ""},
            {"b", "nb", "gate", "INV", "", false, false, {"a"}, {"a"}, "", 0, ""},
        };
        check(panel.setCone(cyclic, &err) && panel.summaryLabel()->text().contains("Error: 1"),
              "cyclic cone builds safely and displays non-zero Error summary count");
    }

    std::printf("\nResult: %d failure(s)\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
