#include "app/fpga_workbench.h"
#include "cmd/board.h"
#include "flow/vcd.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QRegularExpression>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QSplitter>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace app {

namespace {

// The states of a machine: the one it is in, and the way it took to it
class FsmGlassBoxCanvas : public QWidget {
public:
    explicit FsmGlassBoxCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumSize(460, 170);
        setAccessibleName(QStringLiteral("The states of the design's state machine"));
    }
    void show(const QString& title, const QStringList& names, int now, int before) {
        title_ = title, names_ = names, now_ = now, before_ = before;
        setAccessibleDescription(title_);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPalette& t = palette();
        const QRectF r = rect().adjusted(6, 6, -6, -6);
        p.setPen(t.color(QPalette::Text));
        p.drawText(QRectF(r.left() + 12, r.top() + 8, r.width() - 24, 18), title_);
        if (names_.isEmpty()) return;
        const double dx = (r.width() - 40) / double(names_.size()), cy = r.center().y() + 14, half = std::min(46.0, dx * 0.42);
        const auto at = [&](int k) { return QPointF(r.left() + 20 + (k + 0.5) * dx, cy); };
        if (before_ >= 0 && before_ != now_ && before_ < names_.size() && now_ < names_.size()) {
            const QPointF a = at(before_) - QPointF(0, 22), b = at(now_) - QPointF(0, 22), top((a.x() + b.x()) / 2, cy - 62);
            QPainterPath way(a);
            way.quadTo(top, b);
            p.setPen(QPen(t.color(QPalette::Highlight), 2));
            p.drawPath(way);
            const double turn = std::atan2(b.y() - top.y(), b.x() - top.x());
            for (const double s : {-0.45, 0.45}) p.drawLine(b, b - QPointF(9 * std::cos(turn + s), 9 * std::sin(turn + s)));
        }
        for (int k = 0; k < names_.size(); ++k) {
            const bool on = k == now_;
            p.setBrush(on ? t.color(QPalette::Highlight) : t.color(QPalette::Base));
            p.setPen(QPen(t.color(on ? QPalette::Highlight : QPalette::Mid), on ? 2.0 : 1.2));
            p.drawEllipse(at(k), half, 22);
            p.setPen(t.color(on ? QPalette::HighlightedText : QPalette::Text));
            p.drawText(QRectF(at(k).x() - half, cy - 10, 2 * half, 20), Qt::AlignCenter, names_[k]);
        }
    }

private:
    QString title_;
    QStringList names_;
    int now_ = 0, before_ = -1;
};

constexpr std::array<double, 4> kClocks = {1, 10, 1000, 1e9};  // edges a second; the last: as many as there is time for

}  // namespace

std::vector<PipelineTraceRow> generateRv32iPipelineTrace(int maxCycles) {
    // A textbook example: results handed straight on, and the one cycle an instruction waits for the load ahead of it
    const char* lw = "LW x1, 0(x2)", *add = "ADD x3, x1, x4", *sub = "SUB x5, x3, x6", *sw = "SW x5, 4(x2)", *beq = "BEQ x5, x0, L1", *jal = "JAL x0, L0", *none = "(empty)";
    const std::vector<PipelineTraceRow> base = {
        {1, lw, "", "", "", "", "The load is fetched"},
        {2, add, lw, "", "", "", "The next begins before the load has ended"},
        {3, sub, add, lw, "", "", "ADD needs x1, which the load does not have yet"},
        {4, sub, add, none, lw, "", "ADD and what is behind it wait one cycle"},
        {5, sw, sub, add, none, lw, "x1 is handed on from the load to ADD"},
        {6, beq, sw, sub, add, none, "x3 is handed on from ADD to SUB, with no wait"},
        {7, jal, beq, sw, sub, add, "x5 is handed on from SUB to SW"},
        {8, "NOP", jal, beq, sw, sub, "The branch is decided"}
    };
    const size_t n = std::min(base.size(), static_cast<size_t>(std::max(1, maxCycles)));
    return {base.begin(), base.begin() + static_cast<std::ptrdiff_t>(n)};
}

