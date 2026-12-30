#include "app/power_debug.h"

#include <QFile>
#include <QHeaderView>
#include <QMap>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSplitter>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace app {

bool PowerDebugWidget::loadUpfFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString text = QString::fromUtf8(f.readAll());
    PowerIntentModel model;
    QMap<QString, int> domIdx;
    const QRegularExpression domRe(QStringLiteral("^\\s*create_power_domain\\s+(\\S+)(.*)$"));
    const QRegularExpression supRe(QStringLiteral("^\\s*set_domain_supply_net\\s+(\\S+)(.*)$"));
    const QRegularExpression pwrRe(QStringLiteral("-primary_power_net\\s+(\\S+)"));
    const QRegularExpression gndRe(QStringLiteral("-primary_ground_net\\s+(\\S+)"));
    const QRegularExpression isoRe(QStringLiteral("^\\s*set_isolation\\s+\\S+.*-domain\\s+(\\S+)"));
    const QRegularExpression retRe(QStringLiteral("^\\s*set_retention\\s+\\S+.*-domain\\s+(\\S+)"));
    for (const QString& raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        if (auto m = domRe.match(line); m.hasMatch()) {
            const QString name = m.captured(1);
            if (!domIdx.contains(name)) {
                domIdx.insert(name, model.domains.size());
                model.domains.append({name, QString(), QString(), {}, false, QStringLiteral("0"), false});
            }
        } else if (auto ms = supRe.match(line); ms.hasMatch()) {
            const QString name = ms.captured(1);
            if (domIdx.contains(name)) {
                auto& d = model.domains[domIdx.value(name)];
                if (auto mp = pwrRe.match(ms.captured(2)); mp.hasMatch()) d.supplyNet = mp.captured(1);
                if (auto mg = gndRe.match(ms.captured(2)); mg.hasMatch()) d.groundNet = mg.captured(1);
            }
        } else if (auto mi = isoRe.match(line); mi.hasMatch()) {
            if (domIdx.contains(mi.captured(1))) model.domains[domIdx.value(mi.captured(1))].hasIsolation = true;
        } else if (auto mr = retRe.match(line); mr.hasMatch()) {
            if (domIdx.contains(mr.captured(1))) model.domains[domIdx.value(mr.captured(1))].hasRetention = true;
        }
    }
    if (model.domains.isEmpty()) return false;
    setModel(model);
    sourcePane_->setPlainText(text);
    return true;
}

PowerDebugWidget::PowerDebugWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Power-aware debug"));
    auto* root = new QVBoxLayout(this);
    auto* split = new QSplitter(Qt::Horizontal, this);
    domainTree_ = new QTreeWidget(split);
    domainTree_->setHeaderLabels({QStringLiteral("Power Domain"), QStringLiteral("Supply")});
    auto* right = new QSplitter(Qt::Vertical, split);
    stateTable_ = new QTableWidget(0, 2, right);
    stateTable_->setHorizontalHeaderLabels({QStringLiteral("State"), QStringLiteral("Legal")});
    stateTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    sourcePane_ = new QPlainTextEdit(right);
    sourcePane_->setReadOnly(true);
    root->addWidget(split, 1);
}

void PowerDebugWidget::setModel(const PowerIntentModel& model) {
    model_ = model;
    domainTree_->clear();
    for (const PowerDomain& d : model.domains) {
        new QTreeWidgetItem(domainTree_, {d.name, d.supplyNet});
    }
    stateTable_->setRowCount(model.pst.size());
    for (int i = 0; i < model.pst.size(); ++i) {
        stateTable_->setItem(i, 0, new QTableWidgetItem(model.pst[i].stateName));
        stateTable_->setItem(i, 1, new QTableWidgetItem(model.pst[i].legal ? QStringLiteral("LEGAL") : QStringLiteral("ILLEGAL")));
    }
    sourcePane_->setPlainText(model.exportUpf());
}

QString PowerDebugWidget::sourceText() const { return sourcePane_->toPlainText(); }

QJsonObject PowerDebugWidget::stateJson() const {
    return QJsonObject{{"domains", model_.domains.size()}, {"states", model_.pst.size()}, {"sourceLength", sourceText().size()}};
}

}  // namespace app
