#pragma once
// Power-integrity / EM / thermal reliability budget panel (P2 gap C3):
// IR drop, current density EM, thermal-aware delta-T check, and statistical EM budget summary.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct ReliabilityRail {
    QString railName;
    double irDropMv = 0.0;
    double maxIrDropMv = 50.0;
    double currentMa = 0.0;
    double emLimitMa = 1.0;
    double tempRiseC = 0.0;
};

class PowerIntegrityPanel : public QWidget {
    Q_OBJECT
public:
    explicit PowerIntegrityPanel(QWidget* parent = nullptr);
    void setRails(const QList<ReliabilityRail>& rails);
    // Loads rail IR/EM/thermal rows from JSON array or CSV (rail,ir_mv,max_ir_mv,current_ma,em_limit_ma,dt_c).
    bool loadIrReport(const QString& path);
    int failingRailCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {760, 320}; }

private:
    QList<ReliabilityRail> rails_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