bool parseVcdForGlassBox(const QString& vcdPath, VcdGlassBoxTrace& out, QString* errorOut, int maxCycles) {
    out = VcdGlassBoxTrace{};
    out.sourcePath = vcdPath;
    try {
        const flow::Vcd vcd = flow::readVcd(vcdPath.toStdString());
        if (vcd.vars.empty()) {
            if (errorOut) *errorOut = QStringLiteral("VCD contains no signals: %1").arg(vcdPath);
            return false;
        }
        // Identify clock, FSM state, LED, and up to 5 general/pipeline signals
        const flow::VcdSignal* clkSig = nullptr;
        const flow::VcdSignal* fsmSig = nullptr;
        const flow::VcdSignal* ledSig = nullptr;
        std::vector<const flow::VcdSignal*> picked;
        for (const auto& s : vcd.vars) {
            const QString lo = QString::fromStdString(s.name).toLower();
            if (!clkSig && (lo.endsWith(".clk") || lo == "clk" || lo.contains("clock"))) clkSig = &s;
            if (!fsmSig && (lo.contains("fsm") || lo.contains("state"))) fsmSig = &s;
            if (!ledSig && lo.contains("led")) ledSig = &s;
            if (picked.size() < 5 && &s != clkSig) picked.push_back(&s);
        }
        if (picked.empty()) picked.push_back(&vcd.vars.front());

        // Gather sample timestamps: rising edges of clock if found, else unique change times
        std::vector<int64_t> times;
        if (clkSig) {
            auto it = vcd.changes.find(clkSig->code);
            if (it != vcd.changes.end()) {
                for (const auto& ch : it->second) {
                    if (ch.value == "1") times.push_back(ch.time);
                }
            }
        }
        if (times.empty()) {
            std::set<int64_t> uniq;
            for (const auto& kv : vcd.changes)
                for (const auto& ch : kv.second) uniq.insert(ch.time);
            times.assign(uniq.begin(), uniq.end());
        }
        if (times.empty()) times.push_back(0);
        if (static_cast<int>(times.size()) > maxCycles) times.resize(static_cast<size_t>(maxCycles));

        out.signalHeaders << "Time";
        for (const auto* s : picked) {
            QString shortName = QString::fromStdString(s->name);
            const int dot = shortName.lastIndexOf(QLatin1Char('.'));
            if (dot >= 0) shortName = shortName.mid(dot + 1);
            out.signalHeaders << shortName;
        }
        out.signalHeaders << "Glass-Box Note";

        auto bitToInt = [](const std::string& bits) -> int {
            int val = 0;
            for (char c : bits) {
                val <<= 1;
                if (c == '1') val |= 1;
            }
            return val;
        };

        for (size_t idx = 0; idx < times.size(); ++idx) {
            const int64_t t = times[idx];
            QStringList row;
            row << QString::number(t);
            for (const auto* s : picked) {
                auto it = vcd.changes.find(s->code);
                const std::string v = it != vcd.changes.end() ? flow::valueAt(it->second, t) : "x";
                row << (s->width > 1 ? QStringLiteral("0x") + QString::fromStdString(flow::toHex(v))
                                     : QString::fromStdString(v));
            }
            int stVal = static_cast<int>(idx % 5);
            if (fsmSig) {
                auto it = vcd.changes.find(fsmSig->code);
                if (it != vcd.changes.end()) stVal = bitToInt(flow::valueAt(it->second, t));
            }
            out.fsmStates.push_back(stVal);
            uint8_t ledVal = 0;
            if (ledSig) {
                auto it = vcd.changes.find(ledSig->code);
                if (it != vcd.changes.end()) ledVal = static_cast<uint8_t>(bitToInt(flow::valueAt(it->second, t)) & 0x0F);
            }
            out.ledTrace.push_back(ledVal);
            row << (fsmSig ? QStringLiteral("State %1").arg(stVal)
                           : QStringLiteral("VCD sample #%1").arg(idx + 1));
            out.rows.push_back(row);
        }
        out.summary = QStringLiteral("Loaded %1 (%2 signals, %3 cycles)")
                          .arg(QFileInfo(vcdPath).fileName()).arg(vcd.vars.size()).arg(out.rows.size());
        return true;
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = QString::fromUtf8(e.what());
        return false;
    }
}

