#include "app/txn_analyzer.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace app {

TxnAnalyzerWidget::TxnAnalyzerWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Transaction analyzer"));
    auto* root = new QVBoxLayout(this);
    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(QStringLiteral("Filter stream or label..."));
    filter_->setProperty("api", "ui_txn_analyzer");
    root->addWidget(filter_);
    table_ = new QTableWidget(0, 6, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Index"), QStringLiteral("BeginTime (ns)"), QStringLiteral("EndTime (ns)"),
                                       QStringLiteral("Label"), QStringLiteral("Row"), QStringLiteral("Stream")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
    connect(filter_, &QLineEdit::textChanged, this, [this] { refill(); });
}

void TxnAnalyzerWidget::setRecords(const QList<TxnRecord>& records) { records_ = records; refill(); }

bool TxnAnalyzerWidget::loadRecordsFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QByteArray raw = f.readAll();
    QList<TxnRecord> out;
    if (path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
        for (const auto& v : doc.array()) {
            const auto o = v.toObject();
            out.append({o.value(QStringLiteral("index")).toInt(),
                        o.value(QStringLiteral("beginTimeNs")).toDouble(),
                        o.value(QStringLiteral("endTimeNs")).toDouble(),
                        o.value(QStringLiteral("label")).toString(),
                        o.value(QStringLiteral("row")).toInt(),
                        o.value(QStringLiteral("stream")).toString()});
        }
    } else {
        for (const QString& ln : QString::fromUtf8(raw).split(QLatin1Char('\n'))) {
            const QString t = ln.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')) || t.startsWith(QStringLiteral("index,"))) continue;
            const QStringList cols = t.split(QLatin1Char(','));
            if (cols.size() < 6) continue;
            bool okI = false, okB = false, okE = false, okR = false;
            TxnRecord rec{cols[0].trimmed().toInt(&okI), cols[1].trimmed().toDouble(&okB),
                          cols[2].trimmed().toDouble(&okE), cols[3].trimmed(),
                          cols[4].trimmed().toInt(&okR), cols[5].trimmed()};
            if (okI && okB && okE && okR && rec.endTimeNs >= rec.beginTimeNs) out.append(rec);
        }
    }
    if (out.isEmpty()) return false;
    setRecords(out);
    return true;
}

bool TxnAnalyzerWidget::exportCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("index,beginTimeNs,endTimeNs,label,row,stream\n");
    for (const auto& r : records_) {
        f.write(QStringLiteral("%1,%2,%3,%4,%5,%6\n")
                    .arg(r.index).arg(r.beginTimeNs, 0, 'f', 3).arg(r.endTimeNs, 0, 'f', 3)
                    .arg(r.label).arg(r.row).arg(r.stream).toUtf8());
    }
    return true;
}

double TxnAnalyzerWidget::averageLatencyNs() const {
    if (records_.isEmpty()) return 0.0;
    double s = 0.0;
    for (const auto& r : records_) s += (r.endTimeNs - r.beginTimeNs);
    return s / static_cast<double>(records_.size());
}

double TxnAnalyzerWidget::maxLatencyNs() const {
    double m = 0.0;
    for (const auto& r : records_) m = std::max(m, r.endTimeNs - r.beginTimeNs);
    return m;
}

void TxnAnalyzerWidget::setFilter(const QString& text) { filter_->setText(text); }
int TxnAnalyzerWidget::visibleCount() const { return table_->rowCount(); }

void TxnAnalyzerWidget::refill() {
    const QString q = filter_->text().trimmed();
    QList<TxnRecord> shown;
    for (const TxnRecord& r : records_) {
        if (!q.isEmpty() && !r.label.contains(q, Qt::CaseInsensitive) && !r.stream.contains(q, Qt::CaseInsensitive)) continue;
        shown.append(r);
    }
    table_->setRowCount(shown.size());
    for (int i = 0; i < shown.size(); ++i) {
        const TxnRecord& r = shown[i];
        table_->setItem(i, 0, new QTableWidgetItem(QString::number(r.index)));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(r.beginTimeNs, 'f', 3)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(r.endTimeNs, 'f', 3)));
        table_->setItem(i, 3, new QTableWidgetItem(r.label));
        table_->setItem(i, 4, new QTableWidgetItem(QString::number(r.row)));
        table_->setItem(i, 5, new QTableWidgetItem(r.stream));
    }
}

QJsonObject TxnAnalyzerWidget::stateJson() const {
    return QJsonObject{{"total", records_.size()}, {"visible", visibleCount()}, {"filter", filter_->text()}};
}

}  // namespace app
