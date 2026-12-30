#include "app/fpga_workbench.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTextStream>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace app {

namespace {

constexpr std::array<const char*, 5> kAxiFsmNames = {"IDLE", "AW_ADDR", "W_DATA", "W_LAST", "B_RESP"};

// 7-segment bitmask for hex 0..F: bit0=A(top),1=B(tr),2=C(br),3=D(bot),4=E(bl),5=F(tl),6=G(mid)
constexpr uint8_t kSegMap[16] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07,
    0x7F, 0x6F, 0x77, 0x7C, 0x39, 0x5E, 0x79, 0x71
};

void drawSevenSegDigit(QPainter& p, const QRectF& box, int hexVal) {
    const uint8_t mask = kSegMap[hexVal & 0xF];
    const double x = box.left(), y = box.top(), w = box.width(), h = box.height();
    const double t = std::max(2.5, w * 0.14);
    const std::array<QRectF, 7> segs = {{
        {x + t, y, w - 2 * t, t},                         // A
        {x + w - t, y + t, t, h * 0.5 - 1.5 * t},         // B
        {x + w - t, y + h * 0.5 + 0.5 * t, t, h * 0.5 - 1.5 * t}, // C
        {x + t, y + h - t, w - 2 * t, t},                 // D
        {x, y + h * 0.5 + 0.5 * t, t, h * 0.5 - 1.5 * t}, // E
        {x, y + t, t, h * 0.5 - 1.5 * t},                 // F
        {x + t, y + h * 0.5 - 0.5 * t, w - 2 * t, t}      // G
    }};
    for (int s = 0; s < 7; ++s) {
        const bool on = (mask >> s) & 1u;
        p.fillRect(segs[static_cast<size_t>(s)], on ? QColor("#ff4d5a") : QColor("#2a1e24"));
    }
}

class VirtualBoardCanvas : public QWidget {
public:
    explicit VirtualBoardCanvas(const FpgaBoardState& st, QWidget* parent = nullptr)
        : QWidget(parent), st_(st) {
        setMinimumSize(520, 260);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(8, 8, -8, -8);

        // PCB Green/Teal Arty S7-25 substrate
        p.setBrush(QColor("#14362d"));
        p.setPen(QPen(QColor("#387d68"), 2.0));
        p.drawRoundedRect(r, 10, 10);

        const double ox = r.left(), oy = r.top(), W = r.width(), H = r.height();

        // Title silkscreen
        p.setPen(QColor("#d9f2e6"));
        QFont bf = font();
        bf.setBold(true);
        p.setFont(bf);
        p.drawText(QRectF(ox + 14, oy + 8, W - 28, 20),
                   QString("Virtual FPGA Board (Arty S7-25 / MMIO 0x4000_0000)  |  Cycle: %1  |  FSM: %2")
                       .arg(st_.cycle).arg(kAxiFsmNames[static_cast<size_t>(st_.fsmState % 5)]));

        // FPGA Silicon Package (Spartan-7 / OpenM1 SoC)
        const QRectF chip(ox + 26, oy + 44, 118, 118);
        p.fillRect(chip, QColor("#1b212b"));
        p.setPen(QColor("#708299"));
        p.drawRect(chip);
        p.setPen(QColor("#b8d0eb"));
        p.drawText(chip, Qt::AlignCenter, "XC7S25\nOpenM1 SoC\nRV32I + NPU\nGPU + Audio");

        // 4-Digit 7-Segment Display
        const QRectF segFrame(ox + 168, oy + 44, 162, 66);
        p.fillRect(segFrame, QColor("#121216"));
        p.setPen(QColor("#4b5563"));
        p.drawRect(segFrame);
        for (int d = 0; d < 4; ++d) {
            const int nib = (st_.sevenSegHex >> ((3 - d) * 4)) & 0xF;
            drawSevenSegDigit(p, QRectF(segFrame.left() + 10 + d * 38, segFrame.top() + 10, 26, 46), nib);
        }

        // 64x32 Virtual RGB OLED Framebuffer
        const QRectF oledFrame(ox + 352, oy + 44, std::min(196.0, W - 370.0), 98);
        p.fillRect(oledFrame, QColor("#090c12"));
        p.setPen(QColor("#4cc9f0"));
        p.drawRect(oledFrame);
        const double pw = (oledFrame.width() - 8) / 64.0;
        const double ph = (oledFrame.height() - 8) / 32.0;
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 64; ++x) {
                const uint32_t rgb = st_.oledRgb[static_cast<size_t>(y * 64 + x)];
                if (rgb == 0) continue;
                p.fillRect(QRectF(oledFrame.left() + 4 + x * pw, oledFrame.top() + 4 + y * ph, pw + 0.4, ph + 0.4),
                           QColor((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF));
            }
        }
        p.setPen(QColor("#9fdcf5"));
        p.drawText(QRectF(oledFrame.left(), oledFrame.bottom() + 2, oledFrame.width(), 16), Qt::AlignCenter, "Pmod OLED 64x32");

