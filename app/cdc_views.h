#pragma once
// Clock and crossing analysis views (P2 gap T12):
// clock domains tree (Clock Source Tree / Number / Total FFs) and domain-crossing summary table.
#include "flow/cdc_checker.h"
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QTableWidget;
class QTreeWidget;

namespace app {

struct ClockDomainRow {
    QString domainName;
    QString rootPin;
    int clockIndex = 0;
    int flopCount = 0;
    double periodNs = 0.0;
};

struct ClockCrossingRow {
    QString fromDomain;
    QString toDomain;
    int signalCount = 0;
    QString status;  // "sync" | "cdc_sync" | "unsync"
};

class ClockCrossingViewsWidget : public QWidget {
    Q_OBJECT
public:
    explicit ClockCrossingViewsWidget(QWidget* parent = nullptr);
    void setData(const QList<ClockDomainRow>& domains, const QList<ClockCrossingRow>& crossings);
    // Evaluates real structural CDC/RDC crossings using flow::checkCrossings and populates view.
    int loadAndCheckCrossings(const QList<flow::DomainCrossing>& crossings, int minSyncStages = 2);
    int totalFlops() const;
    int unsyncedCrossings() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {820, 440}; }

private:
    QList<ClockDomainRow> domains_;
    QList<ClockCrossingRow> crossings_;
    QTreeWidget* domainTree_ = nullptr;
    QTableWidget* crossingTable_ = nullptr;
};

}  // namespace app
