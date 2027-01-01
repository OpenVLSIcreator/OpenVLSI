#include "app/waveform_viewer.h"
#include "app/calculator_panel.h"
#include "app/direct_plot.h"
#include "app/editor_items.h"
#include "app/ui_commands.h"

#include "sim/calc.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStatusBar>
#include <QSvgGenerator>
#include <QTableWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

namespace app {

namespace {
[[noreturn]] void refuse(const QString& why) { throw std::runtime_error(why.toStdString()); }

// The categorical colours, in their fixed order, for a light and a dark ground (checked for colour-blind separation)
const char* const kLight[] = {"#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"};
const char* const kDark[] = {"#338ced", "#e76624", "#00a888", "#d28e05", "#e24d8b", "#0aac23", "#9887ef", "#eb6263"};
constexpr int kColors = 8;
constexpr int kTableRows = 2000;

QString number(std::complex<double> v) {
    if (v.imag() == 0) return si(v.real(), 6);
    return si(v.real(), 6) + (v.imag() < 0 ? " - j" : " + j") + si(std::abs(v.imag()), 6);
}
QString full(double v) { return QString::number(v, 'g', 12); }

QTableWidget* grid(QWidget* parent, const QStringList& headers) {
    auto* t = new QTableWidget(0, (int)headers.size(), parent);
    t->setHorizontalHeaderLabels(headers);
    t->horizontalHeader()->setStretchLastSection(true);
    t->verticalHeader()->hide();
    return t;
}

// The access function a result's vector is read by; "" for the scale and what the calculator does not read
QString accessOf(const QString& plot, const QString& vector) {
    static const std::map<QString, std::pair<QString, QString>> byPlot = {
        {"Transient Analysis", {"VT", "IT"}}, {"AC Analysis", {"VF", "IF"}}, {"DC transfer characteristic", {"VDC", "IDC"}}, {"Operating Point", {"VOP", "IOP"}},
        {"Periodic Steady State", {"VPSS", "IPSS"}}, {"PSS Harmonics", {"VH", "IH"}}, {"HB Spectrum", {"VHB", "IHB"}}, {"HB Time", {"VHBT", "IHBT"}}};
    static const QRegularExpression net(R"(^([vi])\((.+)\)$)", QRegularExpression::CaseInsensitiveOption), port(R"(^([syz])_(\d+)_(\d+)$)");
    const auto m = net.match(vector);
    if (plot == "Noise Spectral Density Curves") return vector.startsWith("onoise") ? "VN(out)" : vector.startsWith("inoise") ? "VN(in)" : "";
    if (plot == "Integrated Noise") return vector.contains("onoise") ? "VNTOT(out)" : vector.contains("inoise") ? "VNTOT(in)" : "";
    if (plot == "Periodic Noise") return vector == "onoise_spectrum" ? "VPN(out)" : "";
    if (plot == "Stability Analysis") return vector == "loopgain" ? "STB(loopgain)" : "";
    if (plot == "SP Analysis") {
        const auto s = port.match(vector);
        return s.hasMatch() ? QString("%1P(%2, %3)").arg(s.captured(1).toUpper(), s.captured(2), s.captured(3)) : "";
    }
    if (!m.hasMatch()) return {};
    const bool voltage = m.captured(1).toLower() == "v";
    if (plot.startsWith("PAC Sideband ")) return QString("%1(%2, %3)").arg(voltage ? "VPAC" : "IPAC", m.captured(2), plot.mid(13));
    const auto it = byPlot.find(plot);
    return it == byPlot.end() ? QString() : (voltage ? it->second.first : it->second.second) + "(" + m.captured(2) + ")";
}
}  // namespace

WaveformViewer::WaveformViewer(Session& session, const QString& run, QWidget* parent)
    : QMainWindow(parent, Qt::Window), session_(session), plot_(new Plot(this)), list_(new QListWidget(this)),
      readout_(grid(this, {"Trace", "A", "B", "B − A"})), markerTable_(grid(this, {"Name", "Kind", "Trace", "X", "Y", "dX", "dY", "Slope", "Note"})),
      valueTable_(grid(this, {})), panels_(new QTabWidget(this)), filter_(new QLineEdit(this)), tree_(new QTreeWidget(this)), calc_(new QLineEdit(this)),
      status_(new QLabel(this)), derivation_(new QPlainTextEdit(this)) {
    plot_->setHint("Double-click a signal on the left to plot it");
    namespace fs = std::filesystem;
    setAttribute(Qt::WA_DeleteOnClose);
    runs_.push_back({run, QFileInfo(run).fileName(), sim::readRaw((fs::path(run.toStdString()) / "out.raw").string())});
    std::ifstream deck(fs::path(run.toStdString()) / "input.cir");  // its title: "* lib/cell/view (OpenVLSI)"
    std::string title;
    std::getline(deck, title);
    static const QRegularExpression top(R"(^\* (\S+/\S+/\S+) \(OpenVLSI\)$)");
    if (const auto m = top.match(QString::fromStdString(title)); m.hasMatch()) design_ = m.captured(1);
    setWindowTitle("Waveforms: " + (design_.isEmpty() ? QString() : design_ + " ") + label());

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->addWidget(plot_, 1);
    auto* calcRow = new QHBoxLayout;
    calcRow->addWidget(new QLabel("Calculator", this));
    calc_->setPlaceholderText("riseTime(VT(out)), dB20(VF(out)), bandwidth(VF(out)), fft(VT(out)), ...");
    calc_->setAccessibleName("Expression");
    calcRow->addWidget(calc_, 1);
    layout->addLayout(calcRow);
    searchBar_ = new WaveSearchBar(this);
    layout->addWidget(searchBar_);
    familyPanel_ = new FamilyPanel(this);
    derivation_->setReadOnly(true);
    derivation_->setFont(QFont("Menlo"));
    derivation_->setPlaceholderText("The calculator's steps: each vector read, each function and how it got its value.");
    panels_->addTab(readout_, "Cursors");
    panels_->addTab(markerTable_, "Markers");
    panels_->addTab(valueTable_, "Table");
    panels_->addTab(derivation_, "Steps");
    panels_->addTab(familyPanel_, "Families");
    panels_->setMaximumHeight(180);
    layout->addWidget(panels_);
    setCentralWidget(central);

    auto* traces = new QDockWidget("Traces", this);
    list_->setMinimumHeight(88);
    list_->setMaximumHeight(160);
    traces->setWidget(list_);
    traces->setFeatures(QDockWidget::NoDockWidgetFeatures);
    addDockWidget(Qt::LeftDockWidgetArea, traces);
    auto* results = new QDockWidget("Results", this);
    auto* side = new QWidget(results);
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(0, 0, 0, 0);
    filter_->setPlaceholderText("Filter signals");
    filter_->setAccessibleName("Signal filter");
    filter_->setClearButtonEnabled(true);
    tree_->setHeaderHidden(true);
    tree_->setAccessibleName("Results");
    tree_->setToolTip("Double-click plots a signal; drag it into a strip");
    column->addWidget(filter_);
    column->addWidget(tree_, 1);
    side->setMaximumWidth(260);
    results->setWidget(side);
    results->setFeatures(QDockWidget::NoDockWidgetFeatures);
    addDockWidget(Qt::LeftDockWidgetArea, results);
    statusBar()->addWidget(status_, 1);
    buildCalculator();
    buildMenus();
    fillTree();

    connect(calc_, &QLineEdit::returnPressed, this, [this] { calculate(calc_->text()); });
    connect(searchBar_, &WaveSearchBar::searchRequested, this, [this] {
        report([&] { runSearch(searchModeName(searchBar_->mode()), searchBar_->queryText(), searchBar_->toleranceEdit()->text().trimmed().isEmpty() ? 0.0 : searchBar_->parseTolerance(), list_->currentRow()); });
    });
    connect(searchBar_, &WaveSearchBar::prevRequested, this, [this] { stepSearchHit(-1); });
    connect(searchBar_, &WaveSearchBar::nextRequested, this, [this] { stepSearchHit(1); });
    connect(searchBar_, &WaveSearchBar::markAllRequested, this, [this] { markAllSearchHits(); });
    connect(searchBar_, &WaveSearchBar::snapToggled, this, [this](bool on) { setSnapEnabled(on, list_->currentRow()); });
    connect(searchBar_, &WaveSearchBar::stepRequested, this, [this](int dir) {
        report([&] { stepCursor(dir, searchBar_->parseDelta()); });
    });
    connect(familyPanel_, &FamilyPanel::layoutChanged, this, &WaveformViewer::applyFamilyLayout);
    connect(plot_, &Plot::cursorsChanged, this, &WaveformViewer::updateReadout);
    connect(plot_, &Plot::markersChanged, this, &WaveformViewer::fillMarkers);
    connect(plot_, &Plot::traceMoved, this, [this](int k, int strip) { report([&] { moveTrace(k, strip); }); });
    connect(plot_, &Plot::traceClicked, this, [this](int k) {
        if (picking()) insert(traces_[(size_t)k].expression);
        list_->setCurrentRow(k);
    });
    connect(filter_, &QLineEdit::textChanged, this, [this](const QString& t) { filter(t); });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* i) {
        const QString e = i->data(0, Qt::UserRole).toString();
        if (e.isEmpty()) return;
        const int from = i->data(0, Qt::UserRole + 1).toInt();
        QString error;
        if (!add(e, &error, from) && error.contains("is a number")) {
            try { status_->setText(e + " = " + number(sim::evaluate(e.toStdString(), sim::resultsLookup(runs_[(size_t)from].results)).y[0])); } catch (const std::exception&) {}
        }
    });
    tree_->viewport()->installEventFilter(this);
    list_->viewport()->installEventFilter(this);
    connect(markerTable_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* i) {  // a name typed over
        if (i->column() != 0) return;
        const QString was = i->data(Qt::UserRole).toString();
        if (was == i->text()) return;
        report([&] {
            const Marker* m = plot_->marker(was);
            if (!m) return;
            Marker to = *m;
            to.name = i->text().trimmed();
            plot_->changeMarker(was, to);
        });
        fillMarkers();
    });
    connect(list_, &QListWidget::currentRowChanged, this, [this](int k) {
        if (crossProbing_ || k < 0 || k >= (int)traces_.size() || design_.isEmpty()) return;
        // a trace of one net cross-probes: highlights the net in schematic and open layout
        static const QRegularExpression net(R"re((VT|VF|VDC|VOP)\(\s*"?([^")\s]+)"?\s*\))re");
        const auto m = net.match(traces_[(size_t)k].expression);
        if (!m.hasMatch()) return;
        const QStringList d = design_.split('/');
        if (d.size() < 2) return;
        crossProbing_ = true;
        const cmd::Result r = session_.call("cross_probe", {{"library", d[0]}, {"cell", d[1]}, {"schematic_view", d.size() > 2 ? d[2] : QString("schematic")}, {"net", m.captured(2)}, {"open", false}});
        crossProbing_ = false;
        status_->setText(r.ok ? "Selected " + m.captured(2) + " in " + design_ + " (cross-probed)" : "✗ " + r.error);
    });
    redraw(true);
    resize(1100, 700);
}

