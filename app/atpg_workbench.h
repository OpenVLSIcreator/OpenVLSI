#pragma once
// ATPG workbench (P2 gap V2):
// flow buttons (DRC, ATPG, Fault Sim, Diagnosis), fault list table, and coverage readout.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct FaultItem {
    QString site;
    QString kind;     // "sa0" | "sa1" | "transition"
    bool detected = false;
};

class AtpgWorkbenchWidget : public QWidget {
    Q_OBJECT
public:
    explicit AtpgWorkbenchWidget(QWidget* parent = nullptr);
    void setFaults(const QList<FaultItem>& faults);
    // Extracts stuck-at-0 / stuck-at-1 candidate faults from structural Verilog ports & wires.
    bool extractFaultsFromVerilog(const QString& verilogPath);
    // Runs live iverilog/vvp stuck-at fault injection against a self-checking testbench (exit 0 = pass, non-0 = detected).
    bool runFaultSim(const QString& verilogPath, const QString& tbPath, const QString& dutInstance, int maxFaults = 32);
    double faultCoveragePct() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {700, 340}; }

signals:
    void stageTriggered(const QString& stage);

private:
    QList<FaultItem> faults_;
    QLabel* coverage_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