        // 4 LEDs (LD3..LD0)
        for (int i = 0; i < 4; ++i) {
            const int bit = 3 - i;
            const bool on = (st_.leds >> bit) & 1u;
            const QPointF lc(ox + 188 + i * 38, oy + 144);
            p.setBrush(on ? QColor("#39ff88") : QColor("#1e382b"));
            p.setPen(QColor("#9ae6b4"));
            p.drawEllipse(lc, 9, 9);
            p.setPen(QColor("#d9f2e6"));
            p.drawText(QRectF(lc.x() - 16, lc.y() + 12, 32, 16), Qt::AlignCenter, QString("LD%1").arg(bit));
        }

        // 4 Slide Switches (SW3..SW0) & 4 Pushbuttons (BTN3..BTN0)
        for (int i = 0; i < 4; ++i) {
            const int bit = 3 - i;
            const bool swOn = (st_.switches >> bit) & 1u;
            const QRectF swR(ox + 34 + i * 34, oy + H - 56, 20, 34);
            p.fillRect(swR, QColor("#182026"));
            p.setPen(QColor("#90a4ae"));
            p.drawRect(swR);
            p.fillRect(QRectF(swR.left() + 3, swOn ? swR.top() + 3 : swR.bottom() - 15, 14, 12),
                       swOn ? QColor("#4cc9f0") : QColor("#64748b"));
            p.drawText(QRectF(swR.left() - 6, swR.bottom() + 2, 32, 14), Qt::AlignCenter, QString("SW%1").arg(bit));

            const bool btOn = (st_.buttons >> bit) & 1u;
            const QRectF btR(ox + 200 + i * 40, oy + H - 50, 24, 24);
            p.setBrush(btOn ? QColor("#f59e0b") : QColor("#374151"));
            p.setPen(QColor("#cbd5e1"));
            p.drawRoundedRect(btR, 5, 5);
            p.drawText(QRectF(btR.left() - 6, btR.bottom() + 2, 36, 14), Qt::AlignCenter, QString("BTN%1").arg(bit));
        }
    }

private:
    const FpgaBoardState& st_;
};