void WaveformViewer::report(const std::function<void()>& work) {
    try {
        work();
    } catch (const std::exception& e) {
        status_->setText("✗ " + QString::fromUtf8(e.what()));
    }
}

bool WaveformViewer::selectNetTrace(const QString& net) {
    if (net.isEmpty()) return false;
    static const QRegularExpression re(R"re((VT|VF|VDC|VOP)\(\s*"?([^")\s]+)"?\s*\))re");
    for (size_t k = 0; k < traces_.size(); ++k) {
        const auto m = re.match(traces_[k].expression);
        if (m.hasMatch() && m.captured(2).compare(net, Qt::CaseInsensitive) == 0) {
            crossProbing_ = true;
            list_->setCurrentRow(int(k));
            crossProbing_ = false;
            status_->setText("Cross-probed trace " + traces_[k].expression);
            return true;
        }
    }
    return false;
}

// ---- menus and dialogs

void WaveformViewer::buildMenus() {
    QToolBar* bar = addToolBar("Waveforms");
    QMenu* wave = menuBar()->addMenu("Waveform");
    QMenu* marker = menuBar()->addMenu("Marker");
    QMenu* axes = menuBar()->addMenu("Axes");
    const auto item = [this](QMenu* menu, const QString& text, const QKeySequence& key, const char* command, std::function<void()> run) {
        return addItem(this, menu, text, key, command, 0, std::move(run));
    };
    // a form of a few lines; false when it was cancelled
    const auto ask = [this](const QString& title, std::vector<std::pair<QString, QLineEdit*>>& fields) {
        QDialog d(this);
        d.setWindowTitle(title);
        auto* form = new QFormLayout(&d);
        for (auto& [label, field] : fields) {
            field->setParent(&d);
            field->setAccessibleName(label);
            form->addRow(label, field);
        }
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        const bool ok = d.exec() == QDialog::Accepted;
        for (auto& [label, field] : fields) field->setParent(nullptr);  // the caller reads and deletes them
        return ok;
    };

    bar->addAction(item(wave, "Remove Trace", QKeySequence(Qt::Key_Delete), "waveform_remove", [this] { removeTrace(list_->currentRow()); }));
    bar->addAction(item(wave, "Clear", {}, "waveform_clear", [this] { clear(); }));
    bar->addAction(item(wave, "Fit", QKeySequence("F"), "waveform_fit", [this] { plot_->remember(), plot_->fit(); }));
    smith_ = item(wave, "Smith Chart", {}, "waveform_smith", [this] { setSmith(smith_->isChecked()); });
    smith_->setCheckable(true);
    bar->addAction(smith_);
    calculator_ = item(wave, "Calculator", QKeySequence("C"), "waveform_calculator", [this] { showCalculator(calculator_->isChecked()); });
    calculator_->setCheckable(true);
    bar->addAction(calculator_);
    bar->addAction(item(wave, "Direct Plot…", QKeySequence("Shift+P"), "ui_direct_plot", [this] {
        auto* dlg = new DirectPlotDialog(this);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        DirectPlotContext ctx;
        if (!runs_.empty()) {
            for (const sim::Plot& p : runs_[0].results) {
                const QString pn = QString::fromStdString(p.name).toLower();
                if (pn.contains("transient")) ctx.availableAnalyses.append("tran");
                else if (pn.contains("ac analysis")) ctx.availableAnalyses.append("ac");
                else if (pn.contains("operating point")) ctx.availableAnalyses.append("op");
                else if (pn.contains("dc transfer")) ctx.availableAnalyses.append("dc");
                else if (pn.contains("stability")) ctx.availableAnalyses.append("stb");
                else if (pn.contains("sp analysis")) ctx.availableAnalyses.append("sp");
                else if (pn.contains("noise spectral")) ctx.availableAnalyses.append("noise");
                else if (pn.contains("pole-zero")) ctx.availableAnalyses.append("pz");
                else if (pn.contains("periodic steady")) ctx.availableAnalyses.append("pss");
                else if (pn.contains("pac sideband")) ctx.availableAnalyses.append("pac");
                else if (pn.contains("periodic noise")) ctx.availableAnalyses.append("pnoise");
                else if (pn.contains("hb spectrum")) ctx.availableAnalyses.append("hb");
                for (const std::string& vec : p.vectors) {
                    const QString v = QString::fromStdString(vec);
                    if (v.startsWith("v(") && v.endsWith(")")) ctx.nodes.append(v.mid(2, v.size() - 3));
                    else if (v.startsWith("i(") && v.endsWith(")")) ctx.sources.append(v.mid(2, v.size() - 3));
                }
            }
            ctx.availableAnalyses.removeDuplicates();
            ctx.nodes.removeDuplicates();
            ctx.sources.removeDuplicates();
        }
        dlg->panel()->setContext(ctx);
        connect(dlg->panel(), &DirectPlotPanel::plotRequested, this, [this](const QString& expr, DirectPlotMode mode, const DirectPlotRequest&) {
            if (mode == DirectPlotMode::Replace) clear();
            QString err;
            if (!add(expr, &err)) status_->setText("✗ " + err);
        });
        connect(dlg->panel(), &DirectPlotPanel::addOutputRequested, this, [this](const QString& nm, const QString& expr, const DirectPlotRequest&) {
            const QStringList parts = design_.split('/');
            if (parts.size() != 3) return (void)status_->setText("✗ no ADE design associated with this run");
            const cmd::Result r = session_.call("calc_output", {{"library", parts[0]}, {"cell", parts[1]}, {"view", "ade"}, {"test", ""}, {"name", nm}, {"expression", expr}});
            status_->setText(r.ok ? "Output " + nm + " added" : "✗ " + r.error);
        });
        dlg->show();
    }));
    bar->addAction(item(wave, "Full Calculator…", QKeySequence("Shift+K"), "ui_calculator", [this] {
        auto* dlg = new CalculatorDialog(this);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        if (!runs_.empty()) dlg->panel()->setPlots(runs_[0].results, label());
        connect(dlg->panel(), &CalculatorPanel::plotRequested, this, [this](const QString& expr) {
            QString err;
            if (!add(expr, &err)) status_->setText("✗ " + err);
        });
        connect(dlg->panel(), &CalculatorPanel::addOutputRequested, this, [this](const QString& nm, const QString& expr) {
            const QStringList parts = design_.split('/');
            if (parts.size() != 3) return (void)status_->setText("✗ no ADE design associated with this run");
            const cmd::Result r = session_.call("calc_output", {{"library", parts[0]}, {"cell", parts[1]}, {"view", "ade"}, {"test", ""}, {"name", nm}, {"expression", expr}});
            status_->setText(r.ok ? "Output " + nm + " added" : "✗ " + r.error);
        });
        dlg->show();
    }));
    wave->addSeparator();
    item(wave, "Overlay Another Run…", {}, "waveform_run_add", [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "A run's directory", QFileInfo(run()).absolutePath());
        if (!dir.isEmpty()) report([&] { addRun(dir, true); });
    });
    item(wave, "Export…", {}, "waveform_export", [this] {
        const QString file = QFileDialog::getSaveFileName(this, "Export the plot", run() + "/plot.csv", "Table (*.csv);;Picture (*.png);;Drawing (*.svg)");
        if (!file.isEmpty()) report([&] { exportTo(file), status_->setText("Wrote " + file); });
    });
    item(wave, "Save Plot Setup…", QKeySequence("Ctrl+Shift+S"), "waveform_setup_save", [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, "Save Plot Setup", "Name", QLineEdit::Normal, "plot", &ok);
        if (ok) report([&] { setupSave(name); });
    });
    item(wave, "Open Plot Setup…", QKeySequence("Ctrl+Shift+O"), "waveform_setup_load", [this] {
        if (setups().isEmpty()) return (void)status_->setText("✗ this run has no saved plot setup (Waveform > Save Plot Setup)");
        bool ok = false;
        const QString name = QInputDialog::getItem(this, "Open Plot Setup", "Setup", setups(), 0, false, &ok);
        if (ok) report([&] { setupLoad(name); });
    });

    item(marker, "Point Marker", QKeySequence("M"), "waveform_marker_add", [this] { markerHere("point"); });
    item(marker, "Vertical Marker", QKeySequence("V"), "waveform_marker_add", [this] { markerHere("vertical"); });
    item(marker, "Horizontal Marker", QKeySequence("H"), "waveform_marker_add", [this] { markerHere("horizontal"); });
    item(marker, "Delta Marker (A to B)", QKeySequence("D"), "waveform_marker_add", [this] { markerHere("delta"); });
    item(marker, "Circular Marker…", QKeySequence("Shift+C"), "waveform_marker_add", [this] { openMarkerDialog(MarkerKind::Circular); });
    item(marker, "AB Delta Marker…", QKeySequence("A"), "waveform_marker_add", [this] { openMarkerDialog(MarkerKind::AbDelta); });
    item(marker, "New Marker…", {}, "waveform_marker_add", [this] { openMarkerDialog(MarkerKind::Point); });
    item(marker, "Edge Marker…", {}, "waveform_marker_add", [this, ask] {
        std::vector<std::pair<QString, QLineEdit*>> f{{"Level", new QLineEdit}, {"Which crossing", new QLineEdit("1")}, {"Edge (rising, falling, either)", new QLineEdit("either")}};
        const bool ok = ask("Edge Marker", f);
        if (ok)
            report([&] {
                const int n = f[1].second->text().toInt();
                const QString edge = f[2].second->text().trimmed();
                if (edge != "rising" && edge != "falling" && edge != "either") refuse("the edge is rising, falling or either");
                plot_->addMarker({"", "edge", traceForMarker(), 0, 0, sim::siNumber(f[0].second->text().toStdString()), n, 0, 0, edge});
            });
        for (auto& [l, field] : f) delete field;
    });
    item(marker, "Specification Marker…", {}, "waveform_marker_add", [this, ask] {
        std::vector<std::pair<QString, QLineEdit*>> f{{"Limit", new QLineEdit}, {"The trace must be (max: under it, min: over it)", new QLineEdit("max")}};
        const bool ok = ask("Specification Marker", f);
        if (ok)
            report([&] {
                const QString sense = f[1].second->text().trimmed();
                if (sense != "max" && sense != "min") refuse("max (the trace stays under the limit) or min (over it)");
                plot_->addMarker({"", "spec", traceForMarker(), 0, 0, sim::siNumber(f[0].second->text().toStdString()), 1, 0, 0, "either", sense});
            });
        for (auto& [l, field] : f) delete field;
    });
    item(marker, "Delete Markers", {}, "waveform_marker_remove", [this] {
        const int row = markerTable_->currentRow();
        plot_->removeMarker(panels_->currentWidget() == markerTable_ && row >= 0 ? markerTable_->item(row, 0)->text() : QString());
    });

    item(axes, "Split Strips", {}, "waveform_strips", [this] { splitStrips(true); });
    item(axes, "Join Strips", {}, "waveform_strips", [this] { splitStrips(false); });
    logX_ = item(axes, "Log X Axis", {}, "waveform_log", [this] { report([&] { setLog(logX_->isChecked(), plot_->logY()); }); });
    logY_ = item(axes, "Log Y Axis", {}, "waveform_log", [this] { report([&] { setLog(plot_->logX(), logY_->isChecked()); }); });
    logX_->setCheckable(true), logY_->setCheckable(true);
    item(axes, "Set Limits…", QKeySequence("L"), "waveform_limits", [this, ask] {
        const int strip = plot_->mouse() ? plot_->stripAt(*plot_->mouse()) : 0;
        const auto x = plot_->xRange(), y = plot_->yRange(strip, 0);
        std::vector<std::pair<QString, QLineEdit*>> f{{"X from", new QLineEdit(full(x.first))}, {"X to", new QLineEdit(full(x.second))},
                                                      {"Y from", new QLineEdit(full(y.first))}, {"Y to", new QLineEdit(full(y.second))}};
        const bool ok = ask("Limits of strip " + QString::number(strip + 1), f);
        if (ok)
            report([&] {
                double v[4];
                for (int k = 0; k < 4; ++k) v[k] = sim::siNumber(f[(size_t)k].second->text().trimmed().toStdString());
                if (!(v[0] < v[1]) || !(v[2] < v[3])) refuse("the lower limit must be under the upper one");
                plot_->remember();
                plot_->setXRange(v[0], v[1]);
                plot_->setYRange(strip, 0, v[2], v[3]);
            });
        for (auto& [l, field] : f) delete field;
    });
    bar->addAction(item(axes, "Undo Zoom", QKeySequence("Shift+Z"), "waveform_zoom_undo", [this] {
        if (!plot_->undoZoom()) status_->setText("✗ no zoom to undo");
    }));
    against_ = item(axes, "Plot Against Selected", {}, "waveform_xy", [this] {
        report([&] { setXY(against_->isChecked() ? traceForMarker() : -1); });
        against_->setChecked(xyTrace_.has_value());
    });
    against_->setCheckable(true);
}

