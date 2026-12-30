#include "app/retiming_view.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

RetimingViewWidget::RetimingViewWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Retiming and boundary optimization view"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 moves"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 5, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Register"), QStringLiteral("From"), QStringLiteral("To"),
                                       QStringLiteral("Area Delta (um2)"), QStringLiteral("Delay Delta (ps)")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void RetimingViewWidget::setMoves(const QList<RetimeMove>& moves) {
    moves_ = moves;
    table_->setRowCount(moves_.size());
    for (int i = 0; i < moves_.size(); ++i) {
        const auto& m = moves_[i];
        table_->setItem(i, 0, new QTableWidgetItem(m.regName));
        table_->setItem(i, 1, new QTableWidgetItem(m.fromStage));
        table_->setItem(i, 2, new QTableWidgetItem(m.toStage));
        table_->setItem(i, 3, new QTableWidgetItem(QString::number(m.areaDeltaUm2, 'f', 2)));
        table_->setItem(i, 4, new QTableWidgetItem(QString::number(m.delayDeltaPs, 'f', 1)));
    }
    summary_->setText(QStringLiteral("%1 move(s), total area %2 um2, delay %3 ps")
                          .arg(moves_.size()).arg(totalAreaDelta(), 0, 'f', 2).arg(totalDelayDelta(), 0, 'f', 1));
}

bool RetimingViewWidget::loadMovesFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QByteArray raw = f.readAll();
    QList<RetimeMove> out;
    if (path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
        for (const auto& v : doc.array()) {
            const auto o = v.toObject();
            out.append({o.value(QStringLiteral("regName")).toString(),
                        o.value(QStringLiteral("fromStage")).toString(),
                        o.value(QStringLiteral("toStage")).toString(),
                        o.value(QStringLiteral("areaDeltaUm2")).toDouble(),
                        o.value(QStringLiteral("delayDeltaPs")).toDouble()});
        }
    } else {
        for (const QString& ln : QString::fromUtf8(raw).split(QLatin1Char('\n'))) {
            const QString t = ln.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')) || t.startsWith(QStringLiteral("regName,"))) continue;
            const QStringList c = t.split(QLatin1Char(','));
            if (c.size() < 5) continue;
            bool okA = false, okD = false;
            const double a = c[3].trimmed().toDouble(&okA);
            const double d = c[4].trimmed().toDouble(&okD);
            if (okA && okD) out.append({c[0].trimmed(), c[1].trimmed(), c[2].trimmed(), a, d});
        }
    }
    if (out.isEmpty()) return false;
    setMoves(out);
    return true;
}

bool RetimingViewWidget::exportCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("regName,fromStage,toStage,areaDeltaUm2,delayDeltaPs\n");
    for (const auto& m : moves_)
        f.write(QStringLiteral("%1,%2,%3,%4,%5\n")
                    .arg(m.regName, m.fromStage, m.toStage)
                    .arg(m.areaDeltaUm2, 0, 'f', 2).arg(m.delayDeltaPs, 0, 'f', 1).toUtf8());
    return true;
}

double RetimingViewWidget::totalAreaDelta() const {
    double s = 0.0;
    for (const auto& m : moves_) s += m.areaDeltaUm2;
    return s;
}

double RetimingViewWidget::totalDelayDelta() const {
    double s = 0.0;
    for (const auto& m : moves_) s += m.delayDeltaPs;
    return s;
}

QJsonObject RetimingViewWidget::stateJson() const {
    return QJsonObject{{"moves", moves_.size()}, {"areaDeltaUm2", totalAreaDelta()}, {"delayDeltaPs", totalDelayDelta()}};
}

}  // namespace app
