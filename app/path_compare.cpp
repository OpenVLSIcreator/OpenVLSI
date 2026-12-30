#include "app/path_compare.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace app {

PathCompareWidget::PathCompareWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Path comparison"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel("No path comparison loaded", this);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({"Pin / Stage", "Normal (ns)", "Recalc (ns)", "Delta (ns)"});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(summary_);
    root->addWidget(table_, 1);
}

void PathCompareWidget::setComparison(const QString& pathName, double normalSlackNs, double recalcSlackNs,
                                      const QList<CompareStage>& stages) {
    pathName_ = pathName;
    normalSlack_ = normalSlackNs;
    recalcSlack_ = recalcSlackNs;
    stages_ = stages;
    worstRow_ = -1;
    double maxAbs = -1.0;
    for (int i = 0; i < stages.size(); ++i) {
        const double d = std::fabs(stages[i].deltaNs());
        if (d > maxAbs) { maxAbs = d; worstRow_ = i; }
    }
    const Theme& t = Theme::current();
    table_->setRowCount(stages.size());
    for (int i = 0; i < stages.size(); ++i) {
        const CompareStage& s = stages[i];
        table_->setItem(i, 0, new QTableWidgetItem(s.pin));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(s.normalDelayNs, 'f', 4)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(s.recalcDelayNs, 'f', 4)));
        auto* di = new QTableWidgetItem(QString::number(s.deltaNs(), 'f', 4));
        if (i == worstRow_) di->setForeground(t.warn);
        table_->setItem(i, 3, di);
    }
    const double sd = recalcSlack_ - normalSlack_;
    summary_->setText(QStringLiteral("%1 | Normal=%2 ns | Recalc=%3 ns | Δslack=%4 ns")
                          .arg(pathName).arg(normalSlack_, 0, 'f', 3).arg(recalcSlack_, 0, 'f', 3).arg(sd, 0, 'f', 3));
}

bool PathCompareWidget::loadComparisonFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QByteArray raw = f.readAll();
    QList<CompareStage> st;
    QString pname = path;
    double ns = 0.0, rs = 0.0;
    if (path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
        const auto o = doc.object();
        pname = o.value(QStringLiteral("path")).toString(path);
        ns = o.value(QStringLiteral("normalSlackNs")).toDouble();
        rs = o.value(QStringLiteral("recalcSlackNs")).toDouble();
        for (const auto& v : o.value(QStringLiteral("stages")).toArray()) {
            const auto s = v.toObject();
            st.append({s.value(QStringLiteral("pin")).toString(),
                       s.value(QStringLiteral("normalDelayNs")).toDouble(),
                       s.value(QStringLiteral("recalcDelayNs")).toDouble()});
        }
    } else {
        for (const QString& ln : QString::fromUtf8(raw).split(QLatin1Char('\n'))) {
            const QString t = ln.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')) || t.startsWith(QStringLiteral("pin,"))) continue;
            const QStringList c = t.split(QLatin1Char(','));
            if (c.size() < 3) continue;
            bool okN = false, okR = false;
            const double nv = c[1].trimmed().toDouble(&okN);
            const double rv = c[2].trimmed().toDouble(&okR);
            if (!okN || !okR) continue;
            st.append({c[0].trimmed(), nv, rv});
            ns -= nv;
            rs -= rv;
        }
    }
    if (st.isEmpty()) return false;
    setComparison(pname, ns, rs, st);
    return true;
}

bool PathCompareWidget::exportCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("pin,normalDelayNs,recalcDelayNs,deltaNs\n");
    for (const auto& s : stages_)
        f.write(QStringLiteral("%1,%2,%3,%4\n").arg(s.pin).arg(s.normalDelayNs, 0, 'f', 6)
                    .arg(s.recalcDelayNs, 0, 'f', 6).arg(s.deltaNs(), 0, 'f', 6).toUtf8());
    return true;
}

QJsonObject PathCompareWidget::stateJson() const {
    return QJsonObject{
        {"path", pathName_}, {"normalSlackNs", normalSlack_}, {"recalcSlackNs", recalcSlack_},
        {"slackDeltaNs", slackDeltaNs()}, {"worstDeltaRow", worstRow_}, {"stages", stages_.size()},
    };
}

}  // namespace app