void WaveformViewer::buildCalculator() {
    calcDock_ = new QDockWidget("Calculator", this);
    auto* side = new QWidget(calcDock_);
    auto* column = new QVBoxLayout(side);
    functions_ = new QTreeWidget(side);
    functions_->setHeaderHidden(true);
    functions_->setAccessibleName("Functions");
    std::map<QString, QTreeWidgetItem*> groups;
    for (const sim::Function& f : sim::functions()) {
        QTreeWidgetItem*& group = groups[f.group];
        if (!group) group = new QTreeWidgetItem(functions_, {QString(f.group)});
        auto* item = new QTreeWidgetItem(group, {QString(f.name)});
        item->setData(0, Qt::UserRole, QString("%1(%2)\n%3").arg(f.name, f.args, f.sentence));
    }
    sentence_ = new QLabel("Choose a function to see what it does; double-click puts it in the expression.", side);
    sentence_->setWordWrap(true);
    sentence_->setAccessibleName("Function");
    sentence_->setMinimumHeight(64);
    history_ = new QListWidget(side);
    history_->setAccessibleName("Last values");
    history_->setMaximumHeight(120);
    auto* evaluateIt = new QPushButton("Evaluate", side);
    auto* output = new QPushButton("To ADE Output…", side);
    column->addWidget(new QLabel("Functions", side));
    column->addWidget(functions_, 1);
    column->addWidget(sentence_);
    column->addWidget(new QLabel("Last values", side));
    column->addWidget(history_);
    column->addWidget(evaluateIt);
    column->addWidget(output);
    side->setMaximumWidth(280);
    calcDock_->setWidget(side);
    calcDock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
    addDockWidget(Qt::RightDockWidgetArea, calcDock_);
    calcDock_->hide();
    bindActions(this, {{"Evaluate", "waveform_calculate"}, {"To ADE Output…", "calc_output"}});

    connect(functions_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) {
        if (i && i->parent()) sentence_->setText(i->data(0, Qt::UserRole).toString());
    });
    connect(functions_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* i) {
        if (i->parent()) insert(i->text(0) + "("), calc_->setFocus();
    });
    connect(history_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* i) { calc_->setText(i->data(Qt::UserRole).toString()); });
    connect(evaluateIt, &QPushButton::clicked, this, [this] { calculate(calc_->text()); });
    connect(output, &QPushButton::clicked, this, [this] {
        QDialog d(this);
        d.setWindowTitle("To ADE Output");
        auto* form = new QFormLayout(&d);
        const QStringList design = design_.split('/');
        auto field = [&](const QString& label, const QString& value) {
            auto* line = new QLineEdit(value, &d);
            line->setAccessibleName(label);
            form->addRow(label, line);
            return line;
        };
        auto* view = field("ADE view (library/cell/view)", design.size() == 3 ? design[0] + "/" + design[1] + "/ade" : QString());
        auto* test = field("Test", "");
        auto* name = field("Output name", "");
        auto* expression = field("Expression", calc_->text());
        auto* low = field("At least (optional)", "");
        auto* high = field("At most (optional)", "");
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        if (d.exec() != QDialog::Accepted) return;
        const QStringList at = view->text().split('/');
        if (at.size() != 3) return (void)status_->setText("✗ name the ADE view as library/cell/view");
        QJsonObject a{{"library", at[0]}, {"cell", at[1]}, {"view", at[2]}, {"test", test->text()}, {"name", name->text()}, {"expression", expression->text()}};
        if (!low->text().isEmpty()) a["min"] = low->text();
        if (!high->text().isEmpty()) a["max"] = high->text();
        const cmd::Result r = session_.call("calc_output", a);
        status_->setText(r.ok ? "Output " + name->text() + " set in " + view->text() : "✗ " + r.error);
    });
}

