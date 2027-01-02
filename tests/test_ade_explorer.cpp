// test_ade_explorer: ADE Explorer, offscreen. It shows a maestro view's setup in its tables; an edit is the setup in
// the database, a refused one reverts and says why; Run goes to the background and its results fill the outputs
// table, specs coloured; an undo elsewhere redraws it.
#include "app/ade_explorer.h"
#include "app/analysis_dialog.h"
#include "sim/analyses.h"
#include "app/theme.h"
#include "app/ciw.h"
#include "sim/calc.h"

#include <QApplication>
#include <QRegularExpression>
#include <QPlainTextEdit>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QStyledItemDelegate>
#include <QPushButton>
#include <QTreeWidget>
#include <QElapsedTimer>
#include <QTableWidget>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}
static QString cell(QTableWidget* t, int r, int c) { return t->item(r, c) ? t->item(r, c)->text() : QString(); }

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("ade explorer test " + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
        app::Session session(QString::fromStdString((dir / "openvlsi.libs").string()));
        app::Ciw ciw(session);
        auto must = [&](const char* name, const QJsonObject& a) {
            const cmd::Result r = session.call(name, a);
            if (!r.ok) check(false, std::string(name) + " must succeed: " + r.error.toStdString());
            return r.value;
        };
        // a divider: R0 1k from in (1 V) to out, R1 {rval} from out to ground
        must("library_create", {{"library", "l"}, {"path", "l.oalib"}});
        for (auto [c, prefix, tmpl] : {std::tuple{"res", "R", "[|PLUS] [|MINUS] [@r]"}, std::tuple{"vdc", "V", "[|PLUS] [|MINUS] dc 1"}}) {
            must("cell_create", {{"library", "l"}, {"cell", c}});
            must("view_create", {{"library", "l"}, {"cell", c}, {"view", "symbol"}, {"type", "symbol"}});
            for (auto [n, y] : {std::pair{"PLUS", 100}, std::pair{"MINUS", -100}})
                must("pin_add", {{"library", "l"}, {"cell", c}, {"view", "symbol"}, {"name", n}, {"direction", "inputOutput"}, {"x", 0}, {"y", y}});
            must("cell_prop_set", {{"library", "l"}, {"cell", c}, {"key", "spice"}, {"value", QJsonObject{{"prefix", prefix}, {"template", tmpl}}}});
        }
        must("cell_create", {{"library", "l"}, {"cell", "div"}});
        must("view_create", {{"library", "l"}, {"cell", "div"}, {"view", "schematic"}, {"type", "schematic"}});
        struct I { const char* name; const char* master; int x; const char* minus; const char* plus; const char* r; };
        for (const I& i : {I{"V0", "vdc", 0, "gnd!", "in", nullptr}, I{"R0", "res", 500, "out", "in", "1k"}, I{"R1", "res", 1000, "gnd!", "out", "{rval}"}}) {
            QJsonObject a{{"library", "l"}, {"cell", "div"}, {"view", "schematic"}, {"master_library", "l"}, {"master_cell", i.master}, {"name", i.name},
                          {"x", i.x}, {"y", 0}};
            if (i.r) a["params"] = QJsonObject{{"r", i.r}};
            must("instance_add", a);
            for (auto [net, y] : {std::pair{i.minus, -100}, std::pair{i.plus, 100}})
                must("label_add", {{"library", "l"}, {"cell", "div"}, {"view", "schematic"}, {"name", net}, {"x", i.x}, {"y", y}});
        }
        must("view_create", {{"library", "l"}, {"cell", "div"}, {"view", "ade"}, {"type", "maestro"}});
        const QJsonObject view{{"library", "l"}, {"cell", "div"}, {"view", "ade"}};
        QJsonObject set = view;
        set["setup"] = QJsonObject{{"tests", QJsonArray{QJsonObject{{"name", "op"}, {"design", "l/div/schematic"}, {"analyses", QJsonArray{QJsonObject{{"type", "op"}}}}}}},
                                   {"variables", QJsonObject{{"rval", "1k"}}},
                                   {"outputs", QJsonArray{QJsonObject{{"test", "op"}, {"name", "vout"}, {"expression", "VOP(out)"}, {"min", "0.4"}, {"max", "0.6"}}}}};
        must("ade_setup_set", set);
        auto setup = [&] { return must("ade_setup_get", view).toObject(); };

        check(must("editor_open", view).toString() == "maestro", "editor_open opens ADE Explorer on a maestro view");
        app::AdeExplorer* ade = ciw.explorer("l", "div", "ade");
        check(ade && cell(ade->tests(), 0, 1) == "op" && cell(ade->tests(), 0, 3) == "op" && ade->tests()->rowCount() == 2 &&
                  cell(ade->variables(), 0, 0) == "rval" && cell(ade->outputs(), 0, 2) == "VOP(out)",
              "its tables show the setup, with a blank row to add to");

        // the analyses as forms: a tick and fields are the setup's analyses; the card shows as it is filled in; a bad field is said and not saved
        {
            app::AnalysisDialog* d = ade->editAnalyses("op", "tran");
            const auto field = [&](const char* name) {
                for (QWidget* w : d->findChildren<QWidget*>())
                    if (w->accessibleName() == name) return w;
                return static_cast<QWidget*>(nullptr);
            };
            auto* stop = qobject_cast<QLineEdit*>(field("tran stop"));
            auto* source = qobject_cast<QComboBox*>(field("dc source"));
            auto* card = qobject_cast<QLabel*>(field("card"));
            auto* problem = qobject_cast<QLabel*>(field("analysis problem"));
            auto* ok = d->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            check(stop && source && card && stop->text() == "1u" && card->text().contains(".tran 1n 1u") && source->findText("V0") >= 0,
                  "the form of a new analysis holds its standard values, offers the design's sources, and shows its card");
            stop->selectAll();
            stop->insert("-3");
            auto* list = d->findChild<QTreeWidget*>();
            list->currentItem()->setCheckState(0, Qt::Checked);
            ok->click();
            check(card->text().contains("must be above 0") && problem->text().contains("tran.stop") == false && problem->text().contains("above 0") &&
                      setup()["tests"].toArray()[0].toObject()["analyses"].toArray().size() == 1,
                  "a bad value is said on the card line and on OK, and nothing is saved: " + problem->text().toStdString());
            stop->selectAll();
            stop->insert("5u");
            check(card->text().contains(".tran 1n 5u"), "the card follows the typing: " + card->text().toStdString());
            ok->click();
            const QJsonArray as = setup()["tests"].toArray()[0].toObject()["analyses"].toArray();
            check(as.size() == 2 && sim::analysesText(as) == "op; tran step=1n stop=5u" && cell(ade->tests(), 0, 3) == "op; tran step=1n stop=5u",
                  "OK writes the setup, and the table shows it as text: " + sim::analysesText(as).toStdString());
            // and back: the typed text is what the form holds
            ade->tests()->item(0, 3)->setText("op; tran step=2n stop=8u maxstep=4n uic=1");
            d = ade->editAnalyses("op", "tran");
            auto* step = qobject_cast<QLineEdit*>(field("tran step"));
            auto* uic = qobject_cast<QCheckBox*>(field("tran uic"));
            check(step && step->text() == "2n" && uic && uic->isChecked() && d->values("tran") == setup()["tests"].toArray()[0].toObject()["analyses"].toArray()[1].toObject(),
                  "typed text opens in the form with the same meaning");
            d->reject();
            ade->tests()->item(0, 3)->setText("op");
            // a new test: its design offered (the maestro view's cell's schematic), and its analysis
            d = new app::AnalysisDialog(session, view, "", "op", ade);
            auto* design = qobject_cast<QComboBox*>(field("test design"));
            check(design && design->currentText() == "l/div/schematic", "a new test's design is offered: " + (design ? design->currentText().toStdString() : ""));
            d->reject();
        }

        ade->variables()->item(0, 1)->setText("1k 3k");
        check(setup()["variables"].toObject()["rval"] == "1k 3k" && ade->status() == "Setup saved", "an edit is saved: rval now sweeps 1k, 3k");
        ade->tests()->item(0, 3)->setText("bogus");
        check(ade->status().contains("type 'bogus'") && setup()["tests"].toArray()[0].toObject()["analyses"].toArray()[0].toObject()["type"] == "op" &&
                  cell(ade->tests(), 0, 3) == "bogus" && ade->tests()->item(0, 3)->toolTip().contains("type 'bogus'"),
              "a refused edit says why, stays as typed, and the setup keeps what it had (" + ade->status().toStdString() + ")");
        ade->tests()->item(0, 3)->setText("op");
        check(ade->tests()->item(0, 3)->toolTip().isEmpty() && ade->status() == "Setup saved", "put right, it is saved and unmarked");


        ade->run();
        QElapsedTimer t;
        t.start();
        while (ade->running() && t.elapsed() < 60000) qapp.processEvents(QEventLoop::AllEvents, 50);
        QTableWidget* o = ade->outputs();
        check(!ade->running() && o->columnCount() == 7 && cell(o, 0, 5) == "500m" && cell(o, 0, 6) == "750m" &&
                  o->item(0, 6)->foreground().color() == app::Theme::current().fail && o->item(0, 5)->foreground().color() != app::Theme::current().fail &&
                  ade->histories() == QStringList{"Interactive.1"},
              "Run in the background: one column per point, 0.5 passes, 0.75 fails its max (" + cell(o, 0, 5).toStdString() + ", " +
                  cell(o, 0, 6).toStdString() + ", " + ade->status().toStdString() + ")");

        o->setCurrentCell(0, 6);
        const QString d = ade->derivation(0, 6);
        check(d.contains("Equation    VOP(out) = 750m") && d.contains("variables    rval = 3k") && d.contains("corner       Nominal, temperature 27") &&
                  d.contains("analyses     .op") && d.contains("input.cir") && d.contains("1. VOP(out) = 750m") && d.contains("Spec        0.4 <= 750m <= 0.6: fail"),
              "a result's derivation: its equation, every parameter of its point, the steps, the spec's verdict\n" + d.toStdString());
        if (const char* to = std::getenv("OPENVLSI_GRAB")) ade->grab().save(to);  // to look at it
        check(session.call("edit_undo", {{"library", "l"}}).ok && cell(ade->variables(), 0, 1) == "1k", "an undo from anywhere redraws the setup");

        // Monte Carlo: its tab, its run, a column per statistic, how each came about
        ade->montecarlo()->item(0, 3)->setText("rval=agauss(1k,100,1)");
        ade->montecarlo()->item(0, 0)->setText("8");
        check(setup()["montecarlo"].toObject()["samples"].toInt() == 8 && setup()["montecarlo"].toObject()["variables"].toObject()["rval"] == "agauss(1k,100,1)",
              "the Monte Carlo tab edits the setup's montecarlo section");
        ade->run("montecarlo");
        t.restart();
        while (ade->running() && t.elapsed() < 60000) qapp.processEvents(QEventLoop::AllEvents, 50);
        const QString meanHeader = o->horizontalHeaderItem(6) ? o->horizontalHeaderItem(6)->text() : QString();
        const double mean = cell(o, 0, 6).isEmpty() ? 0 : sim::siNumber(cell(o, 0, 6).toStdString());
        const QString md = ade->derivation(0, 6);
        check(!ade->running() && o->columnCount() == 11 && meanHeader == "MC mean" && cell(o, 0, 5) == "8" && mean > 0.4 && mean < 0.6 &&
                  cell(o, 0, 10).endsWith("%"),
              "a Monte Carlo history shows n, mean, σ, min, max and yield (mean " + cell(o, 0, 6).toStdString() + ", yield " + cell(o, 0, 10).toStdString() + "; " + ade->status().toStdString() + ")");
        check(md.contains("Monte Carlo over 8 samples (seeds 1 .. 8") && md.contains("σ    = √(Σ(x − mean)² / (n − 1))") &&
                  md.contains("yield = pass / (pass + fail)") && md.contains("variables    rval = agauss(1k,100,1)"),
              "its derivation: the samples and seeds, the parameters, each statistic's formula and value\n" + md.toStdString());
        // High sigma: vout, half of 1 V, leaves 0.4 .. 0.6 when rval, 1k with a spread of 100, is under 667 (3.33 sigma) or past 1.5k (5)
        {
            o->setCurrentCell(-1, -1);
            check(!ade->highSigma() && ade->status().contains("select an output"), "High Sigma with no output selected says to select one");
            o->setCurrentCell(0, 1);
            const bool started = ade->highSigma();
            auto* pane = ade->findChild<QPlainTextEdit*>();
            t.restart();
            while (!ade->status().contains(": done") && t.elapsed() < 400000) qapp.processEvents(QEventLoop::AllEvents, 50);  // (some 3,000 simulations: a minute and more on two cores)
            static const QRegularExpression sigma("or ([0-9.]+) sigma");
            const double s = sigma.match(pane->toPlainText()).captured(1).toDouble();
            check(started && std::abs(s - 3.333) < 0.06 && pane->toPlainText().contains("RVAL"), "High Sigma on the selected output: " + pane->toPlainText().toStdString() + " [" + ade->status().toStdString() + "]");
        }
        // Assembler: the summary of the corners run, a run plan, comparing with the first run
        ade->select("Interactive.1");
        QTableWidget* sum = ade->summary();
        check(sum->rowCount() == 1 && cell(sum, 0, 1) == "vout" && cell(sum, 0, 6) == "1 / 2" && cell(sum, 0, 7).contains("rval=3k") &&
                  cell(sum, 0, 8) == "-150m" && sum->item(0, 8)->toolTip().contains("margin = 0.6 - 750m"),
              "the Summary: vout passes 1 of 2, its worst point rval=3k, 150m past its max, and the derivation (" + cell(sum, 0, 7).toStdString() + ")");
        const int before = (int)ade->histories().size();
        ade->runPlan();
        t.restart();
        while (ade->running() && t.elapsed() < 60000) qapp.processEvents(QEventLoop::AllEvents, 50);
        check(ade->histories().size() == before + 2 && ade->yield().startsWith("Yield"),
              "Run Plan runs corners, then Monte Carlo, and the Summary shows the yield (" + ade->yield().toStdString() + ")");
        ade->select(ade->histories()[before]);
        ade->compareWith("Interactive.1");
        QTableWidget* cmp = ade->comparison();
        // the first run swept rval 1k, 3k; the plan ran rval 1k (the sweep was undone): one point in common, unchanged
        check(cmp->rowCount() == 1 && cell(cmp, 0, 0).contains("rval=1k") && cell(cmp, 0, 4) == "0",
              "Compare: the plan's corners run against the first, the point they share unchanged");

        // a new simulation starts with one test, written only once it is run; a cell with nothing drawn says so
        must("view_create", {{"library", "l"}, {"cell", "div"}, {"view", "fresh"}, {"type", "maestro"}});
        const QJsonObject fresh{{"library", "l"}, {"cell", "div"}, {"view", "fresh"}};
        must("editor_open", fresh);
        app::AdeExplorer* f = ciw.explorer("l", "div", "fresh");
        check(f && cell(f->tests(), 0, 1) == "div" && cell(f->tests(), 0, 2) == "l/div/schematic" && cell(f->tests(), 0, 3) == "op" &&
                  must("ade_setup_get", fresh).toObject().isEmpty(),
              "a new simulation holds one test named as the cell, its schematic and an operating point; nothing is written yet");
        f->variables()->item(0, 0)->setText("rval");
        f->variables()->item(0, 1)->setText("1k");
        f->run();
        t.restart();
        while (f->running() && t.elapsed() < 60000) qapp.processEvents(QEventLoop::AllEvents, 50);
        check(must("ade_setup_get", fresh).toObject()["tests"].toArray().size() == 1 && f->histories().size() == 1, "running it writes it: " + f->status().toStdString());
        f->tests()->item(0, 0)->setCheckState(Qt::Unchecked);
        f->run();
        QLabel* said = nullptr;
        for (auto* l : f->findChildren<QLabel*>())
            if (l->accessibleName() == "Setup notice") said = l;
        check(said && said->text().contains("tick the On box"), "Run with nothing to run says what to do: " + (said ? said->text().toStdString() : ""));
        // a run that fails says why in plain words, with a button for the setting to try
        must("cell_prop_set", {{"library", "l"}, {"cell", "res"}, {"key", "params"}, {"value", QJsonObject{{"r", "1k"}}}});
        must("cell_create", {{"library", "l"}, {"cell", "loop"}});
        must("view_create", {{"library", "l"}, {"cell", "loop"}, {"view", "schematic"}, {"type", "schematic"}});
        must("instance_add", {{"library", "l"}, {"cell", "loop"}, {"view", "schematic"}, {"master_library", "l"}, {"master_cell", "res"}, {"name", "R0"}, {"x", 0}, {"y", 0}});
        for (auto [net, y] : {std::pair{"a", 100}, std::pair{"gnd!", -100}})
            must("label_add", {{"library", "l"}, {"cell", "loop"}, {"view", "schematic"}, {"name", net}, {"x", 0}, {"y", y}});
        must("view_create", {{"library", "l"}, {"cell", "loop"}, {"view", "ade"}, {"type", "maestro"}});
        must("editor_open", {{"library", "l"}, {"cell", "loop"}, {"view", "ade"}});
        app::AdeExplorer* h = ciw.explorer("l", "loop", "ade");
        h->run();
        t.restart();
        while (h->running() && t.elapsed() < 60000) qapp.processEvents(QEventLoop::AllEvents, 50);
        const auto lines = [&](const char* name) {
            QStringList out;
            for (auto* l : h->findChildren<QLabel*>())
                if (l->accessibleName() == name && !l->isHidden()) out << l->text();
            return out.join(" | ");
        };
        check(lines("hint").contains("One thing only on: a") && lines("failure").isEmpty(),
              "a node on one terminal is said after the run: " + (lines("failure") + lines("hint")).toStdString() + h->status().toStdString());

        must("instance_add", {{"library", "l"}, {"cell", "loop"}, {"view", "schematic"}, {"master_library", "l"}, {"master_cell", "vdc"}, {"name", "V0"}, {"x", 1000}, {"y", 0}});
        must("instance_add", {{"library", "l"}, {"cell", "loop"}, {"view", "schematic"}, {"master_library", "l"}, {"master_cell", "vdc"}, {"name", "V1"}, {"x", 2000}, {"y", 0}});
        for (int x : {1000, 2000})
            for (auto [net, y] : {std::pair{"a", 100}, std::pair{"gnd!", -100}})
                must("label_add", {{"library", "l"}, {"cell", "loop"}, {"view", "schematic"}, {"name", net}, {"x", x}, {"y", y}});
        h->run();
        t.restart();
        while (h->running() && t.elapsed() < 60000) qapp.processEvents(QEventLoop::AllEvents, 50);
        check(lines("failure").contains("Singular matrix", Qt::CaseInsensitive) && lines("hint").contains("Voltage sources in a loop"),
              "a failed run says what and why: " + (lines("failure") + " / " + lines("hint")).toStdString());

        must("cell_create", {{"library", "l"}, {"cell", "none"}});
        must("view_create", {{"library", "l"}, {"cell", "none"}, {"view", "ade"}, {"type", "maestro"}});
        must("editor_open", {{"library", "l"}, {"cell", "none"}, {"view", "ade"}});
        app::AdeExplorer* n = ciw.explorer("l", "none", "ade");
        said = nullptr;
        for (auto* l : n->findChildren<QLabel*>())
            if (l->accessibleName() == "Setup notice") said = l;
        check(said && said->text().contains("has no schematic"), "a cell with no schematic says so");
        // a row typed cell by cell stays until it is whole, through other edits; then it is saved
        ade->tests()->item(1, 1)->setText("dc");
        ade->variables()->item(0, 1)->setText("2k");
        auto* notice = [&] {
            for (auto* l : ade->findChildren<QLabel*>())
                if (l->accessibleName() == "Setup notice") return l;
            return static_cast<QLabel*>(nullptr);
        }();
        check(setup()["variables"].toObject()["rval"] == "2k" && setup()["tests"].toArray().size() == 1 && cell(ade->tests(), 1, 1) == "dc" && ade->tests()->rowCount() == 3 &&
                  notice && notice->text().contains("needs a design") && notice->text().contains("an analysis"),
              "a test with only its name stays, marked with what it lacks: " + (notice ? notice->text().toStdString() : ""));
        ade->outputs()->item(1, 1)->setText("vin");
        check(cell(ade->outputs(), 1, 1) == "vin" && cell(ade->outputs(), 1, 0) == "op" && ade->outputs()->item(1, 1)->toolTip().contains("needs an expression"),
              "an output named first stays, on the only test there is");
        ade->outputs()->item(1, 2)->setText("VOP(in)");
        ade->tests()->item(1, 2)->setText("l/div/schematic");
        ade->tests()->item(1, 3)->setText("op");
        check(setup()["tests"].toArray().size() == 2 && setup()["outputs"].toArray().size() == 2 && ade->status() == "Setup saved" && ade->tests()->item(1, 1)->toolTip().isEmpty(),
              "whole, both are saved: " + ade->status().toStdString());
        ade->tests()->item(0, 1)->setText("first");
        check(setup()["outputs"].toArray()[0].toObject()["test"] == "first", "a test renamed takes its outputs with it");
        ade->tests()->item(0, 1)->setText("op");
        ade->tests()->item(1, 1)->setText("");
        check(setup()["tests"].toArray().size() == 1, "a cleared name removes a test");
        ade->outputs()->item(1, 1)->setText("");
        check(setup()["outputs"].toArray().size() == 1, "and an output");

        // a design is picked from a list, an output from the design's nets and parts
        {
            const auto offered = [&](QTableWidget* t, int row, int col) {
                auto* delegate = qobject_cast<QStyledItemDelegate*>(t->itemDelegate());
                QWidget* w = delegate->createEditor(t, {}, t->model()->index(row, col));
                QStringList out;
                if (auto* box = qobject_cast<QComboBox*>(w))
                    for (int k = 0; k < box->count(); ++k) out << box->itemText(k);
                delete w;
                return out;
            };
            check(offered(ade->tests(), 0, 2).contains("l/div/schematic"), "a test's design is offered");
            const QStringList e = offered(ade->outputs(), 0, 2);
            check(e.contains("VOP(out)") && e.contains("IOP(V0)") && e.contains("VOP(out)  at R1.PLUS"), "an output's expression: nets, source currents, terminals: " + e.join(", ").toStdString());
            std::ofstream(dir / "m.lib") << ".lib tt\n.endl tt\n.lib ss\n.endl ss\n";
            ade->tests()->item(0, 4)->setText("m.lib:tt");
            const QStringList m = offered(ade->tests(), 0, 4);
            check(m == QStringList{"m.lib:tt", "m.lib:ss"}, "a model file's corner sections are offered: " + m.join(", ").toStdString());
        }

    }
    fs::remove_all(dir);
    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
