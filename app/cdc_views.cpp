#include "app/cdc_views.h"
#include "app/theme.h"

#include <QHeaderView>
#include <QMap>
#include <QSet>
#include <QSplitter>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace app {

int ClockCrossingViewsWidget::loadAndCheckCrossings(const QList<flow::DomainCrossing>& crossings, int minSyncStages) {
    const auto findings = flow::checkCrossings(crossings, minSyncStages);
    QSet<QString> badIds;
    for (const auto& f : findings) badIds.insert(f.crossingId);
    QMap<QString, int> domCount;
    QList<ClockCrossingRow> rows;
    for (const auto& c : crossings) {
        domCount[c.srcDomain] += 1;
        domCount[c.dstDomain] += 1;
        const QString status = badIds.contains(c.id) ? QStringLiteral("unsync")
                             : (c.syncFlopStages >= minSyncStages || c.hasFifoOrHandshake) ? QStringLiteral("cdc_sync")
                             : QStringLiteral("sync");
        rows.append({c.srcDomain, c.dstDomain, 1, status});
    }
    QList<ClockDomainRow> doms;
    int idx = 0;
    for (auto it = domCount.begin(); it != domCount.end(); ++it)
        doms.append({it.key(), it.key(), idx++, it.value(), 0.0});
    setData(doms, rows);
    return findings.size();
}

ClockCrossingViewsWidget::ClockCrossingViewsWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Clock and crossing analysis views"));
    auto* root = new QVBoxLayout(this);
    auto* split = new QSplitter(Qt::Horizontal, this);

    domainTree_ = new QTreeWidget(split);
    domainTree_->setHeaderLabels({QStringLiteral("Clock Source Tree"), QStringLiteral("Number"), QStringLiteral("Total Flip-Flops")});
    domainTree_->header()->setSectionResizeMode(QHeaderView::Stretch);

    crossingTable_ = new QTableWidget(0, 4, split);
    crossingTable_->setHorizontalHeaderLabels({QStringLiteral("From"), QStringLiteral("To"),
                                               QStringLiteral("Count"), QStringLiteral("Status")});
    crossingTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(split, 1);
}

void ClockCrossingViewsWidget::setData(const QList<ClockDomainRow>& domains, const QList<ClockCrossingRow>& crossings) {
    domains_ = domains;
    crossings_ = crossings;
    domainTree_->clear();
    for (const ClockDomainRow& d : domains_) {
        auto* item = new QTreeWidgetItem(domainTree_, {QStringLiteral("%1 (%2)").arg(d.domainName, d.rootPin),
                                                      QString::number(d.clockIndex),
                                                      QString::number(d.flopCount)});
        item->setExpanded(true);
    }
    const Theme& t = Theme::current();
    crossingTable_->setRowCount(crossings_.size());
    for (int i = 0; i < crossings_.size(); ++i) {
        const ClockCrossingRow& c = crossings_[i];
        crossingTable_->setItem(i, 0, new QTableWidgetItem(c.fromDomain));
        crossingTable_->setItem(i, 1, new QTableWidgetItem(c.toDomain));
        crossingTable_->setItem(i, 2, new QTableWidgetItem(QString::number(c.signalCount)));
        auto* st = new QTableWidgetItem(c.status);
        st->setForeground(c.status == QStringLiteral("unsync") ? t.fail : (c.status == QStringLiteral("cdc_sync") ? t.warn : t.pass));
        crossingTable_->setItem(i, 3, st);
    }
}

int ClockCrossingViewsWidget::totalFlops() const {
    int sum = 0;
    for (const ClockDomainRow& d : domains_) sum += d.flopCount;
    return sum;
}

int ClockCrossingViewsWidget::unsyncedCrossings() const {
    int n = 0;
    for (const ClockCrossingRow& c : crossings_) if (c.status == QStringLiteral("unsync")) ++n;
    return n;
}

QJsonObject ClockCrossingViewsWidget::stateJson() const {
    return QJsonObject{
        {"domainCount", domains_.size()},
        {"totalFlops", totalFlops()},
        {"crossingCount", crossings_.size()},
        {"unsyncedCrossings", unsyncedCrossings()},
    };
}

}  // namespace app