int WaveformViewer::traceForMarker() const {
    if (plot_->mouse()) {
        if (const int k = plot_->traceAt(*plot_->mouse()); k >= 0) return k;
    }
    if (list_->currentRow() >= 0) return list_->currentRow();
    if (traces_.size() == 1) return 0;
    refuse("choose a trace first (click it in the list, or point at it)");
}

void WaveformViewer::markerHere(const QString& kind) {
    report([&] {
        const auto at = plot_->underMouse() ? plot_->mouse() : std::nullopt;
        const auto a = plot_->cursor(0), b = plot_->cursor(1);
        Marker m;
        m.kind = kind;
        if (kind == "horizontal") {
            if (!at) refuse("point at the plot where the line is wanted");
            m.strip = plot_->stripAt(*at), m.y = plot_->yAt(m.strip, 0, at->y());
        } else if (kind == "delta") {
            if (!a || !b) refuse("place cursors A and B first (click, and shift-click)");
            m.trace = traceForMarker(), m.x = *a, m.x2 = *b;
        } else {
            if (!at && !a) refuse("point at the plot, or place cursor A first");
            m.x = at ? plot_->xAt(at->x()) : *a;
            if (kind == "point") m.trace = traceForMarker();
        }
        status_->setText("Marker " + plot_->addMarker(m));
    });
}

// ---- traces

QString WaveformViewer::label() const {
    const QFileInfo fi(run());
    const QString leaf = fi.fileName();
    bool numeric = !leaf.isEmpty();
    for (const QChar ch : leaf) numeric = numeric && ch.isDigit();
    if (!numeric) return leaf;
    const QString parent = fi.dir().dirName();
    if (!parent.isEmpty() && parent != "runs" && parent != "sim") return parent + " #" + leaf;
    if (!design_.isEmpty()) return design_.section('/', 1, 1) + " #" + leaf;
    return parent.isEmpty() ? leaf : parent + "/" + leaf;
}

QString WaveformViewer::status() const { return status_->text(); }

QString WaveformViewer::defaultAccess() const {
    // the first analysis the run has whose scale the plot already shows (any scale when it is empty); a sweep's
    // scale (v-sweep, i-sweep, temp) is the dc's
    struct A { const char *plot, *access, *scale; };
    static const A order[] = {{"Transient Analysis", "VT", "time"}, {"Periodic Steady State", "VPSS", "time"}, {"AC Analysis", "VF", "frequency"},
                              {"PSS Harmonics", "VH", "frequency"}, {"HB Time", "VHBT", "time"}, {"HB Spectrum", "VHB", "frequency"},
                              {"DC transfer characteristic", "VDC", ""}};
    const bool sweep = !scale_.isEmpty() && scale_ != "time" && scale_ != "frequency";
    for (const A& a : order)
        if (scale_.isEmpty() || scale_ == a.scale || (sweep && !*a.scale))
            for (const auto& p : runs_[0].results) if (p.name == a.plot) return a.access;
    return {};
}

void WaveformViewer::setSmith(bool on) {
    smith_->setChecked(on);
    plot_->setSmith(on);
    for (int k = 0; k < list_->count(); ++k) list_->item(k)->setText(on ? traces_[(size_t)k].expression : plot_->traces()[(size_t)k].name);
    status_->setText(on ? "Smith chart: the traces as reflections; the cursors read them, and the impedance over the port's" : "");
}

QStringList WaveformViewer::expressions() const {
    QStringList out;
    for (const auto& t : traces_) out << t.expression;
    return out;
}

WaveformViewer::Trace WaveformViewer::evaluate(const QString& expression, int run) const {
    const sim::Wave w = sim::evaluate(expression.toStdString(), sim::resultsLookup(runs_[(size_t)run].results));
    if (w.scalar()) refuse(expression + " is a number (" + number(w.y[0]) + "), not a waveform to plot");
    Trace t{expression, run, 0, {expression, {}, w.x, {}, w.y}};
    bool complex = false;
    for (const auto& v : w.y) complex = complex || v.imag() != 0;
    for (const auto& v : w.y) t.data.y.push_back(complex ? std::abs(v) : v.real());
    if (complex) t.data.name = "|" + expression + "|";  // a complex waveform plots its magnitude
    t.data.unit = QString::fromStdString(w.unit);
    t.scale = QString::fromStdString(w.scale);
    return t;
}

bool WaveformViewer::add(const QString& expression, QString* error, int run, int strip) {
    try {
        if (run < 0 || run >= (int)runs_.size()) refuse("no such run in this viewer");
        Trace t = evaluate(expression, run);
        const QString scale = t.scale;
        if (!scale_.isEmpty() && scale != scale_) refuse(expression + " is over " + scale + "; this plot shows " + scale_);
        if (strip < 0 || strip > plot_->strips() || (strip == plot_->strips() && traces_.empty())) refuse("no such strip");
        std::set<int> used;
        for (const Trace& other : traces_) used.insert(other.slot);
        while (used.count(t.slot)) ++t.slot;
        t.data.strip = strip;
        scale_ = scale;
        traces_.push_back(std::move(t));
        redraw(true);
        status_->setText("Plotted " + plot_->traces().back().name);
        return true;
    } catch (const std::exception& e) {
        status_->setText("✗ " + QString::fromUtf8(e.what()));
        if (error) *error = QString::fromUtf8(e.what());
        return false;
    }
}

void WaveformViewer::compactStrips() {
    std::set<int> used;
    for (const Trace& t : traces_) used.insert(t.data.strip);
    for (Trace& t : traces_) t.data.strip = (int)std::distance(used.begin(), used.find(t.data.strip));
}

bool WaveformViewer::removeTrace(int index) {
    if (index < 0 || index >= (int)traces_.size()) return false;
    traces_.erase(traces_.begin() + index);
    plot_->forgetTrace(index);
    compactStrips();
    if (traces_.empty()) scale_.clear(), xyTrace_.reset(), plot_->removeMarker("");
    redraw(true);
    return true;
}

void WaveformViewer::clear() {
    if (runs_.size() > 1) runs_.resize(1), fillTree();  // the runs laid over it go too
    traces_.clear();
    scale_.clear();
    xyTrace_.reset();
    plot_->removeMarker("");
    redraw(true);
}

void WaveformViewer::moveTrace(int index, int strip) {
    if (index < 0 || index >= (int)traces_.size()) refuse("no such trace");
    if (strip < 0 || strip > plot_->strips()) refuse("strips are 0 .. " + QString::number(plot_->strips() - 1) + ", or " + QString::number(plot_->strips()) + " for a new one");
    traces_[(size_t)index].data.strip = strip;
    compactStrips();
    redraw(false);
    status_->setText("Moved " + traces_[(size_t)index].expression + " to strip " + QString::number(traces_[(size_t)index].data.strip + 1));
}

void WaveformViewer::splitStrips(bool split) {
    for (size_t k = 0; k < traces_.size(); ++k) traces_[k].data.strip = split ? (int)k : 0;
    redraw(false);
}

void WaveformViewer::setLog(bool x, bool y) {
    plot_->setLog(x, y);
    logX_->setChecked(x), logY_->setChecked(y);
}