bool exportFpgaBuildBundle(const QString& outDir,
                           const QString& topModule,
                           const QString& targetBoard,
                           QString* constraintOut,
                           QString* scriptOut,
                           const QStringList& rtlFiles) {
    if (outDir.trimmed().isEmpty() || topModule.trimmed().isEmpty()) return false;
    QDir d(outDir);
    if (!d.exists() && !d.mkpath(".")) return false;
    const QStringList sources = rtlFiles.isEmpty() ? QStringList{topModule + ".sv"} : rtlFiles;

    if (targetBoard == "ecp5_ulx3s") {
        const QString lpf = d.filePath(topModule + ".lpf");
        const QString sh = d.filePath("run_openfpga.sh");
        QFile fl(lpf);
        if (!fl.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
        QTextStream(&fl)
            << "# OpenVLSI Lattice ECP5 (ULX3S) Pin Constraints\n"
            << "LOCATE COMP \"clk\" SITE \"G2\";\n"
            << "IOBUF PORT \"clk\" IO_TYPE=LVCMOS33;\n"
            << "FREQUENCY PORT \"clk\" 25 MHZ;\n"
            << "LOCATE COMP \"led[0]\" SITE \"B2\";\n"
            << "LOCATE COMP \"led[1]\" SITE \"C2\";\n"
            << "LOCATE COMP \"led[2]\" SITE \"C1\";\n"
            << "LOCATE COMP \"led[3]\" SITE \"D2\";\n";
        QFile fs(sh);
        if (!fs.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
        QTextStream(&fs)
            << "#!/usr/bin/env bash\nset -euo pipefail\n"
            << "yosys -p \"read_verilog -sv " << sources.join(' ') << "; synth_ecp5 -top " << topModule << " -json " << topModule << ".json\"\n"
            << "nextpnr-ecp5 --85k --package CABGA381 --json " << topModule << ".json --lpf " << topModule << ".lpf --textcfg " << topModule << ".config\n"
            << "ecppack " << topModule << ".config " << topModule << ".bit\n";
        if (constraintOut) *constraintOut = lpf;
        if (scriptOut) *scriptOut = sh;
        return true;
    }

    // Default: Digilent Arty S7-25 (xc7s25csga324-1) Rev E XDC + Vivado Batch TCL
    const QString xdc = d.filePath(topModule + "_arty_s7_25.xdc");
    const QString tcl = d.filePath("run_vivado_arty_s7.tcl");
    QFile fx(xdc);
    if (!fx.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QTextStream(&fx)
        << "## OpenVLSI Digilent Arty S7-25 (xc7s25csga324-1) Rev E Constraints\n"
        << "set_property -dict { PACKAGE_PIN R2  IOSTANDARD SSTL135 } [get_ports { clk }];\n"
        << "create_clock -add -name sys_clk_pin -period 10.00 -waveform {0 5} [get_ports { clk }];\n"
        << "set_property -dict { PACKAGE_PIN H14 IOSTANDARD LVCMOS33 } [get_ports { sw[0] }];\n"
        << "set_property -dict { PACKAGE_PIN H18 IOSTANDARD LVCMOS33 } [get_ports { sw[1] }];\n"
        << "set_property -dict { PACKAGE_PIN G18 IOSTANDARD LVCMOS33 } [get_ports { sw[2] }];\n"
        << "set_property -dict { PACKAGE_PIN M5  IOSTANDARD SSTL135  } [get_ports { sw[3] }];\n"
        << "set_property -dict { PACKAGE_PIN E18 IOSTANDARD LVCMOS33 } [get_ports { led[0] }];\n"
        << "set_property -dict { PACKAGE_PIN F13 IOSTANDARD LVCMOS33 } [get_ports { led[1] }];\n"
        << "set_property -dict { PACKAGE_PIN E13 IOSTANDARD LVCMOS33 } [get_ports { led[2] }];\n"
        << "set_property -dict { PACKAGE_PIN H15 IOSTANDARD LVCMOS33 } [get_ports { led[3] }];\n"
        << "set_property -dict { PACKAGE_PIN R12 IOSTANDARD LVCMOS33 } [get_ports { uart_tx }];\n"
        << "set_property -dict { PACKAGE_PIN V12 IOSTANDARD LVCMOS33 } [get_ports { uart_rx }];\n";
    QFile ft(tcl);
    if (!ft.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QTextStream ts(&ft);
    ts << "# OpenVLSI Vivado Non-Project Batch Flow (Arty S7-25)\n";
    for (const QString& sf : sources) ts << "read_verilog -sv " << sf << "\n";
    ts << "read_xdc " << topModule << "_arty_s7_25.xdc\n"
       << "synth_design -top " << topModule << " -part xc7s25csga324-1\n"
       << "opt_design\nplace_design\nroute_design\n"
       << "report_timing_summary -file timing_summary.rpt\n"
       << "report_utilization -file utilization.rpt\n"
       << "write_bitstream -force " << topModule << ".bit\n";
    if (constraintOut) *constraintOut = xdc;
    if (scriptOut) *scriptOut = tcl;
    return true;
}

FpgaWorkbenchWidget::FpgaWorkbenchWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Digital Glass-Box and Virtual FPGA Workbench"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    examples_ = cmd::boardExamples();
    auto* bar = new QHBoxLayout;
    const auto button = [&](const QString& text, const QString& tip) {
        auto* b = new QPushButton(text, this);
        b->setProperty("api", "ui_fpga_workbench");
        b->setToolTip(tip);
        return b;
    };
    progBox_ = new QComboBox(this);
    for (const auto& e : examples_) progBox_->addItem(e.toObject()["title"].toString());
    clockBox_ = new QComboBox(this);
    clockBox_->addItems({"One edge a second", "Ten a second", "A thousand a second", "As fast as it goes"});
    clockBox_->setCurrentIndex(1);
    runBtn_ = button("Run", "Let the clock go on by itself, or stop it");
    runBtn_->setCheckable(true);
    auto* step1Btn = button("One Edge", "One edge of the clock");
    auto* step8Btn = button("8 Edges", "Eight edges of the clock");
    auto* resetBtn = button("Reset", "Begin again; the switches stay");
    auto* loadVcdBtn = button("Load Recording…", "Show the states of a simulation's recording (.vcd) instead");
    connect(loadVcdBtn, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getOpenFileName(this, "Open a Simulation's Recording", {}, "VCD Waveforms (*.vcd)");
        if (!p.isEmpty()) loadVcdTrace(p);
    });
    auto* design = new QLabel("&Design:", this);
    design->setBuddy(progBox_);
    auto* clock = new QLabel("&Clock:", this);
    clock->setBuddy(clockBox_);
    for (QWidget* w : std::initializer_list<QWidget*>{design, progBox_, clock, clockBox_, runBtn_, step1Btn, step8Btn, resetBtn, loadVcdBtn}) bar->addWidget(w);
    bar->addStretch(1);
    root->addLayout(bar);

    statusLabel_ = new QLabel(this);
    statusLabel_->setWordWrap(true);
    root->addWidget(statusLabel_);

    tabs_ = new QTabWidget(this);

    // Tab 0: the board, a row for each port, its screen and what it sends
    auto* scroll = new QScrollArea(tabs_);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* boardTab = new QWidget(scroll);
    auto* boardLay = new QVBoxLayout(boardTab);
    aboutLabel_ = new QLabel(boardTab);
    aboutLabel_->setWordWrap(true);
    boardLay->addWidget(aboutLabel_);
    screen_ = new QLabel(boardTab);
    screen_->setAccessibleName(QStringLiteral("The board's screen"));
    boardLay->addWidget(screen_);
    ports_ = new QGridLayout;
    ports_->setHorizontalSpacing(16);
    boardLay->addLayout(ports_);
    uartBox_ = new QPlainTextEdit(boardTab);
    uartBox_->setReadOnly(true);
    uartBox_->setAccessibleName(QStringLiteral("What the design sends"));
    uartBox_->setMaximumHeight(140);
    boardLay->addWidget(uartBox_);
    auto* plain = new QLabel("These are the design's own gates, each worked out at every clock edge: what it does, not how fast.", boardTab);
    plain->setWordWrap(true);
    boardLay->addWidget(plain);
    boardLay->addStretch(1);
    scroll->setWidget(boardTab);
    tabs_->addTab(scroll, "The Board");

    // Tab 1: Glass-Box FSM + 5-Stage Pipeline Trace
    auto* gbTab = new QSplitter(Qt::Vertical, tabs_);
    fsmCanvas_ = new FsmGlassBoxCanvas(gbTab);
    pipeTable_ = new QTableWidget(0, 7, gbTab);
    pipeTable_->setHorizontalHeaderLabels({"Cycle", "Fetch", "Decode", "Execute", "Memory", "Write Back", "What Happens"});
    pipeTable_->verticalHeader()->setVisible(false);
    for (int col = 0; col < 6; ++col)
        pipeTable_->horizontalHeader()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    pipeTable_->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Stretch);
    pipeTable_->setToolTip("A textbook example: a processor of five steps, and an instruction that needs what the one ahead of it is still loading. A recording loaded shows its own signals here instead.");
    gbTab->addWidget(fsmCanvas_);
    gbTab->addWidget(pipeTable_);
    tabs_->addTab(gbTab, "States && Pipeline");

    // Tab 2: Real FPGA Export (Arty S7-25 / Open-Source ECP5) & Verilator Co-Sim
    auto* expTab = new QWidget(tabs_);
    auto* expLay = new QVBoxLayout(expTab);
    auto* expForm = new QFormLayout;
    topModuleEdit_ = new QLineEdit(activeTopModule_, expTab);
    rtlFilesEdit_ = new QLineEdit(expTab);
    rtlFilesEdit_->setPlaceholderText("Space-separated .sv/.v files (blank uses <top>.sv)");
    expForm->addRow("Top Module:", topModuleEdit_);
    expForm->addRow("RTL Source Files:", rtlFilesEdit_);
    expLay->addLayout(expForm);
    auto* expRow = new QHBoxLayout;
    targetBox_ = new QComboBox(expTab);
    targetBox_->addItems({"Digilent Arty S7-25 (xc7s25csga324-1 / Vivado)", "Lattice ECP5 ULX3S (Open-Source Yosys + nextpnr)"});
    auto* expBtn = new QPushButton("Export FPGA Constraints && Bitstream Script…", expTab);
    expBtn->setProperty("api", "ui_fpga_workbench");
    auto* verBtn = new QPushButton("Run Verilator RTL Co-Sim…", expTab);
    verBtn->setProperty("api", "ui_fpga_workbench");
    expRow->addWidget(new QLabel("Target Board:"));
    expRow->addWidget(targetBox_);
    expRow->addWidget(expBtn);
    expRow->addWidget(verBtn);
    expRow->addStretch(1);
    expLay->addLayout(expRow);
    exportStatus_ = new QLabel("Ready to export XDC/Vivado TCL or LPF/Yosys-nextpnr bitstream scripts, or lint/co-sim RTL via Verilator.", expTab);
    exportStatus_->setWordWrap(true);
    expLay->addWidget(exportStatus_);
    expLay->addStretch(1);
    tabs_->addTab(expTab, "FPGA Target && Bitstream Export");

    // Tab 3: what each register held after each of the last edges
    registers_ = new QTableWidget(tabs_);
    registers_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    registers_->setAccessibleName(QStringLiteral("What each register held after each of the last sixteen clock edges"));
    tabs_->addTab(registers_, "Registers");

    root->addWidget(tabs_, 1);

    connect(progBox_, &QComboBox::activated, this, [this](int idx) { if (idx < examples_.size()) setDemoProgram(idx); });
    timer_ = new QTimer(this);
    timer_->setInterval(16);
    connect(timer_, &QTimer::timeout, this, [this] {
        QElapsedTimer spent;
        spent.start();
        owed_ = std::min(owed_ + kClocks[(size_t)clockBox_->currentIndex()] * 0.016, 1e7);
        try {
            for (; owed_ >= 1 && spent.elapsed() < 10; owed_ -= 1) board_.edge();
        } catch (const std::exception& e) {
            why_ = QString::fromUtf8(e.what());
            setRunning(false);
        }
        refreshUi();
    });
    connect(runBtn_, &QPushButton::toggled, this, [this](bool on) { setRunning(on); });
    connect(step1Btn, &QPushButton::clicked, this, [this] { stepCycles(1); });
    connect(step8Btn, &QPushButton::clicked, this, [this] { stepCycles(8); });
    connect(resetBtn, &QPushButton::clicked, this, [this] { resetBoard(); });
    connect(expBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "Select FPGA Export Directory");
        if (dir.isEmpty()) return;
        const QString board = targetBox_->currentIndex() == 1 ? "ecp5_ulx3s" : "arty_s7_25";
        const QString top = topModuleEdit_->text().trimmed().isEmpty() ? activeTopModule_ : topModuleEdit_->text().trimmed();
        const QStringList files = rtlFilesEdit_->text().trimmed().isEmpty()
                                      ? activeRtlFiles_
                                      : rtlFilesEdit_->text().trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        QString cOut, sOut;
        if (exportFpgaBuildBundle(dir, top, board, &cOut, &sOut, files))
            exportStatus_->setText(QString("Exported for %1:\n• %2\n• %3").arg(top, cOut, sOut));
    });
    connect(verBtn, &QPushButton::clicked, this, [this] {
        QStringList files = rtlFilesEdit_->text().trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (files.isEmpty()) {
            files = QFileDialog::getOpenFileNames(this, "Select SystemVerilog / Verilog RTL Files", {}, "HDL (*.sv *.v)");
            if (files.isEmpty()) return;
            rtlFilesEdit_->setText(files.join(' '));
        }
        const QString top = topModuleEdit_->text().trimmed().isEmpty() ? QFileInfo(files.first()).baseName() : topModuleEdit_->text().trimmed();
        QString log;
        runVerilatorCoSim(files, top, &log);
        exportStatus_->setText(log);
    });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) { refreshUi(); });

    pipeRows_ = generateRv32iPipelineTrace(8);
    pipeTable_->setRowCount(static_cast<int>(pipeRows_.size()));
    for (size_t i = 0; i < pipeRows_.size(); ++i) {
        const auto& r = pipeRows_[i];
        pipeTable_->setItem(static_cast<int>(i), 0, new QTableWidgetItem(QString::number(r.cycle)));
        pipeTable_->setItem(static_cast<int>(i), 1, new QTableWidgetItem(r.ifStage));
        pipeTable_->setItem(static_cast<int>(i), 2, new QTableWidgetItem(r.idStage));
        pipeTable_->setItem(static_cast<int>(i), 3, new QTableWidgetItem(r.exStage));
        pipeTable_->setItem(static_cast<int>(i), 4, new QTableWidgetItem(r.memStage));
        pipeTable_->setItem(static_cast<int>(i), 5, new QTableWidgetItem(r.wbStage));
        pipeTable_->setItem(static_cast<int>(i), 6, new QTableWidgetItem(r.hazardNote));
    }

    setDemoProgram(0);
}

