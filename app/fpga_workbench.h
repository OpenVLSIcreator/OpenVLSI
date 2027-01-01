#pragma once
// Digital Glass-Box & Virtual FPGA Workbench (OpenVLSI Academy Phase 4):
//   - A board whose design runs gate by gate (sim/gates): an example, or one of the workspace's own
//   - Its state machine, a five-step pipeline explained, and what its registers held
//   - Real FPGA Export: Digilent Arty S7-25 XDC + Vivado TCL & Open-Source Yosys/nextpnr scripts
#include "sim/gates.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <cstdint>
#include <vector>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTimer;

namespace app {

struct PipelineTraceRow {
    uint32_t cycle = 0;
    QString ifStage, idStage, exStage, memStage, wbStage, hazardNote;
};

// Real VCD Glass-Box parsing & FPGA export generators (unit-testable)
std::vector<PipelineTraceRow> generateRv32iPipelineTrace(int maxCycles = 10);
struct VcdGlassBoxTrace {
    QString sourcePath;
    QStringList signalHeaders;
    std::vector<QStringList> rows;
    std::vector<int> fsmStates;
    std::vector<uint8_t> ledTrace;
    QString summary;
};
bool parseVcdForGlassBox(const QString& vcdPath, VcdGlassBoxTrace& out, QString* errorOut = nullptr, int maxCycles = 32);
bool exportFpgaBuildBundle(const QString& outDir,
                           const QString& topModule,
                           const QString& targetBoard,  // "arty_s7_25" | "ecp5_ulx3s"
                           QString* constraintOut = nullptr,
                           QString* scriptOut = nullptr,
                           const QStringList& rtlFiles = {});

class FpgaWorkbenchWidget : public QWidget {
    Q_OBJECT
public:
    explicit FpgaWorkbenchWidget(QWidget* parent = nullptr);

    void setSwitches(uint64_t value) { put("sw", value); }
    void setButtons(uint64_t value) { put("btn", value); }
    void put(const QString& input, uint64_t value);  // where the design has it
    void setDemoProgram(int idx);                    // one of cmd::boardExamples
    void runDesign(const QString& name, const QJsonObject& gates);  // one of one's own, as cmd::gatesOf gives it
    void stepCycles(int n = 1);
    void setRunning(bool on);
    void resetBoard();
    void setTab(int tabIndex);  // 0 the board, 1 its state machine and a pipeline, 2 FPGA export, 3 its registers
    // Real design-flow hooks: load real RTL simulation VCD, set active RTL project for export, or run Verilator co-sim
    bool loadVcdTrace(const QString& vcdPath, QString* errorOut = nullptr);
    void setRtlProject(const QString& topModule, const QStringList& rtlFiles);
    bool runVerilatorCoSim(const QStringList& svFiles, const QString& topModule, QString* logOut = nullptr);

    bool exportBundle(const QString& outDir, const QString& topModule = "open_m1_top",
                      const QString& targetBoard = "arty_s7_25",
                      QString* constraintOut = nullptr, QString* scriptOut = nullptr) const;
    const sim::Board& board() const { return board_; }
    QJsonObject stateJson() const;

signals:
    void stateChanged();

private:
    void refreshUi();
    void load(const QJsonObject& gates, const QString& about);
    void layOut();  // a row for each of its ports

    sim::Board board_;
    QJsonArray examples_;
    int demo_ = 0;          // -1: a design of one's own
    QString about_, why_;   // why it cannot run, where it cannot
    QString log_;           // what was said of a recording or a check
    QString vcdTitle_;      // a recording shown in place of the board's own states
    QStringList vcdStates_;
    int vcdState_ = 0, vcdLeds_ = -1;
    std::vector<std::function<void()>> live_;  // what follows the board
    std::vector<PipelineTraceRow> pipeRows_;
    QString vcdSource_;
    QString activeTopModule_ = QStringLiteral("open_m1_top");
    QStringList activeRtlFiles_;
    QString verilatorStatus_;

    QTabWidget* tabs_ = nullptr;
    QComboBox* progBox_ = nullptr;
    QComboBox* clockBox_ = nullptr;
    QPushButton* runBtn_ = nullptr;
    QTimer* timer_ = nullptr;
    double owed_ = 0;  // edges the clock has called for and that are still to come
    QLabel* statusLabel_ = nullptr;
    QLabel* aboutLabel_ = nullptr;
    QGridLayout* ports_ = nullptr;
    QLabel* screen_ = nullptr;
    QTableWidget* registers_ = nullptr;
    QPlainTextEdit* uartBox_ = nullptr;

    QWidget* fsmCanvas_ = nullptr;
    QTableWidget* pipeTable_ = nullptr;
    QComboBox* targetBox_ = nullptr;
    QLineEdit* topModuleEdit_ = nullptr;
    QLineEdit* rtlFilesEdit_ = nullptr;
    QLabel* exportStatus_ = nullptr;
};

}  // namespace app