class FsmGlassBoxCanvas : public QWidget {
public:
    explicit FsmGlassBoxCanvas(const FpgaBoardState& st, QWidget* parent = nullptr)
        : QWidget(parent), st_(st) {
        setMinimumSize(460, 170);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(6, 6, -6, -6);
        p.fillRect(r, QColor("#101520"));
        p.setPen(QColor("#2c374e"));
        p.drawRoundedRect(r, 8, 8);

        const int cur = st_.fsmState % 5;
        const double cy = r.center().y() + 8;
        const double dx = (r.width() - 80) / 5.0;
        std::array<QPointF, 5> centers;
        for (int i = 0; i < 5; ++i)
            centers[static_cast<size_t>(i)] = QPointF(r.left() + 40 + (i + 0.5) * dx, cy);

        // Transition arrows
        for (int i = 0; i < 4; ++i) {
            const bool activeEdge = (i == cur);
            p.setPen(QPen(activeEdge ? QColor("#00e5ff") : QColor("#4d6285"), activeEdge ? 2.4 : 1.4));
            p.drawLine(centers[static_cast<size_t>(i)] + QPointF(40, 0),
                       centers[static_cast<size_t>(i + 1)] - QPointF(40, 0));
        }
        // Return arc B_RESP -> IDLE
        p.setPen(QPen(cur == 4 ? QColor("#00e5ff") : QColor("#4d6285"), cur == 4 ? 2.2 : 1.2, Qt::DashLine));
        p.drawArc(QRectF(centers[0].x(), cy - 58, centers[4].x() - centers[0].x(), 54), 0, 180 * 16);

        // State bubbles
        for (int i = 0; i < 5; ++i) {
            const bool active = (i == cur);
            p.setBrush(active ? QColor("#00b4d8") : QColor("#1c2638"));
            p.setPen(QPen(active ? QColor("#ffffff") : QColor("#5d7599"), active ? 2.4 : 1.2));
            p.drawEllipse(centers[static_cast<size_t>(i)], 40, 22);
            p.setPen(active ? QColor("#0a1018") : QColor("#dce6f7"));
            p.drawText(QRectF(centers[static_cast<size_t>(i)].x() - 38, centers[static_cast<size_t>(i)].y() - 10, 76, 20),
                       Qt::AlignCenter, kAxiFsmNames[static_cast<size_t>(i)]);
        }
        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(r.left() + 12, r.top() + 8, r.width() - 24, 18),
                   QString("Glass-Box Live Animated FSM (AXI4 Write Burst Master)  |  Active State: %1  |  Cycle %2")
                       .arg(kAxiFsmNames[static_cast<size_t>(cur)]).arg(st_.cycle));
    }

private:
    const FpgaBoardState& st_;
};

}  // namespace

void stepVirtualFpgaBoard(FpgaBoardState& st, int cycles) {
    for (int k = 0; k < std::max(1, cycles); ++k) {
        ++st.cycle;
        // Advance AXI4 FSM state
        st.fsmState = (st.fsmState + 1) % 5;

        if (st.demoProgram == 0) {
            // Mode 0: MMIO Switch-to-LED + 7-Seg Counter (LEDs = (SW * 2) ^ BTN)
            st.leds = static_cast<uint8_t>(((st.switches << 1) ^ st.buttons) & 0x0F);
            st.sevenSegHex = static_cast<uint16_t>(((st.switches & 0xF) << 12) | (st.cycle & 0x0FFF));
        } else if (st.demoProgram == 1) {
            // Mode 1: AXI4 Burst Master FSM activity on LEDs & 7-Seg
            st.leds = static_cast<uint8_t>((1u << (st.fsmState % 4)) & 0x0F);
            st.sevenSegHex = static_cast<uint16_t>((0xA000u) | ((st.fsmState & 0xF) << 8) | (st.cycle & 0xFF));
        } else {
            // Mode 2: M1-Class NPU + Tiled GPU Rasterizer demo on 64x32 OLED
            st.leds = static_cast<uint8_t>((st.cycle ^ st.switches) & 0x0F);
            st.sevenSegHex = static_cast<uint16_t>(0x1A00u | (st.cycle & 0xFF));
        }

        // Render live animated triangle + systolic MAC heartbeat onto 64x32 OLED framebuffer
        st.oledRgb.fill(0);
        const int shift = static_cast<int>(st.cycle % 24);
        const int x0 = 6 + shift, y0 = 4, x1 = 36 + shift, y1 = 10, x2 = 16 + shift, y2 = 28;
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 64; ++x) {
                const int e01 = (x - x0) * (y1 - y0) - (y - y0) * (x1 - x0);
                const int e12 = (x - x1) * (y2 - y1) - (y - y1) * (x2 - x1);
                const int e20 = (x - x2) * (y0 - y2) - (y - y2) * (x0 - x2);
                if ((e01 >= 0 && e12 >= 0 && e20 >= 0) || (e01 <= 0 && e12 <= 0 && e20 <= 0)) {
                    const uint32_t col = st.demoProgram == 2 ? 0x33DDFFu : 0x52E5A0u;
                    st.oledRgb[static_cast<size_t>(y * 64 + x)] = col;
                }
            }
        }
        // Append Glass-Box UART X-Ray trace line
        if (st.cycle <= 4 || (st.cycle % 4) == 0) {
            st.uartLog += QString("[cyc=%1] FSM=%2 SW=0x%3 LED=0x%4 7SEG=%5\n")
                              .arg(st.cycle, 4, 10, QLatin1Char('0'))
                              .arg(kAxiFsmNames[static_cast<size_t>(st.fsmState)])
                              .arg(st.switches, 1, 16)
                              .arg(st.leds, 1, 16)
                              .arg(st.sevenSegHex, 4, 16, QLatin1Char('0')).toUpper();
        }
    }
}

