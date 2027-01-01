#include "app/phys_verify_wb.h"
#include "app/theme.h"
#include "flow/klayout_report_parser.h"

#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

bool PhysVerifyWorkbench::loadReports(const QString& drcPath, const QString& lvsPath) {
    using acutesim::compute::orchestration::KLayoutReportParser;
    QList<PhysVerifyCheck> next;
    bool ok = true;
    auto readAll = [](const QString& path, QString& out) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
        out = QString::fromUtf8(f.readAll());
        return true;
    };
    if (!drcPath.isEmpty()) {
        QString text;
        if (!readAll(drcPath, text)) {
            next.push_back({QStringLiteral("drc"), QStringLiteral("pending"), 0, drcPath});
            ok = false;
        } else {
            const auto res = KLayoutReportParser::parseDRC(text.toStdString());
            const QString st = !res.success ? QStringLiteral("pending") : res.cleanDRC ? QStringLiteral("clean") : QStringLiteral("violations");
            next.push_back({QStringLiteral("drc"), st, res.totalViolations, drcPath});
            if (!res.success) ok = false;
        }
    }
    if (!lvsPath.isEmpty()) {
        QString text;
        if (!readAll(lvsPath, text)) {
            next.push_back({QStringLiteral("lvs"), QStringLiteral("pending"), 0, lvsPath});
            ok = false;
        } else {
            const auto res = KLayoutReportParser::parseLVS(text.toStdString());
            const QString st = !res.success ? QStringLiteral("pending") : res.matched ? QStringLiteral("clean") : QStringLiteral("violations");
            next.push_back({QStringLiteral("lvs"), st, res.mismatchCount, lvsPath});
            if (!res.success) ok = false;
        }
    }
    setChecks(next);
    return ok && !next.isEmpty();
}

PhysVerifyWorkbench::PhysVerifyWorkbench(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Physical verification workbench"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("Pending"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Check"), QStringLiteral("Status"), QStringLiteral("Count"), QStringLiteral("Report")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void PhysVerifyWorkbench::setChecks(const QList<PhysVerifyCheck>& checks) {
    checks_ = checks;
    const Theme& t = Theme::current();
    table_->setRowCount(checks_.size());
    for (int i = 0; i < checks_.size(); ++i) {
        const auto& c = checks_[i];
        table_->setItem(i, 0, new QTableWidgetItem(c.kind));
        auto* st = new QTableWidgetItem(c.status);
        st->setForeground(c.status == "clean" ? t.pass : (c.status == "violations" ? t.fail : t.warn));
        table_->setItem(i, 1, st);
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(c.count)));
        table_->setItem(i, 3, new QTableWidgetItem(c.reportPath));
    }
    summary_->setText(allClean() ? QStringLiteral("All %1 checks are clean").arg(checks_.size()) : QStringLiteral("Not clean: a check has not run, or found something"));
}

bool PhysVerifyWorkbench::allClean() const {
    if (checks_.isEmpty()) return false;
    for (const auto& c : checks_) if (c.status != QStringLiteral("clean") || c.count != 0) return false;
    return true;
}

QJsonObject PhysVerifyWorkbench::stateJson() const {
    return QJsonObject{{"checks", checks_.size()}, {"allClean", allClean()}};
}

}  // namespace app
