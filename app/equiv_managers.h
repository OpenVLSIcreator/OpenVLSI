#pragma once
// Equivalence debug Gate Manager (P2 gap V13):
// paired Golden / Revised fanin & fanout trees and gate comparison list.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QTreeWidget;

namespace app {

struct EquivGatePair {
    QString goldenGate;
    QString revisedGate;
    QStringList goldenFanin;
    QStringList revisedFanin;
    bool equivalent = true;
};

class EquivGateManagerWidget : public QWidget {
    Q_OBJECT
public:
    explicit EquivGateManagerWidget(QWidget* parent = nullptr);
    void setPairs(const QList<EquivGatePair>& pairs);
    // Compares gate declarations across two Verilog files and proves top-level equivalence via Yosys when available.
    bool compareVerilogFiles(const QString& goldPath, const QString& revPath, const QString& topModule);
    int nonEquivalentCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {820, 420}; }

private:
    QList<EquivGatePair> pairs_;
    QTreeWidget* goldenTree_ = nullptr;
    QTreeWidget* revisedTree_ = nullptr;
};

}  // namespace app