std::vector<PipelineTraceRow> generateRv32iPipelineTrace(int maxCycles) {
    // Textbook 5-stage RV32I Glass-Box trace illustrating EX->EX forwarding & Load-Use 1-cycle stall
    const std::vector<PipelineTraceRow> base = {
        {1, "LW  x1, 0(x2)",  "—",            "—",            "—",            "—",            "Fetch load"},
        {2, "ADD x3, x1, x4", "LW  x1, 0(x2)","—",            "—",            "—",            "Decode LW"},
        {3, "SUB x5, x3, x6", "ADD x3, x1,x4","LW  x1, 0(x2)","—",            "—",            "Load-Use hazard detected on x1"},
        {4, "SUB x5, x3, x6", "ADD x3, x1,x4","BUBBLE (NOP)", "LW  x1, 0(x2)","—",            "STALL 1 cycle (IF/ID frozen)"},
        {5, "SW  x5, 4(x2)",  "SUB x5, x3,x6","ADD x3, x1,x4","BUBBLE (NOP)", "LW  x1, 0(x2)","MEM/WB->EX forward x1"},
        {6, "BEQ x5, x0, L1", "SW  x5, 4(x2)","SUB x5, x3,x6","ADD x3, x1,x4","BUBBLE (NOP)","EX/MEM->EX forward x3"},
        {7, "JAL x0, L0",     "BEQ x5, x0,L1","SW  x5, 4(x2)","SUB x5, x3,x6","ADD x3, x1,x4","EX/MEM->EX forward x5"},
        {8, "NOP",            "JAL x0, L0",   "BEQ x5, x0,L1","SW  x5, 4(x2)","SUB x5, x3,x6","Branch resolved"}
    };
    const size_t n = std::min(base.size(), static_cast<size_t>(std::max(1, maxCycles)));
    return {base.begin(), base.begin() + static_cast<std::ptrdiff_t>(n)};
}