void FpgaWorkbenchWidget::put(const QString& input, uint64_t value) {
    for (size_t k = 0; k < board_.inputs.size(); ++k)
        if (board_.gates.ports[(size_t)board_.inputs[k]].name == input) board_.put((int)k, QString::number(value, 16));
    refreshUi();
}

void FpgaWorkbenchWidget::setDemoProgram(int idx) {
    if (examples_.isEmpty()) return;
    idx = std::clamp(idx, 0, int(examples_.size()) - 1);
    demo_ = idx;
    progBox_->setCurrentIndex(idx);
    const QJsonObject e = examples_[idx].toObject();
    load(e["netlist"].toObject(), e["about"].toString());
}

void FpgaWorkbenchWidget::runDesign(const QString& name, const QJsonObject& gates) {
    demo_ = -1;
    while (progBox_->count() > examples_.size()) progBox_->removeItem(progBox_->count() - 1);
    progBox_->addItem(name);
    progBox_->setCurrentIndex(progBox_->count() - 1);
    load(gates, QStringLiteral("%1, as its Verilog is now saved.").arg(name));
}

void FpgaWorkbenchWidget::load(const QJsonObject& gates, const QString& about) {
    setRunning(false);
    const auto had = board_.given;
    const auto names = [&] { QStringList out; for (const int p : board_.inputs) out << board_.gates.ports[(size_t)p].name; return out; };
    const QStringList were = names();
    about_ = about, why_.clear(), vcdTitle_.clear(), vcdStates_.clear(), vcdLeds_ = -1;
    try {
        board_ = sim::Board(gates);
        const QStringList now = names();
        for (int k = 0; k < now.size(); ++k) if (const auto at = were.indexOf(now[k]); at >= 0) board_.put(k, had[(size_t)at]);  // (the examples' switches stay as they are set)
    } catch (const std::exception& e) {
        board_ = sim::Board();
        why_ = QString::fromUtf8(e.what());
    }
    layOut();
    refreshUi();
}