void WaveformViewer::setXY(int index) {
    if (index < 0) {
        if (!xyTrace_) return;
        traces_.insert(traces_.begin() + std::min(xyAt_, (int)traces_.size()), *xyTrace_);
        xyTrace_.reset();
    } else {
        if (xyTrace_) refuse("the plot is against " + xyTrace_->expression + " already");
        if (index >= (int)traces_.size()) refuse("no such trace");
        if (traces_.size() < 2) refuse("one signal against another needs two traces");
        xyTrace_ = traces_[(size_t)index];
        xyAt_ = index;
        plot_->removeMarker("");
        traces_.erase(traces_.begin() + index);
        compactStrips();
    }
    against_->setChecked(xyTrace_.has_value());
    redraw(true);
}

void WaveformViewer::addRun(const QString& dir, bool overlay) {
    namespace fs = std::filesystem;
    const QString path = QString::fromStdString(fs::weakly_canonical(dir.toStdString()).string());
    for (const Run& r : runs_)
        if (r.dir == path) refuse("that run is in the plot already");
    Run r{path, QFileInfo(path).fileName(), sim::readRaw((fs::path(path.toStdString()) / "out.raw").string())};
    for (int n = 2; std::any_of(runs_.begin(), runs_.end(), [&](const Run& o) { return o.label == r.label; }); ++n) r.label = QFileInfo(path).fileName() + " #" + QString::number(n);
    runs_.push_back(std::move(r));
    fillTree();
    if (overlay) {
        QStringList failed;
        const size_t before = traces_.size();
        for (size_t k = 0; k < before; ++k) {
            if (traces_[k].run != 0) continue;
            const QString e = traces_[k].expression;
            const int strip = traces_[k].data.strip;
            QString error;
            if (!add(e, &error, (int)runs_.size() - 1, strip)) failed << error;
        }
        if (!failed.isEmpty()) status_->setText("✗ " + failed.join("; "));
    }
    redraw(true);
}

QColor WaveformViewer::colorOf(size_t index) const {
    const bool dark = palette().base().color().lightness() < 128;
    const Trace& t = traces_[index];
    if (runs_.size() == 1) return QColor((dark ? kDark : kLight)[t.slot % kColors]);
    // several runs: a colour family a run, the traces of one told apart by lighter and darker steps of its hue
    int nth = 0;
    for (size_t k = 0; k < index; ++k) nth += traces_[k].run == t.run;
    const QColor hue((dark ? kDark : kLight)[t.run % kColors]);
    static const int step[] = {100, 145, 70, 175, 55};
    const int s = step[nth % 5];
    return s >= 100 ? hue.lighter(s) : hue.darker(10000 / s);
}

void WaveformViewer::openMarkerDialog(MarkerKind initialKind) {
    MarkerContext ctx;
    ctx.cursorA = plot_->cursor(0);
    ctx.cursorB = plot_->cursor(1);
    ctx.logX = plot_->logX();
    ctx.maxStrip = plot_->strips();
    MarkerCreateDialog dlg(plot_->traces(), ctx, this);
    dlg.setKind(initialKind);
    if (dlg.exec() != QDialog::Accepted) return;
    report([&] {
        const WaveMarker wm = dlg.marker();
        if (wm.kind == MarkerKind::Circular || wm.kind == MarkerKind::AbDelta) {
            const QString name = markerStore_.add(wm, plot_->traces(), ctx);
            status_->setText("Marker " + name);
            fillMarkers();
        } else {
            status_->setText("Marker " + plot_->addMarker(wm.toLegacyMarker()));
        }
    });
}

QJsonArray WaveformViewer::markerIntercepts() const {
    std::vector<WaveMarker> all;
    for (const Marker& m : plot_->markers()) all.push_back(WaveMarker::fromLegacyMarker(m));
    for (const WaveMarker& wm : markerStore_.markers()) all.push_back(wm);
    MarkerContext ctx;
    ctx.cursorA = plot_->cursor(0);
    ctx.cursorB = plot_->cursor(1);
    ctx.logX = plot_->logX();
    ctx.maxStrip = plot_->strips();
    QStringList warnings;
    return interceptsToJson(computeIntercepts(all, plot_->traces(), ctx, &warnings));
}

QJsonObject WaveformViewer::runSearch(const QString& modeText, const QString& queryText, double tolerance, int traceIndex) {
    const auto& ts = plot_->traces();
    if (ts.empty()) refuse("plot a trace before searching");
    if (traceIndex < 0) traceIndex = list_->currentRow() >= 0 ? list_->currentRow() : 0;
    if (traceIndex < 0 || traceIndex >= (int)ts.size()) refuse("no such trace");
    AnalogSearchQuery q;
    q.mode = parseSearchMode(modeText);
    q.tolerance = tolerance;
    const bool needsThreshold = q.mode != SearchMode::LocalMin && q.mode != SearchMode::LocalMax;
    if (needsThreshold && !queryText.trimmed().isEmpty()) {
        q.threshold = sim::siNumber(queryText.trimmed().toStdString());
    } else if (needsThreshold) {
        const auto [lo, hi] = plot_->yRange(ts[(size_t)traceIndex].strip, plot_->axisOf(traceIndex));
        q.threshold = 0.5 * (lo + hi);
    }
    const WaveSearchResult res = searchAnalog(ts[(size_t)traceIndex].x, ts[(size_t)traceIndex].y, q);
    searchHits_ = res.hits;
    activeSearchHit_ = searchHits_.empty() ? -1 : 0;
    plot_->setSearchHits(searchHits_, activeSearchHit_);
    if (searchBar_) searchBar_->setHitStatus(activeSearchHit_, (int)searchHits_.size());
    if (activeSearchHit_ >= 0) plot_->setCursor(0, searchHits_[(size_t)activeSearchHit_].x);
    QJsonArray hitsArr;
    for (const WaveHit& h : searchHits_) hitsArr.append(QJsonObject{{"x", h.x}, {"y", h.y}, {"kind", h.kind}});
    return {{"count", (int)searchHits_.size()}, {"active", activeSearchHit_}, {"hits", hitsArr}};
}

int WaveformViewer::stepSearchHit(int direction) {
    if (searchHits_.empty()) {
        if (searchBar_) searchBar_->setHitStatus(-1, 0);
        return -1;
    }
    const double cur = plot_->cursor(0).value_or(searchHits_.front().x);
    activeSearchHit_ = direction < 0 ? prevHit(searchHits_, cur, true) : nextHit(searchHits_, cur, true);
    plot_->setSearchHits(searchHits_, activeSearchHit_);
    if (searchBar_) searchBar_->setHitStatus(activeSearchHit_, (int)searchHits_.size());
    if (activeSearchHit_ >= 0) plot_->setCursor(0, searchHits_[(size_t)activeSearchHit_].x);
    return activeSearchHit_;
}

int WaveformViewer::markAllSearchHits() {
    int placed = 0;
    const int trace = std::max(0, list_->currentRow());
    for (size_t i = 0; i < searchHits_.size() && i < 50; ++i) {
        try {
            plot_->addMarker({{}, "point", trace, searchHits_[i].x});
            ++placed;
        } catch (const std::exception&) {}
    }
    status_->setText(QString("Marked %1 hit(s)").arg(placed));
    return placed;
}

void WaveformViewer::clearSearch() {
    searchHits_.clear();
    activeSearchHit_ = -1;
    plot_->clearSearchHits();
    if (searchBar_) searchBar_->setHitStatus(-1, 0);
}

void WaveformViewer::setSnapEnabled(bool on, int traceIndex) {
    snapEnabled_ = on;
    snapTrace_ = traceIndex >= 0 ? traceIndex : list_->currentRow();
    if (searchBar_) searchBar_->setSnapEnabled(on);
    if (on && plot_->cursor(0) && !plot_->traces().empty()) {
        const int idx = std::clamp(snapTrace_ >= 0 ? snapTrace_ : 0, 0, (int)plot_->traces().size() - 1);
        const auto& tr = plot_->traces()[(size_t)idx];
        double lo = 0, hi = 0;
        if (!tr.y.empty()) {
            const auto [a, b] = std::minmax_element(tr.y.begin(), tr.y.end());
            lo = *a; hi = *b;
            const WaveSearchResult edges = searchAnalog(tr.x, tr.y, {SearchMode::AnyEdge, 0.5 * (lo + hi), 0.0});
            std::vector<double> xs;
            for (const WaveHit& h : edges.hits) xs.push_back(h.x);
            const auto [x0, x1] = plot_->xRange();
            if (const auto snapped = snapToNearestTransition(*plot_->cursor(0), xs, std::max(0.0, (x1 - x0) * 0.05)))
                plot_->setCursor(0, *snapped);
        }
    }
}

double WaveformViewer::stepCursor(int direction, double delta) {
    const auto [x0, x1] = plot_->xRange();
    const double cur = plot_->cursor(0).value_or(x0);
    const double next = stepFixedDelta(cur, delta, x0, x1, direction);
    plot_->setCursor(0, next);
    return next;
}