bool exportFpgaBuildBundle(const QString& outDir,
                           const QString& topModule,
                           const QString& targetBoard,
                           QString* constraintOut,
                           QString* scriptOut) {
    if (outDir.trimmed().isEmpty() || topModule.trimmed().isEmpty()) return false;
    QDir d(outDir);
    if (!d.exists() && !d.mkpath(".")) return false;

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
            << "yosys -p \"read_verilog -sv " << topModule << ".sv; synth_ecp5 -top " << topModule << " -json " << topModule << ".json\"\n"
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
    QTextStream(&ft)
        << "# OpenVLSI Vivado Non-Project Batch Flow (Arty S7-25)\n"
        << "read_verilog -sv " << topModule << ".sv\n"
        << "read_xdc " << topModule << "_arty_s7_25.xdc\n"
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

    // Top control strip
    auto* bar = new QHBoxLayout;
    progBox_ = new QComboBox(this);
    progBox_->addItems({"MMIO Switch -> LED & 7-Seg", "AXI4 Burst Master FSM", "M1 NPU + GPU Tile Rasterizer"});
    auto* step1Btn = new QPushButton("Step 1 Cycle", this);
    auto* step16Btn = new QPushButton("Run 16 Cycles", this);
    auto* resetBtn = new QPushButton("Reset", this);
    bar->addWidget(new QLabel("Firmware / RTL Mode:"));
    bar->addWidget(progBox_);
    bar->addWidget(step1Btn);
    bar->addWidget(step16Btn);
    bar->addWidget(resetBtn);
    bar->addStretch(1);
    root->addLayout(bar);

    auto* ioRow = new QHBoxLayout;
    ioRow->addWidget(new QLabel("Switches:"));
    for (int i = 3; i >= 0; --i) {
        auto* c = new QCheckBox(QString("SW%1").arg(i), this);
        c->setChecked((st_.switches >> i) & 1u);
        swChecks_[static_cast<size_t>(i)] = c;
        ioRow->addWidget(c);
        connect(c, &QCheckBox::toggled, this, [this] {
            uint8_t v = 0;
            for (int b = 0; b < 4; ++b) if (swChecks_[static_cast<size_t>(b)]->isChecked()) v |= (1u << b);
            st_.switches = v;
            refreshUi();
        });
    }
    ioRow->addSpacing(14);
    ioRow->addWidget(new QLabel("Buttons:"));
    for (int i = 3; i >= 0; --i) {
        auto* c = new QCheckBox(QString("BTN%1").arg(i), this);
        btnChecks_[static_cast<size_t>(i)] = c;
        ioRow->addWidget(c);
        connect(c, &QCheckBox::toggled, this, [this] {
            uint8_t v = 0;
            for (int b = 0; b < 4; ++b) if (btnChecks_[static_cast<size_t>(b)]->isChecked()) v |= (1u << b);
            st_.buttons = v;
            refreshUi();
        });
    }
    ioRow->addStretch(1);
    root->addLayout(ioRow);

    statusLabel_ = new QLabel(this);
    root->addWidget(statusLabel_);

    tabs_ = new QTabWidget(this);

    // Tab 0: Virtual FPGA Board + UART X-Ray Console
    auto* boardTab = new QSplitter(Qt::Vertical, tabs_);
    boardCanvas_ = new VirtualBoardCanvas(st_, boardTab);
    uartBox_ = new QPlainTextEdit(boardTab);
    uartBox_->setReadOnly(true);
    uartBox_->setPlaceholderText("Glass-Box UART X-Ray trace output...");
    boardTab->addWidget(boardCanvas_);
    boardTab->addWidget(uartBox_);
    boardTab->setStretchFactor(0, 3);
    boardTab->setStretchFactor(1, 1);
    tabs_->addTab(boardTab, "Virtual FPGA Board && UART");

    // Tab 1: Glass-Box FSM + 5-Stage Pipeline Trace
    auto* gbTab = new QSplitter(Qt::Vertical, tabs_);
    fsmCanvas_ = new FsmGlassBoxCanvas(st_, gbTab);
    pipeTable_ = new QTableWidget(0, 7, gbTab);
    pipeTable_->setHorizontalHeaderLabels({"Cycle", "IF", "ID", "EX", "MEM", "WB", "Glass-Box Hazard / Forward"});
    pipeTable_->verticalHeader()->setVisible(false);
    for (int col = 0; col < 6; ++col)
        pipeTable_->horizontalHeader()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    pipeTable_->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Stretch);
    gbTab->addWidget(fsmCanvas_);
    gbTab->addWidget(pipeTable_);
    tabs_->addTab(gbTab, "Glass-Box FSM && Pipeline Trace");

    // Tab 2: Real FPGA Export (Arty S7-25 / Open-Source ECP5)
    auto* expTab = new QWidget(tabs_);
    auto* expLay = new QVBoxLayout(expTab);
    auto* expRow = new QHBoxLayout;
    targetBox_ = new QComboBox(expTab);
    targetBox_->addItems({"Digilent Arty S7-25 (xc7s25csga324-1 / Vivado)", "Lattice ECP5 ULX3S (Open-Source Yosys + nextpnr)"});
    auto* expBtn = new QPushButton("Export FPGA Constraints && Bitstream Script…", expTab);
    expRow->addWidget(new QLabel("Target Board:"));
    expRow->addWidget(targetBox_);
    expRow->addWidget(expBtn);
    expRow->addStretch(1);
    expLay->addLayout(expRow);
    exportStatus_ = new QLabel("Ready to export XDC/Vivado TCL or LPF/Yosys-nextpnr bitstream scripts.", expTab);
    exportStatus_->setWordWrap(true);
    expLay->addWidget(exportStatus_);
    expLay->addStretch(1);
    tabs_->addTab(expTab, "FPGA Target && Bitstream Export");

    root->addWidget(tabs_, 1);

    connect(progBox_, &QComboBox::currentIndexChanged, this, [this](int idx) { setDemoProgram(idx); });
    connect(step1Btn, &QPushButton::clicked, this, [this] { stepCycles(1); });
    connect(step16Btn, &QPushButton::clicked, this, [this] { stepCycles(16); });
    connect(resetBtn, &QPushButton::clicked, this, [this] { resetBoard(); });
    connect(expBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "Select FPGA Export Directory");
        if (dir.isEmpty()) return;
        const QString board = targetBox_->currentIndex() == 1 ? "ecp5_ulx3s" : "arty_s7_25";
        QString cOut, sOut;
        if (exportBundle(dir, "open_m1_top", board, &cOut, &sOut))
            exportStatus_->setText(QString("Exported:\n• %1\n• %2").arg(cOut, sOut));
    });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) { emit stateChanged(); });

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

    stepCycles(1);
}

