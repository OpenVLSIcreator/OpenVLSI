#include "app/vplan_view.h"
#include "flow/coverage.h"

#include <QHeaderView>
#include <QLabel>
#include <QMap>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <exception>

namespace app {

bool VplanWidget::loadCoverageFiles(const QStringList& datPaths) {
    if (datPaths.isEmpty()) return false;
    try {
        std::vector<std::string> files;
        for (const QString& p : datPaths) files.push_back(p.toStdString());
        const auto pts = flow::readCoverage(files);
        if (pts.empty()) return false;
        QMap<QString, QPair<int, int>> byKind;  // (total, hit)
        for (const auto& pt : pts) {
            const QString k = QString::fromStdString(pt.kind);
            byKind[k].first += 1;
            if (pt.hits > 0.0) byKind[k].second += 1;
        }
        QList<VplanSection> secs;
        for (auto it = byKind.begin(); it != byKind.end(); ++it) {
            const int tot = it.value().first, hit = it.value().second;
            const double pct = tot > 0 ? 100.0 * static_cast<double>(hit) / static_cast<double>(tot) : 0.0;
            secs.append({it.key(), pct, tot - hit});
        }
        setSections(secs);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

VplanWidget::VplanWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Verification plan and trends"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 sections"), this);
    root->addWidget(summary_);
    tree_ = new QTreeWidget(this);
    tree_->setHeaderLabels({QStringLiteral("Section"), QStringLiteral("Grade (%)"), QStringLiteral("Unreachable")});
    tree_->header()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(tree_, 1);
}

void VplanWidget::setSections(const QList<VplanSection>& sections) {
    sections_ = sections;
    tree_->clear();
    for (const auto& s : sections_) {
        new QTreeWidgetItem(tree_, {s.name, QString::number(s.gradePct, 'f', 1), QString::number(s.unreachableItems)});
    }
    summary_->setText(QStringLiteral("Avg grade: %1%  Unreachable: %2").arg(averageGradePct(), 0, 'f', 1).arg(totalUnreachable()));
}

double VplanWidget::averageGradePct() const {
    if (sections_.isEmpty()) return 0.0;
    double sum = 0.0;
    for (const auto& s : sections_) sum += s.gradePct;
    return sum / static_cast<double>(sections_.size());
}

int VplanWidget::totalUnreachable() const {
    int n = 0;
    for (const auto& s : sections_) n += s.unreachableItems;
    return n;
}

QJsonObject VplanWidget::stateJson() const {
    return QJsonObject{{"sections", sections_.size()}, {"averageGradePct", averageGradePct()}, {"unreachable", totalUnreachable()}};
}

}  // namespace app
