#include "app/power_integrity_panel.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QTableWidget>
#include <QTextStream>
#include <QVBoxLayout>
#include <algorithm>

namespace app {

bool PowerIntegrityPanel::loadIrReport(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QByteArray raw = f.readAll();
    QList<ReliabilityRail> next;
    const QByteArray trimmed = raw.trimmed();
    if (trimmed.startsWith('[') || trimmed.startsWith('{')) {
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(trimmed, &err);
        if (err.error != QJsonParseError::NoError) return false;
        const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value(QStringLiteral("rails")).toArray();
        for (const QJsonValue& v : arr) {
            if (!v.isObject()) continue;
            const QJsonObject o = v.toObject();
            const QString name = o.value(QStringLiteral("rail")).toString(o.value(QStringLiteral("name")).toString());
            if (name.isEmpty()) continue;
            next.push_back({name,
                            o.value(QStringLiteral("ir_mv")).toDouble(o.value(QStringLiteral("irDropMv")).toDouble()),
                            o.value(QStringLiteral("max_ir_mv")).toDouble(o.value(QStringLiteral("maxIrDropMv")).toDouble(50.0)),
                            o.value(QStringLiteral("current_ma")).toDouble(o.value(QStringLiteral("currentMa")).toDouble()),
                            o.value(QStringLiteral("em_limit_ma")).toDouble(o.value(QStringLiteral("emLimitMa")).toDouble(1.0)),
                            o.value(QStringLiteral("dt_c")).toDouble(o.value(QStringLiteral("tempRiseC")).toDouble())});
        }
    } else {
        QTextStream in(raw);
        while (!in.atEnd()) {
            const QString line = in.readLine().trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
            const QStringList cols = line.split(QLatin1Char(','));
            if (cols.size() < 5) continue;
            bool ok1 = false, ok2 = false;
            const double ir = cols[1].trimmed().toDouble(&ok1);
            const double cur = cols[3].trimmed().toDouble(&ok2);
            if (!ok1 || !ok2) continue;
            next.push_back({cols[0].trimmed(), ir, cols[2].trimmed().toDouble(), cur, cols[4].trimmed().toDouble(),
                            cols.size() >= 6 ? cols[5].trimmed().toDouble() : 0.0});
        }
    }
    if (next.isEmpty()) return false;
    setRails(next);
    return true;
}

PowerIntegrityPanel::PowerIntegrityPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Power integrity and EM reliability"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 rails"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 5, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Rail"), QStringLiteral("IR Drop (mV)"), QStringLiteral("EM Ratio"), QStringLiteral("dT (C)"), QStringLiteral("Status")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void PowerIntegrityPanel::setRails(const QList<ReliabilityRail>& rails) {
    rails_ = rails;
    const Theme& t = Theme::current();
    table_->setRowCount(rails_.size());
    for (int i = 0; i < rails_.size(); ++i) {
        const auto& r = rails_[i];
        const double emRatio = r.currentMa / std::max(1e-9, r.emLimitMa);
        const bool pass = (r.irDropMv <= r.maxIrDropMv) && (emRatio <= 1.0);
        table_->setItem(i, 0, new QTableWidgetItem(r.railName));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(r.irDropMv, 'f', 2)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(emRatio, 'f', 2)));
        table_->setItem(i, 3, new QTableWidgetItem(std::isfinite(r.tempRiseC) ? QString::number(r.tempRiseC, 'f', 1) : QString()));
        auto* st = new QTableWidgetItem(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"));
        st->setForeground(pass ? t.pass : t.fail);
        table_->setItem(i, 4, st);
    }
    summary_->setText(QStringLiteral("%1 rail(s), %2 failing").arg(rails_.size()).arg(failingRailCount()));
}

int PowerIntegrityPanel::failingRailCount() const {
    int n = 0;
    for (const auto& r : rails_) {
        if (r.irDropMv > r.maxIrDropMv || (r.currentMa / std::max(1e-9, r.emLimitMa)) > 1.0) ++n;
    }
    return n;
}

QJsonObject PowerIntegrityPanel::stateJson() const {
    return QJsonObject{{"rails", rails_.size()}, {"failingRails", failingRailCount()}};
}

}  // namespace app