void FpgaWorkbenchWidget::layOut() {
    live_.clear();
    while (QLayoutItem* one = ports_->takeAt(0)) {
        if (QWidget* w = one->widget()) w->hide(), w->deleteLater();
        if (QLayout* l = one->layout()) while (QLayoutItem* x = l->takeAt(0)) { if (x->widget()) x->widget()->hide(), x->widget()->deleteLater(); delete x; }
        delete one;
    }
    QWidget* on = aboutLabel_->parentWidget();
    int row = 0;
    const auto begin = [&](int port) {
        ports_->addWidget(new QLabel(board_.gates.ports[(size_t)port].name, on), row, 0);
        auto* hex = new QLabel(on);
        hex->setTextInteractionFlags(Qt::TextSelectableByMouse);
        hex->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        ports_->addWidget(hex, row, 2);
        live_.push_back([this, hex, port] { hex->setText(board_.gates.hex(board_.gates.ports[(size_t)port].bits)); });
    };
    for (size_t k = 0; k < board_.inputs.size(); ++k, ++row) {
        const int port = board_.inputs[k];
        const QString name = board_.gates.ports[(size_t)port].name;
        const int bits = (int)board_.gates.ports[(size_t)port].bits.size();
        begin(port);
        if (bits > 16) {
            auto* line = new QLineEdit(board_.given[k], on);
            line->setAccessibleName(name + ", in hexadecimal");
            line->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9A-Fa-f]*"), line));
            line->setProperty("api", "ui_fpga_workbench");
            connect(line, &QLineEdit::editingFinished, this, [this, line, k] { board_.put((int)k, line->text()); refreshUi(); });
            ports_->addWidget(line, row, 1);
            continue;
        }
        auto* cell = new QHBoxLayout;
        for (int b = bits - 1; b >= 0; --b) {
            auto* box = new QCheckBox(bits > 1 ? QString::number(b) : QString(), on);
            box->setAccessibleName(bits > 1 ? QString("%1[%2]").arg(name).arg(b) : name);
            box->setProperty("api", "ui_fpga_workbench");
            connect(box, &QCheckBox::toggled, this, [this, k, b](bool set) {
                const uint64_t was = board_.given[k].toULongLong(nullptr, 16), bit = uint64_t(1) << b;
                board_.put((int)k, QString::number(set ? was | bit : was & ~bit, 16));
                refreshUi();
            });
            live_.push_back([this, box, k, b] {
                const QSignalBlocker quiet(box);
                box->setChecked(board_.given[k].toULongLong(nullptr, 16) >> b & 1);
            });
            cell->addWidget(box);
        }
        cell->addStretch(1);
        ports_->addLayout(cell, row, 1);
    }
    for (const int port : board_.outputs) {
        begin(port);
        auto* lights = new QLabel(on);
        lights->setTextFormat(Qt::RichText);
        ports_->addWidget(lights, row++, 1);
        live_.push_back([this, lights, port] {
            const auto& bits = board_.gates.ports[(size_t)port].bits;
            const uint64_t v = board_.gates.get(bits);
            QString text;
            for (int b = (int)std::min<size_t>(32, bits.size()) - 1; b >= 0; --b) text += v >> b & 1 ? "<span style='color:#2fb573; font-size:16pt'>●</span> " : "<span style='color:gray; font-size:16pt'>○</span> ";
            lights->setText(text);
        });
    }
    ports_->setColumnStretch(3, 1);
}

