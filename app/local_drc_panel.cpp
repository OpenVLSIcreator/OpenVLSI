#include "app/local_drc_panel.h"
#include "flow/klayout_report_parser.h"

#include <QDir>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QProcess>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace app {

bool LocalDrcPanel::runKLayoutLocalDrc(const QString& gdsPath, const QString& deckPath,
                                       const QRectF& dirtyUm, QString* reportOut) {
    QString klayout = QStandardPaths::findExecutable(QStringLiteral("klayout"));
    if (klayout.isEmpty()) {
        const QString alt = QDir::homePath() + QStringLiteral("/eda/bin/klayout");
        if (QFile::exists(alt)) klayout = alt;
    }
    if (klayout.isEmpty() || !QFile::exists(gdsPath) || !QFile::exists(deckPath)) return false;
    QProcess p;
    p.start(klayout, {QStringLiteral("-b"), QStringLiteral("-r"), deckPath,
                      QStringLiteral("-rd"), QStringLiteral("input=") + gdsPath,
                      QStringLiteral("-rd"), QStringLiteral("clip=%1,%2,%3,%4")
                          .arg(dirtyUm.left()).arg(dirtyUm.bottom()).arg(dirtyUm.right()).arg(dirtyUm.top())});
    if (!p.waitForFinished(30000)) { p.kill(); return false; }
    const QString out = QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError());
    if (reportOut) *reportOut = out;
    const auto res = acutesim::compute::orchestration::KLayoutReportParser::parseDRC(out.toStdString());
    hits_.clear();
    for (const auto& v : res.violations) {
        hits_.append({QString::fromStdString(v.ruleName), QString::fromStdString(v.layer),
                      QString(), QString(), QString::fromStdString(v.description)});
    }
    table_->setRowCount(hits_.size());
    for (int i = 0; i < hits_.size(); ++i) {
        table_->setItem(i, 0, new QTableWidgetItem(hits_[i].rule));
        table_->setItem(i, 1, new QTableWidgetItem(hits_[i].layer));
        table_->setItem(i, 2, new QTableWidgetItem(hits_[i].message));
    }
    summary_->setText(QStringLiteral("KLayout local DRC: %1 hit(s)").arg(hits_.size()));
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

QList<LocalDrcHit> runLocalDrc(const QList<LocalShape>& shapes, const QRectF& dirtyRegion,
                               const QStringList& layers, double minSpacingUm) {
    QList<LocalShape> scoped;
    for (const LocalShape& s : shapes) {
        if (!layers.isEmpty() && !layers.contains(s.layer)) continue;
        if (!dirtyRegion.isNull() && !dirtyRegion.intersects(s.rectUm)) continue;
        scoped.append(s);
    }
    QList<LocalDrcHit> hits;
    for (int i = 0; i < scoped.size(); ++i) {
        for (int j = i + 1; j < scoped.size(); ++j) {
            const auto& a = scoped[i];
            const auto& b = scoped[j];
            if (a.layer != b.layer || a.net == b.net) continue;
            if (a.rectUm.intersects(b.rectUm)) {
                hits.append({QStringLiteral("SHORT"), a.layer, a.id, b.id,
                             QStringLiteral("Early short between nets '%1' and '%2'").arg(a.net, b.net)});
            } else if (minSpacingUm > 0.0) {
                const double dx = std::max({0.0, a.rectUm.left() - b.rectUm.right(), b.rectUm.left() - a.rectUm.right()});
                const double dy = std::max({0.0, a.rectUm.top() - b.rectUm.bottom(), b.rectUm.top() - a.rectUm.bottom()});
                const double gap = std::hypot(dx, dy);
                if (gap < minSpacingUm) {
                    hits.append({QStringLiteral("SPACING"), a.layer, a.id, b.id,
                                 QStringLiteral("Spacing %1 um < min %2 um").arg(gap, 0, 'f', 3).arg(minSpacingUm, 0, 'f', 3)});
                }
            }
        }
    }
    return hits;
}

LocalDrcPanel::LocalDrcPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Shift-left local DRC"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 local DRC hits"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Rule"), QStringLiteral("Layer"), QStringLiteral("Shapes"), QStringLiteral("Message")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void LocalDrcPanel::run(const QList<LocalShape>& shapes, const QRectF& dirtyRegion,
                        const QStringList& layers, double minSpacingUm) {
    hits_ = runLocalDrc(shapes, dirtyRegion, layers, minSpacingUm);
    table_->setRowCount(hits_.size());
    for (int i = 0; i < hits_.size(); ++i) {
        const auto& h = hits_[i];
        table_->setItem(i, 0, new QTableWidgetItem(h.rule));
        table_->setItem(i, 1, new QTableWidgetItem(h.layer));
        table_->setItem(i, 2, new QTableWidgetItem(h.shapeA + ", " + h.shapeB));
        table_->setItem(i, 3, new QTableWidgetItem(h.message));
    }
    summary_->setText(QStringLiteral("%1 local DRC hit(s)").arg(hits_.size()));
}

QJsonObject LocalDrcPanel::stateJson() const {
    return QJsonObject{{"hitCount", hits_.size()}};
}

}  // namespace app
