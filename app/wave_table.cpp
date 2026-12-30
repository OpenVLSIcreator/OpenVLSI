#include "app/wave_table.h"

#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

WaveTableWidget::WaveTableWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Waveform table"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel("0 points", this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 0, this);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(table_, 1);
}

void WaveTableWidget::setTraces(const QString& xLabel, const std::vector<double>& x,
                                const QStringList& yLabels, const std::vector<std::vector<double>>& ys) {
    xLabel_ = xLabel; x_ = x; yLabels_ = yLabels; ys_ = ys;
    QStringList hdr{xLabel.isEmpty() ? QStringLiteral("x") : xLabel};
    hdr.append(yLabels);
    table_->clear();
    table_->setColumnCount(hdr.size());
    table_->setHorizontalHeaderLabels(hdr);
    table_->setRowCount(static_cast<int>(x.size()));
    for (size_t r = 0; r < x.size(); ++r) {
        table_->setItem(static_cast<int>(r), 0, new QTableWidgetItem(QString::fromStdString(sim::si(x[r]))));
        for (size_t c = 0; c < ys.size(); ++c) {
            const QString txt = r < ys[c].size() ? QString::fromStdString(sim::si(ys[c][r])) : QString();
            table_->setItem(static_cast<int>(r), static_cast<int>(c + 1), new QTableWidgetItem(txt));
        }
    }
    summary_->setText(QStringLiteral("%1 point(s), %2 trace(s)").arg(x.size()).arg(ys.size()));
}

bool WaveTableWidget::loadCsvFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    QString xLbl;
    QStringList yLbls;
    std::vector<double> x;
    std::vector<std::vector<double>> ys;
    for (const QString& raw : lines) {
        const QString ln = raw.trimmed();
        if (ln.isEmpty() || ln.startsWith(QLatin1Char('#'))) continue;
        const QStringList cols = ln.split(QLatin1Char(','));
        if (cols.size() < 2) continue;
        if (xLbl.isEmpty()) {
            xLbl = cols[0].trimmed();
            for (int c = 1; c < cols.size(); ++c) yLbls.append(cols[c].trimmed());
            ys.resize(static_cast<size_t>(yLbls.size()));
            continue;
        }
        bool okX = false;
        const double xv = cols[0].trimmed().toDouble(&okX);
        if (!okX) continue;
        x.push_back(xv);
        for (size_t c = 0; c < ys.size(); ++c) {
            bool okY = false;
            const double yv = (static_cast<int>(c + 1) < cols.size()) ? cols[static_cast<int>(c + 1)].trimmed().toDouble(&okY) : 0.0;
            ys[c].push_back(okY ? yv : 0.0);
        }
    }
    if (x.empty() || yLbls.isEmpty()) return false;
    setTraces(xLbl, x, yLbls, ys);
    return true;
}

bool WaveTableWidget::saveCsvFile(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(exportCsv().toUtf8());
    return true;
}

QString WaveTableWidget::exportCsv() const {
    QStringList lines;
    QStringList hdr{xLabel_.isEmpty() ? QStringLiteral("x") : xLabel_};
    hdr.append(yLabels_);
    lines.append(hdr.join(','));
    for (size_t r = 0; r < x_.size(); ++r) {
        QStringList cells{QString::number(x_[r], 'g', 12)};
        for (size_t c = 0; c < ys_.size(); ++c) {
            cells.append(r < ys_[c].size() ? QString::number(ys_[c][r], 'g', 12) : QString());
        }
        lines.append(cells.join(','));
    }
    return lines.join('\n');
}

int WaveTableWidget::rowCount() const { return table_->rowCount(); }

QJsonObject WaveTableWidget::stateJson() const {
    return QJsonObject{{"rows", rowCount()}, {"traces", yLabels_.size()}};
}

}  // namespace app