void WaveformViewer::syncFamilyPanel() {
    if (!familyPanel_ || syncingFamily_) return;
    syncingFamily_ = true;
    FamilyIndex idx;
    for (size_t k = 0; k < traces_.size(); ++k) {
        const Trace& t = traces_[k];
        FamilyTrace ft;
        ft.id = (int)k + 1;
        ft.signal = t.expression;
        ft.run = runs_[(size_t)t.run].label;
        ft.xLabel = scale_;
        ft.unit = t.data.unit;
        ft.logX = plot_->logX();
        ft.stripIndex = t.data.strip;
        ft.color = t.data.color;
        ft.dashed = t.data.dashed;
        ft.x = t.data.x;
        ft.y = t.data.y;
        ft.z = t.data.z;
        idx.addTrace(std::move(ft));
    }
    familyPanel_->setIndex(std::move(idx));
    syncingFamily_ = false;
}

void WaveformViewer::applyFamilyLayout() {
    if (!familyPanel_ || syncingFamily_) return;
    const auto& fts = familyPanel_->index().traces();
    if (fts.size() != traces_.size()) return;
    syncingFamily_ = true;
    for (size_t k = 0; k < traces_.size(); ++k) traces_[k].data.strip = fts[k].stripIndex;
    compactStrips();
    redraw(false);
    syncingFamily_ = false;
}

int WaveformViewer::stripByFamily(FamilyGroupBy by) {
    syncFamilyPanel();
    const int n = familyPanel_->stripByFamily(by);
    applyFamilyLayout();
    return n;
}

int WaveformViewer::selectFamily(const FamilyFilter& filter, bool selected, bool exclusive) {
    syncFamilyPanel();
    FamilyIndex idx = familyPanel_->index();
    const int matched = idx.selectFamily(filter, selected, exclusive);
    familyPanel_->setIndex(std::move(idx));
    return matched;
}

int WaveformViewer::combineSelectedStrips(int targetStrip) {
    const int n = familyPanel_->combineSelected(targetStrip);
    applyFamilyLayout();
    return n;
}

void WaveformViewer::assignYAxis(int index, YAxis axis) {
    syncFamilyPanel();
    FamilyIndex idx = familyPanel_->index();
    if (index < 0 || index >= idx.size()) refuse("no such trace");
    StripLayout sl;
    sl.setTraceYAxis(idx, index, axis);
    familyPanel_->setIndex(std::move(idx));
}

QJsonArray WaveformViewer::swapSweepAxis(const SweepSliceOptions& opts) {
    syncFamilyPanel();
    const auto swapped = familyPanel_->swapSweepAxis(opts);
    QJsonArray out;
    for (const FamilyTrace& ft : swapped) out.append(ft.toJson());
    return out;
}

void WaveformViewer::redraw(bool fitView) {
    std::vector<PlotTrace> ts;
    for (size_t k = 0; k < traces_.size(); ++k) {
        Trace& t = traces_[k];
        t.data.color = colorOf(k);
        t.data.dashed = runs_.size() == 1 && t.slot >= kColors;
        PlotTrace p = t.data;
        if (runs_.size() > 1) p.name += " · " + runs_[(size_t)t.run].label;
        if (xyTrace_) {  // its values where the x trace has a time, as that trace's values
            std::vector<double> x, y;
            for (size_t i = 0; i < p.x.size(); ++i)
                if (const auto at = plot_->valueAt(xyTrace_->data, p.x[i])) x.push_back(*at), y.push_back(p.y[i]);
            p.x = std::move(x), p.y = std::move(y), p.z.clear();
        }
        ts.push_back(std::move(p));
    }
    plot_->setXY(xyTrace_.has_value());
    list_->blockSignals(true);
    list_->clear();
    for (size_t k = 0; k < ts.size(); ++k) {
        QPixmap swatch(12, 12);
        swatch.fill(ts[k].color);
        new QListWidgetItem(QIcon(swatch), plot_->smith() ? traces_[k].expression : ts[k].name, list_);
    }
    list_->blockSignals(false);
    const int traceRows = std::max(1, list_->count());
    const int traceRowH = list_->sizeHintForRow(0) > 0 ? list_->sizeHintForRow(0) : 22;
    list_->setMaximumHeight(std::clamp(traceRows * traceRowH + 8, 36, 160));
    if (QWidget* dock = list_->parentWidget()) dock->setMaximumHeight(list_->maximumHeight() + 28);
    const bool log = !xyTrace_ && scale_ == "frequency" && !ts.empty() && !ts[0].x.empty() && ts[0].x.front() > 0;
    plot_->setTraces(std::move(ts), log, xyTrace_ ? xyTrace_->data.name : scale_, fitView);
    logX_->setChecked(plot_->logX()), logY_->setChecked(plot_->logY());
    syncFamilyPanel();
    updateReadout();
    fillMarkers();
    fillTable();
}

// ---- the calculator

QString WaveformViewer::derivation() const { return derivation_->toPlainText(); }

QString WaveformViewer::calculate(const QString& expression) {
    std::vector<std::string> steps;
    auto show = [&] {
        QStringList lines;
        for (const auto& s : steps) lines << QString::fromStdString(s);
        derivation_->setPlainText(lines.join('\n'));
    };
    auto keep = [&](const QString& value) {
        auto* item = new QListWidgetItem(expression + " = " + value);
        item->setData(Qt::UserRole, expression);
        history_->insertItem(0, item);
        while (history_->count() > 30) delete history_->takeItem(30);
    };
    try {
        const sim::Wave w = sim::evaluate(expression.toStdString(), sim::resultsLookup(runs_[0].results), &steps);
        show();
        if (!w.scalar()) {
            if (!add(expression)) return status_->text();
            keep("a waveform");
            return "plotted";
        }
        status_->setText(expression + " = " + number(w.y[0]));
        keep(number(w.y[0]));
        return number(w.y[0]);
    } catch (const std::exception& e) {
        show();  // as far as it got
        status_->setText("✗ " + QString::fromUtf8(e.what()));
        return status_->text();
    }
}

void WaveformViewer::selectTrace(int index) { list_->setCurrentRow(index); }

void WaveformViewer::showCalculator(bool on) {
    calcDock_->setVisible(on);
    calculator_->setChecked(on);
}
bool WaveformViewer::picking() const { return !calcDock_->isHidden(); }
void WaveformViewer::insert(const QString& text) { calc_->insert(text); }

QJsonObject WaveformViewer::calculatorState() const {
    QJsonArray history;
    for (int k = 0; k < history_->count(); ++k) history.append(history_->item(k)->text());
    return {{"visible", picking()}, {"expression", calc_->text()}, {"history", history}, {"function", sentence_->text()}};
}

// ---- the readout, the markers and the table

void WaveformViewer::updateReadout() {
    readout_->setRowCount((int)traces_.size() + 1);
    const auto a = plot_->cursor(0), b = plot_->cursor(1);
    auto cellText = [](std::optional<double> v) { return v ? si(*v, 6) : QString("—"); };
    auto row = [&](int r, const QString& name, std::optional<double> va, std::optional<double> vb) {
        readout_->setItem(r, 0, new QTableWidgetItem(name));
        readout_->setItem(r, 1, new QTableWidgetItem(cellText(va)));
        readout_->setItem(r, 2, new QTableWidgetItem(cellText(vb)));
        readout_->setItem(r, 3, new QTableWidgetItem(va && vb ? si(*vb - *va, 6) : QString("—")));
    };
    row(0, scale_.isEmpty() ? "x" : scale_, a, b);
    readout_->setColumnWidth(1, plot_->smith() ? 300 : 100);  // a reflection and its impedance
    readout_->setColumnWidth(2, plot_->smith() ? 300 : 100);
    for (size_t k = 0; k < traces_.size(); ++k) {
        const PlotTrace& t = plot_->traces()[k];
        if (plot_->smith()) {  // the reflection, and the impedance it is of (over the port's)
            auto text = [&](std::optional<double> x) {
                const auto g = x ? plot_->complexAt(t, *x) : std::nullopt;
                return !g ? QString("—") : number(*g) + (*g == 1.0 ? ", open" : ", z = " + number((1.0 + *g) / (1.0 - *g)));
            };
            const int r = (int)k + 1;
            readout_->setItem(r, 0, new QTableWidgetItem(traces_[k].expression));
            readout_->setItem(r, 1, new QTableWidgetItem(text(a)));
            readout_->setItem(r, 2, new QTableWidgetItem(text(b)));
            readout_->setItem(r, 3, new QTableWidgetItem("—"));
            continue;
        }
        const bool own = !plot_->xy();  // against another signal, x is not what the cursors hold
        row((int)k + 1, t.name, own && a ? plot_->valueAt(t, *a) : std::nullopt, own && b ? plot_->valueAt(t, *b) : std::nullopt);
    }
}