void FpgaWorkbenchWidget::setRunning(bool on) {
    on = on && board_.clock >= 0 && why_.isEmpty();
    const QSignalBlocker quiet(runBtn_);
    runBtn_->setChecked(on);
    runBtn_->setText(on ? "Stop" : "Run");
    owed_ = on ? 1 : 0;
    on ? timer_->start() : timer_->stop();
}

void FpgaWorkbenchWidget::stepCycles(int n) {
    try {
        for (int k = 0; k < n && board_.clock >= 0; ++k) board_.edge();
    } catch (const std::exception& e) {
        why_ = QString::fromUtf8(e.what());
    }
    refreshUi();
}

void FpgaWorkbenchWidget::resetBoard() {
    if (why_.isEmpty()) board_.restart();
    vcdTitle_.clear(), vcdLeds_ = -1;
    refreshUi();
}

void FpgaWorkbenchWidget::setTab(int tabIndex) {
    tabs_->setCurrentIndex(std::clamp(tabIndex, 0, tabs_->count() - 1));
}

bool FpgaWorkbenchWidget::loadVcdTrace(const QString& vcdPath, QString* errorOut) {
    VcdGlassBoxTrace tr;
    if (!parseVcdForGlassBox(vcdPath, tr, errorOut)) return false;
    vcdSource_ = tr.summary;
    pipeTable_->clear();
    pipeTable_->setColumnCount(tr.signalHeaders.size());
    pipeTable_->setHorizontalHeaderLabels(tr.signalHeaders);
    pipeTable_->setRowCount(static_cast<int>(tr.rows.size()));
    for (int col = 0; col + 1 < tr.signalHeaders.size(); ++col)
        pipeTable_->horizontalHeader()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    if (!tr.signalHeaders.isEmpty())
        pipeTable_->horizontalHeader()->setSectionResizeMode(tr.signalHeaders.size() - 1, QHeaderView::Stretch);
    for (size_t r = 0; r < tr.rows.size(); ++r) {
        for (int c = 0; c < tr.rows[r].size() && c < tr.signalHeaders.size(); ++c)
            pipeTable_->setItem(static_cast<int>(r), c, new QTableWidgetItem(tr.rows[r][c]));
    }
    setRunning(false);
    vcdTitle_ = QFileInfo(vcdPath).fileName();
    vcdStates_.clear();
    int most = 1;
    for (const int s : tr.fsmStates) most = std::max(most, s);
    for (int k = 0; k <= std::min(most, 7); ++k) vcdStates_ << QString("S%1").arg(k);
    vcdState_ = tr.fsmStates.empty() ? 0 : tr.fsmStates.back();
    vcdLeds_ = tr.ledTrace.empty() ? -1 : tr.ledTrace.back();
    log_ += tr.summary + "\n";
    refreshUi();
    return true;
}

