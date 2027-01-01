#include "app/corner_perf.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace app {

bool CornerPerfWidget::exportCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("corner,metric,value,pass,margin\n");
    for (const auto& r : rows_) {
        f.write(QStringLiteral("%1,%2,%3,%4,%5\n")
                    .arg(r.corner, r.metric).arg(r.value, 0, 'g', 10)
                    .arg(r.pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"))
                    .arg(r.margin, 0, 'g', 10).toUtf8());
    }
    return true;
}

bool CornerPerfWidget::saveJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonArray carr, sarr, rarr;
    for (const auto& c : corners_)
        carr.append(QJsonObject{{"name", c.name}, {"process", c.process}, {"voltage", c.voltage}, {"tempC", c.tempC}, {"enabled", c.enabled}});
    for (const auto& s : specs_) {
        QJsonObject o{{"metric", s.metric}};
        if (s.target) o.insert("target", *s.target);
        if (s.lower) o.insert("lower", *s.lower);
        if (s.upper) o.insert("upper", *s.upper);
        sarr.append(o);
    }
    for (const auto& r : rows_)
        rarr.append(QJsonObject{{"corner", r.corner}, {"metric", r.metric}, {"value", r.value}});
    f.write(QJsonDocument(QJsonObject{{"corners", carr}, {"specs", sarr}, {"values", rarr}}).toJson(QJsonDocument::Indented));
    return true;
}

bool CornerPerfWidget::loadJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const QJsonObject root = doc.object();
    QList<CornerDef> cs;
    for (const auto& v : root.value("corners").toArray()) {
        const auto o = v.toObject();
        cs.append({o.value("name").toString(), o.value("process").toString(), o.value("voltage").toDouble(1.2), o.value("tempC").toDouble(27.0), o.value("enabled").toBool(true)});
    }
    QList<PerfSpec> ss;
    for (const auto& v : root.value("specs").toArray()) {
        const auto o = v.toObject();
        PerfSpec ps{o.value("metric").toString(), std::nullopt, std::nullopt, std::nullopt};
        if (o.contains("target")) ps.target = o.value("target").toDouble();
        if (o.contains("lower")) ps.lower = o.value("lower").toDouble();
        if (o.contains("upper")) ps.upper = o.value("upper").toDouble();
        ss.append(ps);
    }
    QMap<QString, QMap<QString, double>> vals;
    for (const auto& v : root.value("values").toArray()) {
        const auto o = v.toObject();
        vals[o.value("corner").toString()][o.value("metric").toString()] = o.value("value").toDouble();
    }
    if (cs.isEmpty()) return false;
    setData(cs, ss, vals);
    return true;
}

QList<CornerResultRow> evaluateCorners(const QList<CornerDef>& corners,
                                       const QList<PerfSpec>& specs,
                                       const QMap<QString, QMap<QString, double>>& values) {
    QList<CornerResultRow> out;
    for (const CornerDef& c : corners) {
        if (!c.enabled) continue;
        const auto m = values.value(c.name);
        for (const PerfSpec& s : specs) {
            CornerResultRow r;
            r.corner = c.name;
            r.metric = s.metric;
            if (!m.contains(s.metric) || !std::isfinite(m.value(s.metric))) {
                r.value = std::numeric_limits<double>::quiet_NaN();
                r.pass = false;
                r.margin = -std::numeric_limits<double>::infinity();
            } else {
                r.value = m.value(s.metric);
                double bestM = std::numeric_limits<double>::infinity();
                if (s.lower) bestM = std::min(bestM, r.value - *s.lower);
                if (s.upper) bestM = std::min(bestM, *s.upper - r.value);
                r.margin = std::isfinite(bestM) ? bestM : 0.0;
                r.pass = (!s.lower || r.value >= *s.lower) && (!s.upper || r.value <= *s.upper);
            }
            out.append(r);
        }
    }
    return out;
}

CornerPerfWidget::CornerPerfWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Corner performance measurements"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("No corner results loaded"), this);
    root->addWidget(summary_);
    auto* split = new QSplitter(Qt::Vertical, this);
    cornersTable_ = new QTableWidget(0, 5, split);
    cornersTable_->setHorizontalHeaderLabels({"Corner", "Process", "V", "Temp (C)", "Enabled"});
    cornersTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    cornersTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    perfTable_ = new QTableWidget(0, 5, split);
    perfTable_->setHorizontalHeaderLabels({"Corner", "Metric", "Value", "Margin", "Status"});
    perfTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    perfTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(split, 1);
}

void CornerPerfWidget::setData(const QList<CornerDef>& corners,
                               const QList<PerfSpec>& specs,
                               const QMap<QString, QMap<QString, double>>& values) {
    corners_ = corners;
    specs_ = specs;
    rows_ = evaluateCorners(corners, specs, values);
    failCount_ = 0;
    const Theme& t = Theme::current();

    cornersTable_->setRowCount(corners.size());
    for (int i = 0; i < corners.size(); ++i) {
        const CornerDef& c = corners[i];
        cornersTable_->setItem(i, 0, new QTableWidgetItem(c.name));
        cornersTable_->setItem(i, 1, new QTableWidgetItem(c.process));
        cornersTable_->setItem(i, 2, new QTableWidgetItem(std::isfinite(c.voltage) ? QString::number(c.voltage, 'g', 5) : QString()));
        cornersTable_->setItem(i, 3, new QTableWidgetItem(std::isfinite(c.tempC) ? QString::number(c.tempC, 'g', 5) : QString()));
        cornersTable_->setItem(i, 4, new QTableWidgetItem(c.enabled ? "yes" : "no"));
    }

    perfTable_->setRowCount(rows_.size());
    for (int i = 0; i < rows_.size(); ++i) {
        const CornerResultRow& r = rows_[i];
        if (!r.pass) ++failCount_;
        perfTable_->setItem(i, 0, new QTableWidgetItem(r.corner));
        perfTable_->setItem(i, 1, new QTableWidgetItem(r.metric));
        perfTable_->setItem(i, 2, new QTableWidgetItem(std::isfinite(r.value) ? QString::number(r.value, 'g', 8) : "missing"));
        perfTable_->setItem(i, 3, new QTableWidgetItem(std::isfinite(r.margin) ? QString::number(r.margin, 'g', 6) : ""));
        auto* st = new QTableWidgetItem(r.pass ? "PASS" : "FAIL");
        st->setForeground(r.pass ? t.pass : t.fail);
        perfTable_->setItem(i, 4, st);
    }
    summary_->setText(QStringLiteral("%1 corner(s), %2 measurement(s), %3 failure(s)")
                          .arg(corners.size()).arg(rows_.size()).arg(failCount_));
    summary_->setStyleSheet(QStringLiteral("color: %1;").arg((failCount_ == 0 ? t.pass : t.fail).name()));
}

QJsonObject CornerPerfWidget::stateJson() const {
    QJsonArray arr;
    for (const CornerResultRow& r : rows_) {
        arr.append(QJsonObject{
            {"corner", r.corner}, {"metric", r.metric},
            {"value", std::isfinite(r.value) ? QJsonValue(r.value) : QJsonValue::Null},
            {"margin", std::isfinite(r.margin) ? QJsonValue(r.margin) : QJsonValue::Null},
            {"pass", r.pass},
        });
    }
    return QJsonObject{{"corners", corners_.size()}, {"rows", arr}, {"failCount", failCount_}};
}

}  // namespace app