void WaveformViewer::fillMarkers() {
    markerTable_->blockSignals(true);
    markerTable_->setRowCount((int)plot_->markers().size());
    for (size_t r = 0; r < plot_->markers().size(); ++r) {
        const Marker& m = plot_->markers()[r];
        QJsonObject o{{"name", m.name}, {"kind", m.kind}};
        try { o = plot_->markerInfo(m); } catch (const std::exception& e) { o["note"] = QString::fromUtf8(e.what()); }
        auto num = [&](const char* key) { return o.contains(key) ? si(o.value(key).toDouble(), 6) : QString(); };
        const QStringList row{m.name, m.kind, m.trace >= 0 ? o.value("expression").toString() : QString(), num("x"), num("y"), num("dx"), num("dy"), num("slope"), o.value("note").toString()};
        for (int c = 0; c < row.size(); ++c) {
            auto* item = new QTableWidgetItem(row[c]);
            if (c == 0) item->setData(Qt::UserRole, m.name);
            else item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            markerTable_->setItem((int)r, c, item);
        }
    }
    markerTable_->blockSignals(false);
}

// The traces side by side over every x any of them has; a trace is blank outside its own range
namespace {
std::vector<double> allX(const std::vector<PlotTrace>& traces) {
    std::vector<double> x;
    for (const auto& t : traces) x.insert(x.end(), t.x.begin(), t.x.end());
    std::sort(x.begin(), x.end());
    x.erase(std::unique(x.begin(), x.end()), x.end());
    return x;
}
}  // namespace

QJsonObject WaveformViewer::table(int most) const {
    const auto& ts = plot_->traces();
    QJsonArray columns{scale_.isEmpty() ? "x" : scale_}, rows;
    for (const auto& t : ts) columns.append(t.name);
    if (xyTrace_) refuse("a plot against another signal has no common x for a table: turn Plot Against Selected off");
    const std::vector<double> x = allX(ts);
    for (size_t r = 0; r < x.size() && (int)r < most; ++r) {
        QJsonArray row{x[r]};
        for (const auto& t : ts) {
            const auto y = plot_->valueAt(t, x[r]);
            row.append(y ? QJsonValue(*y) : QJsonValue());
        }
        rows.append(row);
    }
    return {{"columns", columns}, {"rows", rows}, {"points", (int)x.size()}};
}

void WaveformViewer::fillTable() {
    valueTable_->clear();
    valueTable_->setRowCount(0);
    if (xyTrace_ || panels_->currentWidget() != valueTable_) {
        valueTable_->setColumnCount(0);
        return;
    }
    const QJsonObject t = table(kTableRows);
    const QJsonArray columns = t.value("columns").toArray(), rows = t.value("rows").toArray();
    valueTable_->setColumnCount((int)columns.size());
    QStringList headers;
    for (const auto& c : columns) headers << c.toString();
    valueTable_->setHorizontalHeaderLabels(headers);
    valueTable_->setRowCount((int)rows.size());
    for (int r = 0; r < rows.size(); ++r) {
        const QJsonArray row = rows[r].toArray();
        for (int c = 0; c < row.size(); ++c) valueTable_->setItem(r, c, new QTableWidgetItem(row[c].isNull() ? QString() : si(row[c].toDouble(), 6)));
    }
    // ponytail: the first 2000 rows on screen (CSV has them all); a model over the traces when more must be scrolled
    if (t.value("points").toInt() > kTableRows) status_->setText(QString("The table shows the first %1 of %2 points; Export writes them all").arg(kTableRows).arg(t.value("points").toInt()));
}

void WaveformViewer::showPanel(const QString& name) {
    for (int k = 0; k < panels_->count(); ++k)
        if (panels_->tabText(k).compare(name, Qt::CaseInsensitive) == 0) {
            panels_->setCurrentIndex(k);
            fillTable();
            return;
        }
    refuse("a panel is cursors, markers, table, steps or families");
}

// ---- the results' tree

void WaveformViewer::fillTree() {
    tree_->clear();
    for (size_t r = 0; r < runs_.size(); ++r) {
        QTreeWidgetItem* root = runs_.size() > 1 ? new QTreeWidgetItem(tree_, {runs_[r].label}) : tree_->invisibleRootItem();
        for (const sim::Plot& p : runs_[r].results) {
            const QString plot = QString::fromStdString(p.name);
            auto* analysis = new QTreeWidgetItem(root, {plot});
            for (const auto& v : p.vectors) {
                const QString access = accessOf(plot, QString::fromStdString(v));
                if (access.isEmpty()) continue;
                // the hierarchy by the net's dots: x1.x2.out is out, in x2, in x1
                static const QRegularExpression plain(R"(^V(T|F|DC|OP|PSS|H|HB|HBT)?\((.+)\)$)");
                const auto m = plain.match(access);
                QStringList path = m.hasMatch() ? m.captured(2).split('.') : QStringList{access};
                QTreeWidgetItem* at = analysis;
                for (int k = 0; k + 1 < path.size(); ++k) {
                    QTreeWidgetItem* next = nullptr;
                    for (int c = 0; c < at->childCount() && !next; ++c)
                        if (at->child(c)->text(0) == path[k]) next = at->child(c);
                    at = next ? next : new QTreeWidgetItem(at, {path[k]});
                }
                auto* leaf = new QTreeWidgetItem(at, {path.last()});
                leaf->setData(0, Qt::UserRole, access);
                leaf->setData(0, Qt::UserRole + 1, (int)r);
                leaf->setToolTip(0, access);
            }
            if (!analysis->childCount()) delete analysis;
            else analysis->setExpanded(true);
        }
        if (runs_.size() > 1) root->setExpanded(true);
    }
    filter(filter_->text());
}

QStringList WaveformViewer::filter(const QString& text) {
    if (filter_->text() != text) filter_->setText(text);
    QStringList shown;
    std::function<bool(QTreeWidgetItem*)> show = [&](QTreeWidgetItem* i) {
        const QString e = i->data(0, Qt::UserRole).toString();
        bool any = !e.isEmpty() && e.contains(text, Qt::CaseInsensitive);
        if (any) shown << e;
        for (int c = 0; c < i->childCount(); ++c) any = show(i->child(c)) || any;
        i->setHidden(!any);
        if (any && !text.isEmpty()) i->setExpanded(true);
        return any;
    };
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) show(tree_->topLevelItem(k));
    return shown;
}

// A signal (the tree) or a trace (the list) pressed and let go over the plot goes into the strip there; with the calculator
// open, a click puts it into the expression
bool WaveformViewer::eventFilter(QObject* o, QEvent* e) {
    const bool fromTree = o == tree_->viewport();
    if (!fromTree && o != list_->viewport()) return QMainWindow::eventFilter(o, e);
    if (e->type() == QEvent::MouseButtonPress) {
        auto* m = static_cast<QMouseEvent*>(e);
        dragStart_.reset();
        if (fromTree) {
            if (QTreeWidgetItem* i = tree_->itemAt(m->position().toPoint()); i && !i->data(0, Qt::UserRole).toString().isEmpty())
                dragStart_ = m->globalPosition(), dragExpression_ = i->data(0, Qt::UserRole).toString(), dragRun_ = i->data(0, Qt::UserRole + 1).toInt(), dragIndex_ = -1;
        } else if (QListWidgetItem* i = list_->itemAt(m->position().toPoint())) {
            dragStart_ = m->globalPosition(), dragIndex_ = list_->row(i), dragExpression_ = traces_[(size_t)dragIndex_].expression;
        }
    } else if (e->type() == QEvent::MouseMove && dragStart_) {
        const QPointF at = static_cast<QMouseEvent*>(e)->globalPosition();
        if ((at - *dragStart_).manhattanLength() > QApplication::startDragDistance()) setCursor(Qt::DragCopyCursor);
    } else if (e->type() == QEvent::MouseButtonRelease && dragStart_) {
        const QPointF at = static_cast<QMouseEvent*>(e)->globalPosition();
        const bool moved = (at - *dragStart_).manhattanLength() > QApplication::startDragDistance();
        dragStart_.reset();
        unsetCursor();
        const QPointF local = plot_->mapFromGlobal(at);
        if (moved && plot_->rect().contains(local.toPoint())) {
            // below the lowest strip: a new one
            const int strip = traces_.empty() ? 0 : local.y() > plot_->stripRect(plot_->strips() - 1).bottom() ? plot_->strips() : plot_->stripAt(local);
            const int index = dragIndex_, run = dragRun_;
            const QString expression = dragExpression_;
            report([&] {
                if (index >= 0) return moveTrace(index, strip);
                QString error;
                if (!add(expression, &error, run, strip)) refuse(error);
            });
        } else if (!moved && picking()) {
            insert(dragExpression_);
        }
    }
    return false;
}

// ---- what is kept