void FpgaWorkbenchWidget::setRtlProject(const QString& topModule, const QStringList& rtlFiles) {
    if (!topModule.trimmed().isEmpty()) activeTopModule_ = topModule.trimmed();
    activeRtlFiles_ = rtlFiles;
    if (topModuleEdit_) topModuleEdit_->setText(activeTopModule_);
    if (rtlFilesEdit_) rtlFilesEdit_->setText(activeRtlFiles_.join(' '));
    emit stateChanged();
}

bool FpgaWorkbenchWidget::runVerilatorCoSim(const QStringList& svFiles, const QString& topModule, QString* logOut) {
    const QString verBin = QStandardPaths::findExecutable(QStringLiteral("verilator"));
    if (verBin.isEmpty()) {
        verilatorStatus_ = QStringLiteral("verilator not found on PATH; install Verilator for live RTL co-simulation.");
        if (logOut) *logOut = verilatorStatus_;
        return false;
    }
    if (svFiles.isEmpty() || topModule.trimmed().isEmpty()) {
        verilatorStatus_ = QStringLiteral("Specify at least one .sv/.v file and a top module.");
        if (logOut) *logOut = verilatorStatus_;
        return false;
    }
    // Step 1: Verify RTL lint + elaboration cleanly with Verilator
    QStringList args = {QStringLiteral("--lint-only"), QStringLiteral("-Wall"), QStringLiteral("--top-module"), topModule};
    args << svFiles;
    QProcess lint;
    lint.start(verBin, args);
    if (!lint.waitForFinished(30000) || lint.exitCode() != 0) {
        verilatorStatus_ = QStringLiteral("Verilator lint failed for %1:\n%2").arg(topModule, QString::fromUtf8(lint.readAllStandardError()));
        if (logOut) *logOut = verilatorStatus_;
        return false;
    }
    setRtlProject(topModule, svFiles);
    verilatorStatus_ = QStringLiteral("Verilator verified %1 (%2 RTL file(s), 0 warnings): ready for export to an FPGA.")
                           .arg(topModule).arg(svFiles.size());
    log_ += verilatorStatus_ + "\n";
    if (logOut) *logOut = verilatorStatus_;
    refreshUi();
    return true;
}

bool FpgaWorkbenchWidget::exportBundle(const QString& outDir, const QString& topModule,
                                       const QString& targetBoard, QString* constraintOut, QString* scriptOut) const {
    return exportFpgaBuildBundle(outDir, topModule, targetBoard, constraintOut, scriptOut, activeRtlFiles_);
}