void FpgaWorkbenchWidget::setSwitches(uint8_t sw4) {
    st_.switches = sw4 & 0x0F;
    for (int b = 0; b < 4; ++b) {
        QSignalBlocker blk(swChecks_[static_cast<size_t>(b)]);
        swChecks_[static_cast<size_t>(b)]->setChecked((st_.switches >> b) & 1u);
    }
    refreshUi();
}

void FpgaWorkbenchWidget::setButtons(uint8_t btn4) {
    st_.buttons = btn4 & 0x0F;
    for (int b = 0; b < 4; ++b) {
        QSignalBlocker blk(btnChecks_[static_cast<size_t>(b)]);
        btnChecks_[static_cast<size_t>(b)]->setChecked((st_.buttons >> b) & 1u);
    }
    refreshUi();
}

void FpgaWorkbenchWidget::setDemoProgram(int idx) {
    st_.demoProgram = std::clamp(idx, 0, 2);
    if (progBox_->currentIndex() != st_.demoProgram) {
        QSignalBlocker blk(progBox_);
        progBox_->setCurrentIndex(st_.demoProgram);
    }
    refreshUi();
}

void FpgaWorkbenchWidget::stepCycles(int n) {
    stepVirtualFpgaBoard(st_, n);
    refreshUi();
}

void FpgaWorkbenchWidget::resetBoard() {
    const uint8_t sw = st_.switches;
    const int prog = st_.demoProgram;
    st_ = FpgaBoardState{};
    st_.switches = sw;
    st_.demoProgram = prog;
    refreshUi();
}

void FpgaWorkbenchWidget::setTab(int tabIndex) {
    tabs_->setCurrentIndex(std::clamp(tabIndex, 0, tabs_->count() - 1));
}

bool FpgaWorkbenchWidget::exportBundle(const QString& outDir, const QString& topModule,
                                       const QString& targetBoard, QString* constraintOut, QString* scriptOut) const {
    return exportFpgaBuildBundle(outDir, topModule, targetBoard, constraintOut, scriptOut);
}

void FpgaWorkbenchWidget::refreshUi() {
    statusLabel_->setText(
        QString("<b>Cycle:</b> %1  |  <b>SW:</b> 0x%2  |  <b>LED:</b> 0x%3  |  <b>7-Seg:</b> 0x%4  |  <b>FSM:</b> %5")
            .arg(st_.cycle).arg(st_.switches, 1, 16).arg(st_.leds, 1, 16)
            .arg(st_.sevenSegHex, 4, 16, QLatin1Char('0')).toUpper()
            .arg(kAxiFsmNames[static_cast<size_t>(st_.fsmState % 5)]));
    uartBox_->setPlainText(st_.uartLog);
    boardCanvas_->update();
    fsmCanvas_->update();
    emit stateChanged();
}

QJsonObject FpgaWorkbenchWidget::stateJson() const {
    return QJsonObject{
        {"tab", tabs_ ? tabs_->currentIndex() : 0},
        {"cycle", static_cast<int>(st_.cycle)},
        {"switches", static_cast<int>(st_.switches)},
        {"buttons", static_cast<int>(st_.buttons)},
        {"leds", static_cast<int>(st_.leds)},
        {"sevenSegHex", static_cast<int>(st_.sevenSegHex)},
        {"fsmState", kAxiFsmNames[static_cast<size_t>(st_.fsmState % 5)]},
        {"demoProgram", st_.demoProgram},
        {"pipelineRows", static_cast<int>(pipeRows_.size())}
    };
}

}  // namespace app
