#pragma once
// ECO workbench (P2 gap V11):
// compares original vs modified module/netlist lines, summarizes hierarchy deltas and non-equivalent cones.
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct EcoDiffRow {
    QString scope;
    QString change;  // "added" | "removed" | "modified"
    QString detail;
    bool equivalent = false;
};

QList<EcoDiffRow> diffNetlistSymbols(const QStringList& original, const QStringList& modified);

class EcoWorkbenchWidget : public QWidget {
    Q_OBJECT
public:
    explicit EcoWorkbenchWidget(QWidget* parent = nullptr);
    void compare(const QStringList& original, const QStringList& modified);
    // Compares two Verilog or SPICE files on disk (extracts instances/modules/elements).
    bool compareFiles(const QString& origPath, const QString& modPath);
    // Runs Yosys formal equivalence (equiv_make + equiv_simple + equiv_status) on two Verilog files.
    bool runYosysEquiv(const QString& goldVerilog, const QString& gateVerilog, const QString& topModule, QString* reportOut = nullptr);
    int nonEquivalentCount() const;
    bool lastEquivPassed() const { return lastEquivPassed_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {720, 340}; }

private:
    QList<EcoDiffRow> rows_;
    bool lastEquivPassed_ = false;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