QStringList WaveformViewer::setups() const {
    QStringList out;
    for (const QString& f : QDir(run() + "/plots").entryList({"*.json"}, QDir::Files, QDir::Name)) out << QFileInfo(f).completeBaseName();
    return out;
}

namespace {
QString setupFile(const QString& run, const QString& name) {
    static const QRegularExpression good(R"(^[A-Za-z0-9 _-][A-Za-z0-9 _.-]*$)");
    if (!good.match(name).hasMatch()) refuse("a setup's name is letters, digits, spaces, _ . or -");
    return run + "/plots/" + name + ".json";
}
}  // namespace

QJsonObject WaveformViewer::setupSave(const QString& name) {
    const QString file = setupFile(run(), name);
    QJsonArray runs, traces, markers, limits;
    for (const Run& r : runs_) runs.append(r.dir);
    auto trace = [](const Trace& t) { return QJsonObject{{"expression", t.expression}, {"run", t.run}, {"strip", t.data.strip}}; };
    for (const Trace& t : traces_) traces.append(trace(t));
    for (const Marker& m : plot_->markers())
        markers.append(QJsonObject{{"name", m.name}, {"kind", m.kind}, {"trace", m.trace}, {"x", m.x}, {"x2", m.x2}, {"y", m.y}, {"n", m.n}, {"strip", m.strip},
                                   {"axis", m.axis}, {"edge", m.edge}, {"sense", m.sense}});
    for (int s = 0; s < plot_->strips(); ++s)
        for (int axis = 0; axis < 2; ++axis) {
            const auto y = plot_->yRange(s, axis);
            limits.append(QJsonObject{{"strip", s}, {"axis", axis}, {"from", y.first}, {"to", y.second}});
        }
    QJsonObject o{{"version", 1}, {"runs", runs}, {"traces", traces}, {"markers", markers}, {"x", QJsonArray{plot_->xRange().first, plot_->xRange().second}},
                  {"logX", plot_->logX()}, {"logY", plot_->logY()}, {"smith", plot_->smith()}, {"limits", limits}};
    if (xyTrace_) o["against"] = trace(*xyTrace_);
    QDir().mkpath(run() + "/plots");
    QSaveFile f(file);
    const QByteArray text = QJsonDocument(o).toJson();
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) refuse("cannot write " + file);
    status_->setText("Saved the plot's setup as " + name);
    return o;
}

void WaveformViewer::setupLoad(const QString& name) {
    QFile f(setupFile(run(), name));
    if (!f.open(QIODevice::ReadOnly)) refuse("this run has no setup " + name + (setups().isEmpty() ? QString() : " (it has " + setups().join(", ") + ")"));
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.value("version").toInt() != 1 || !o.value("traces").isArray()) refuse(name + " is not a plot setup this version reads");
    clear();
    for (const auto& r : o.value("runs").toArray())
        if (r.toString() != run()) addRun(r.toString(), false);
    QStringList failed;
    auto put = [&](const QJsonObject& t) {
        QString error;
        if (!add(t.value("expression").toString(), &error, t.value("run").toInt(), 0)) failed << error;
        else traces_.back().data.strip = t.value("strip").toInt();
    };
    for (const auto& t : o.value("traces").toArray()) put(t.toObject());
    if (o.contains("against")) {
        put(o.value("against").toObject());
        if (failed.isEmpty()) setXY((int)traces_.size() - 1);
    }
    compactStrips();
    redraw(true);
    plot_->setLog(o.value("logX").toBool(), o.value("logY").toBool());
    const QJsonArray x = o.value("x").toArray();
    plot_->setXRange(x[0].toDouble(), x[1].toDouble());
    for (const auto& v : o.value("limits").toArray()) {
        const QJsonObject l = v.toObject();
        if (l.value("strip").toInt() < plot_->strips()) plot_->setYRange(l.value("strip").toInt(), l.value("axis").toInt(), l.value("from").toDouble(), l.value("to").toDouble());
    }
    for (const auto& v : o.value("markers").toArray()) {
        const QJsonObject m = v.toObject();
        try {
            plot_->addMarker({m.value("name").toString(), m.value("kind").toString(), m.value("trace").toInt(), m.value("x").toDouble(), m.value("x2").toDouble(),
                              m.value("y").toDouble(), m.value("n").toInt(), m.value("strip").toInt(), m.value("axis").toInt(), m.value("edge").toString(), m.value("sense").toString()});
        } catch (const std::exception& e) {
            failed << QString::fromUtf8(e.what());
        }
    }
    plot_->remember();
    if (o.value("smith").toBool()) setSmith(true);
    logX_->setChecked(plot_->logX()), logY_->setChecked(plot_->logY());
    if (!failed.isEmpty()) refuse(name + " opened, but: " + failed.join("; "));
    status_->setText("Opened the setup " + name);
}

void WaveformViewer::exportTo(const QString& file) {
    if (traces_.empty()) refuse("there is nothing plotted to export");
    const QString suffix = QFileInfo(file).suffix().toLower();
    if (suffix == "png") {
        if (!plot_->grab().save(file, "PNG")) refuse("cannot write " + file);
    } else if (suffix == "svg") {
        QSvgGenerator svg;
        svg.setFileName(file);
        svg.setSize(plot_->size());
        svg.setViewBox(plot_->rect());
        svg.setTitle(windowTitle());
        QPainter p;
        if (!p.begin(&svg)) refuse("cannot write " + file);
        plot_->draw(p);
        if (!p.end()) refuse("cannot write " + file);
    } else if (suffix == "csv") {
        if (xyTrace_) refuse("a plot against another signal has no common x for a table: turn Plot Against Selected off");
        const auto& ts = plot_->traces();
        auto quoted = [](QString s) { return s.contains(',') || s.contains('"') ? "\"" + s.replace('"', "\"\"") + "\"" : s; };
        std::vector<bool> complex;
        QStringList head{quoted(scale_)};
        for (size_t k = 0; k < ts.size(); ++k) {
            complex.push_back(std::any_of(ts[k].z.begin(), ts[k].z.end(), [](const std::complex<double>& v) { return v.imag() != 0; }));
            const QString unit = ts[k].unit.isEmpty() ? QString() : " (" + ts[k].unit + ")";
            if (complex[k]) head << quoted("re " + traces_[k].expression + unit) << quoted("im " + traces_[k].expression + unit);
            else head << quoted(ts[k].name + unit);
        }
        QByteArray out = (head.join(',') + "\n").toUtf8();
        for (const double x : allX(ts)) {
            QStringList row{full(x)};
            for (size_t k = 0; k < ts.size(); ++k) {
                if (complex[k]) {
                    const auto z = plot_->complexAt(ts[k], x);
                    row << (z ? full(z->real()) : "") << (z ? full(z->imag()) : "");
                } else {
                    const auto y = plot_->valueAt(ts[k], x);
                    row << (y ? full(*y) : "");
                }
            }
            out += (row.join(',') + "\n").toUtf8();
        }
        QSaveFile f(file);
        if (!f.open(QIODevice::WriteOnly) || f.write(out) != out.size() || !f.commit()) refuse("cannot write " + file);
    } else {
        refuse("export to a .csv (the numbers), .png or .svg (the plot) file");
    }
}

// ---- for the commands

QJsonObject WaveformViewer::state() const {
    QJsonArray strips, markers, runs;
    for (int s = 0; s < plot_->strips(); ++s) {
        const QRectF r = plot_->stripRect(s);
        QJsonArray traces;
        for (size_t k = 0; k < traces_.size(); ++k)
            if (traces_[k].data.strip == s) traces.append((int)k);
        QJsonObject o{{"x", r.x()}, {"y", r.y()}, {"width", r.width()}, {"height", r.height()}, {"traces", traces}, {"unit", plot_->axisUnit(s, 0)},
                      {"from", plot_->yRange(s, 0).first}, {"to", plot_->yRange(s, 0).second}};
        if (!plot_->axisUnit(s, 1).isEmpty()) o["right_unit"] = plot_->axisUnit(s, 1), o["right_from"] = plot_->yRange(s, 1).first, o["right_to"] = plot_->yRange(s, 1).second;
        strips.append(o);
    }
    for (const Marker& m : plot_->markers()) {
        QJsonObject o{{"name", m.name}, {"kind", m.kind}};
        try { o = plot_->markerInfo(m); } catch (const std::exception& e) { o["note"] = QString::fromUtf8(e.what()); }
        markers.append(o);
    }
    for (const Run& r : runs_) runs.append(r.dir);
    return {{"strips", strips}, {"markers", markers}, {"runs", runs}, {"logX", plot_->logX()}, {"logY", plot_->logY()}, {"xy", xyTrace_ ? xyTrace_->expression : QString()},
            {"x", QJsonArray{plot_->xRange().first, plot_->xRange().second}}};
}

}  // namespace app
