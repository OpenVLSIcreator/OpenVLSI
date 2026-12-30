#pragma once
// Digital Glass-Box & Virtual FPGA Workbench (OpenVLSI Academy Phase 4):
//   - Interactive Virtual Arty S7-25 FPGA Board (switches, buttons, LEDs, 7-seg, OLED, UART)
//   - Live Glass-Box Animated FSM & 5-Stage RV32I Pipeline Hazard/Forwarding Trace
//   - Real FPGA Export: Digilent Arty S7-25 XDC + Vivado TCL & Open-Source Yosys/nextpnr scripts
#include <QJsonObject>
#include <QString>
#include <QWidget>

#include <array>
#include <cstdint>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;

namespace app {

struct FpgaBoardState {
    uint8_t switches = 0x05;       // 4-bit SW[3:0]
    uint8_t buttons = 0x00;        // 4-bit BTN[3:0]
    uint8_t leds = 0x00;           // 4-bit LD[3:0]
    uint16_t sevenSegHex = 0x0000; // 4-digit hex display
    uint32_t cycle = 0;
    int fsmState = 0;              // 0=IDLE, 1=AW_ADDR, 2=W_DATA, 3=W_LAST, 4=B_RESP
    int demoProgram = 0;           // 0=Switch-to-LED/7Seg Counter, 1=AXI4 Burst FSM, 2=M1 NPU/GPU Tile Demo
    std::array<uint32_t, 64 * 32> oledRgb{};
    QString uartLog;
};

struct PipelineTraceRow {
    uint32_t cycle = 0;
    QString ifStage, idStage, exStage, memStage, wbStage, hazardNote;
};

// Pure board stepping + FPGA export generators (unit-testable)
void stepVirtualFpgaBoard(FpgaBoardState& st, int cycles = 1);
std::vector<PipelineTraceRow> generateRv32iPipelineTrace(int maxCycles = 10);
bool exportFpgaBuildBundle(const QString& outDir,
                           const QString& topModule,
                           const QString& targetBoard,  // "arty_s7_25" | "ecp5_ulx3s"
                           QString* constraintOut = nullptr,
                           QString* scriptOut = nullptr);

class FpgaWorkbenchWidget : public QWidget {
    Q_OBJECT
public:
    explicit FpgaWorkbenchWidget(QWidget* parent = nullptr);

    void setSwitches(uint8_t sw4);
    void setButtons(uint8_t btn4);
    void setDemoProgram(int idx);
    void stepCycles(int n = 1);
    void resetBoard();
    void setTab(int tabIndex);  // 0=Virtual Board, 1=Glass-Box FSM & Pipeline, 2=FPGA Export

    bool exportBundle(const QString& outDir, const QString& topModule = "open_m1_top",
                      const QString& targetBoard = "arty_s7_25",
                      QString* constraintOut = nullptr, QString* scriptOut = nullptr) const;
    const FpgaBoardState& boardState() const { return st_; }
    QJsonObject stateJson() const;

signals:
    void stateChanged();

private:
    void refreshUi();

    FpgaBoardState st_;
    std::vector<PipelineTraceRow> pipeRows_;

    QTabWidget* tabs_ = nullptr;
    QComboBox* progBox_ = nullptr;
    std::array<QCheckBox*, 4> swChecks_{};
    std::array<QCheckBox*, 4> btnChecks_{};
    QLabel* statusLabel_ = nullptr;
    QWidget* boardCanvas_ = nullptr;
    QPlainTextEdit* uartBox_ = nullptr;

    QWidget* fsmCanvas_ = nullptr;
    QTableWidget* pipeTable_ = nullptr;
    QComboBox* targetBox_ = nullptr;
    QLabel* exportStatus_ = nullptr;
};

}  // namespace app