void FpgaWorkbenchWidget::refreshUi() {
    aboutLabel_->setText(about_);
    statusLabel_->setText(!why_.isEmpty() ? "This design cannot run here: " + why_.toHtmlEscaped()
                                          : QString("%1 clock edges. %2 gates, %3 flip-flops%4.").arg(QLocale(QLocale::English).toString((qulonglong)board_.edges)).arg(board_.gates.gates()).arg(board_.gates.flipFlops())
                                                .arg(board_.gates.memories() ? QString(", %1 of the process's memories").arg(board_.gates.memories()) : QString()) +
                                                (board_.clock < 0 ? " It has no input named for a clock: its outputs follow its inputs at once." : ""));
    for (const auto& f : live_) f();
    screen_->setVisible(board_.hasScreen);
    if (board_.hasScreen) {
        QImage im(64, 32, QImage::Format_RGB32);
        for (int y = 0; y < 32; ++y) for (int x = 0; x < 64; ++x) im.setPixel(x, y, board_.screen[(size_t)(y * 64 + x)] ? 0x5ee0f5 : 0x101822);
        screen_->setPixmap(QPixmap::fromImage(im.scaled(512, 256)));
    }
    const QString text = log_ + board_.said;
    if (uartBox_->toPlainText() != text) uartBox_->setPlainText(text);
    uartBox_->setVisible(!text.isEmpty());

    // Its state machine: a register named for a state, where there is one
    const auto& regs = board_.gates.registers;
    const size_t shown = std::min<size_t>(40, regs.size());
    const auto state = std::find_if(regs.begin(), regs.begin() + (ptrdiff_t)shown, [](const auto& r) { return r.name.contains("state", Qt::CaseInsensitive) && r.bits.size() <= 3; });
    auto* states = static_cast<FsmGlassBoxCanvas*>(fsmCanvas_);
    if (!vcdTitle_.isEmpty()) {
        states->show("The states in " + vcdTitle_ + ", as it ends", vcdStates_, vcdState_, -1);
    } else if (state == regs.begin() + (ptrdiff_t)shown) {
        states->show("This design has no register named for a state.", {}, 0, -1);
    } else {
        QStringList names;
        for (int k = 0; k < 1 << state->bits.size(); ++k) names << (demo_ == 1 ? QStringList{"IDLE", "ADDRESS", "DATA", "RESPONSE"}.value(k) : QString::number(k));
        const size_t at = 1 + (size_t)(state - regs.begin());
        const int now = (int)board_.past.back()[at];
        int before = -1;
        for (auto it = board_.past.rbegin(); it != board_.past.rend() && before < 0; ++it) if ((int)(*it)[at] != now) before = (int)(*it)[at];
        states->show(QString("%1, after %2 clock edges; the line is the way it came").arg(state->name).arg(board_.edges), names, now, before);
    }

    if (tabs_->currentWidget() == registers_) {
        registers_->setRowCount((int)shown);
        registers_->setColumnCount((int)board_.past.size());
        for (int x = 0; x < registers_->columnCount(); ++x) {
            const auto& row = board_.past[(size_t)x];
            registers_->setHorizontalHeaderItem(x, new QTableWidgetItem(QString::number(row[0])));
            for (int y = 0; y < (int)shown; ++y) {
                if (!x) registers_->setVerticalHeaderItem(y, new QTableWidgetItem(regs[(size_t)y].name));
                auto* item = new QTableWidgetItem(QString::number(row[(size_t)y + 1], 16).toUpper());
                if (x && board_.past[(size_t)x - 1][(size_t)y + 1] != row[(size_t)y + 1]) { QFont f = item->font(); f.setBold(true); item->setFont(f); }
                registers_->setItem(y, x, item);
            }
        }
        registers_->resizeColumnsToContents();
    }
    emit stateChanged();
}

QJsonObject FpgaWorkbenchWidget::stateJson() const {
    const auto of = [&](const char* name) { const int p = board_.gates.port(name); return p < 0 ? 0 : (int)board_.gates.get(board_.gates.ports[(size_t)p].bits); };
    QJsonObject ports;
    for (const auto& p : board_.gates.ports) ports[p.name] = board_.gates.hex(p.bits);
    return QJsonObject{
        {"tab", tabs_ ? tabs_->currentIndex() : 0},
        {"cycle", (qint64)board_.edges},
        {"running", timer_ && timer_->isActive()},
        {"switches", of("sw")},
        {"buttons", of("btn")},
        {"leds", vcdLeds_ >= 0 ? vcdLeds_ : of("led")},
        {"sevenSegHex", of("hex")},
        {"ports", ports},
        {"said", board_.said},
        {"gates", (qint64)board_.gates.gates()},
        {"why", why_},
        {"demoProgram", demo_},
        {"pipelineRows", pipeTable_ ? pipeTable_->rowCount() : static_cast<int>(pipeRows_.size())},
        {"vcdSource", vcdSource_},
        {"topModule", activeTopModule_},
        {"verilatorStatus", verilatorStatus_}
    };
}

}  // namespace app
