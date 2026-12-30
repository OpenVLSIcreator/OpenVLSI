#include "app/func_safety_panel.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

FuncSafetyPanel::FuncSafetyPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Functional safety verification"));
    auto* root = new QVBoxLayout(this);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("ID"), QStringLiteral("Category"), QStringLiteral("Metric (%)"), QStringLiteral("Target (%)")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void FuncSafetyPanel::setItems(const QList<SafetyCheckItem>& items) {
    items_ = items;
    const Theme& t = Theme::current();
    table_->setRowCount(items_.size());
    for (int i = 0; i < items_.size(); ++i) {
        const auto& it = items_[i];
        table_->setItem(i, 0, new QTableWidgetItem(it.id));
        table_->setItem(i, 1, new QTableWidgetItem(it.category));
        auto* m = new QTableWidgetItem(QString::number(it.metricPct, 'f', 1));
        m->setForeground(it.metricPct >= it.targetPct ? t.pass : t.fail);
        table_->setItem(i, 2, m);
        table_->setItem(i, 3, new QTableWidgetItem(QString::number(it.targetPct, 'f', 1)));
    }
}

bool FuncSafetyPanel::loadFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QByteArray raw = f.readAll();
    QList<SafetyCheckItem> out;
    if (path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError) return false;
        const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value(QStringLiteral("items")).toArray();
        for (const auto& v : arr) {
            const auto o = v.toObject();
            const QString id = o.value(QStringLiteral("id")).toString();
            if (id.isEmpty()) continue;
            out.append({id, o.value(QStringLiteral("category")).toString(),
                        o.value(QStringLiteral("metricPct")).toDouble(), o.value(QStringLiteral("targetPct")).toDouble(90.0)});
        }
    } else {
        const QStringList lines = QString::fromUtf8(raw).split(QLatin1Char('\n'));
        for (const QString& ln : lines) {
            const QString t = ln.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')) || t.startsWith(QStringLiteral("id,"))) continue;
            const QStringList cols = t.split(QLatin1Char(','));
            if (cols.size() < 4) continue;
            bool okM = false, okT = false;
            const double m = cols[2].trimmed().toDouble(&okM);
            const double tg = cols[3].trimmed().toDouble(&okT);
            if (!okM || !okT) continue;
            out.append({cols[0].trimmed(), cols[1].trimmed(), m, tg});
        }
    }
    if (out.isEmpty()) return false;
    setItems(out);
    return true;
}

bool FuncSafetyPanel::exportCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("id,category,metricPct,targetPct\n");
    for (const auto& it : items_)
        f.write(QStringLiteral("%1,%2,%3,%4\n").arg(it.id, it.category).arg(it.metricPct, 0, 'f', 2).arg(it.targetPct, 0, 'f', 2).toUtf8());
    return true;
}

FmedaMetrics FuncSafetyPanel::computeFmeda(double totalFit, double spfFit, double residualFit, double latentFit) {
    FmedaMetrics r;
    if (totalFit <= 0.0) return r;
    r.spfmPct = 100.0 * (1.0 - (spfFit + residualFit) / totalFit);
    const double denom = totalFit - spfFit - residualFit;
    r.lfmPct = denom > 0.0 ? 100.0 * (1.0 - latentFit / denom) : 0.0;
    r.pmhfFit = spfFit + residualFit + latentFit;
    return r;
}

int FuncSafetyPanel::failingCount() const {
    int n = 0;
    for (const auto& it : items_) if (it.metricPct < it.targetPct) ++n;
    return n;
}

QJsonObject FuncSafetyPanel::stateJson() const {
    return QJsonObject{{"items", items_.size()}, {"failing", failingCount()}};
}

}  // namespace app
