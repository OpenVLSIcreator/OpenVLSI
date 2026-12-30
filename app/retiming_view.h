#pragma once
// Retiming and boundary optimization views (P2 gap D3):
// tracks moved registers, area delta, and delay delta.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct RetimeMove {
    QString regName;
    QString fromStage;
    QString toStage;
    double areaDeltaUm2 = 0.0;
    double delayDeltaPs = 0.0;
};

class RetimingViewWidget : public QWidget {
    Q_OBJECT
public:
    explicit RetimingViewWidget(QWidget* parent = nullptr);
    void setMoves(const QList<RetimeMove>& moves);
    // Loads CSV (regName,fromStage,toStage,areaDeltaUm2,delayDeltaPs) or JSON array of RetimeMove.
    bool loadMovesFile(const QString& path);
    bool exportCsv(const QString& path) const;
    double totalAreaDelta() const;
    double totalDelayDelta() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {700, 340}; }

private:
    QList<RetimeMove> moves_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
