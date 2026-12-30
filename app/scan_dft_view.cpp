#include "app/scan_dft_view.h"

#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace app {

bool ScanDftViewWidget::loadScanDefFile(const QString& defPath) {
    QFile f(defPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString text = QString::fromUtf8(f.readAll());
    const int secStart = text.indexOf(QStringLiteral("SCANCHAINS"));
    if (secStart < 0) return false;
    const int secEnd = text.indexOf(QStringLiteral("END SCANCHAINS"), secStart);
    const QString body = (secEnd > secStart) ? text.mid(secStart, secEnd - secStart) : text.mid(secStart);
    const QRegularExpression chainRe(QStringLiteral("-\\s+(\\S+)([^;]+);"));
    const QRegularExpression startRe(QStringLiteral("\\+\\s*START\\s+PIN\\s+(\\S+)"));
    const QRegularExpression stopRe(QStringLiteral("\\+\\s*STOP\\s+PIN\\s+(\\S+)"));
    const QRegularExpression flopRe(QStringLiteral("(?:FLOATING|ORDERED)\\s+([A-Za-z0-9_\\[\\]\\\\/$.]+)"));
    QList<ScanChainSpec> out;
    auto it = chainRe.globalMatch(body);
    while (it.hasNext()) {
        const auto m = it.next();
        ScanChainSpec sc;
        sc.name = m.captured(1);
        const QString spec = m.captured(2);
        if (auto ms = startRe.match(spec); ms.hasMatch()) sc.scanIn = ms.captured(1);
        if (auto mp = stopRe.match(spec); mp.hasMatch()) sc.scanOut = mp.captured(1);
        auto fi = flopRe.globalMatch(spec);
        while (fi.hasNext()) sc.flops.append(fi.next().captured(1));
        sc.externalChannels = 1;
        out.append(std::move(sc));
    }
    if (out.isEmpty()) return false;
    setChains(out);
    return true;
}

ScanDftViewWidget::ScanDftViewWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Scan and DFT visualization"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 chains, 0 flops"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 5, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Chain"), QStringLiteral("Scan In"), QStringLiteral("Scan Out"), QStringLiteral("Flops"), QStringLiteral("Path")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void ScanDftViewWidget::setChains(const QList<ScanChainSpec>& chains) {
    chains_ = chains;
    table_->setRowCount(chains_.size());
    for (int i = 0; i < chains_.size(); ++i) {
        const ScanChainSpec& c = chains_[i];
        table_->setItem(i, 0, new QTableWidgetItem(c.name));
        table_->setItem(i, 1, new QTableWidgetItem(c.scanIn));
        table_->setItem(i, 2, new QTableWidgetItem(c.scanOut));
        table_->setItem(i, 3, new QTableWidgetItem(QString::number(c.flops.size())));
        table_->setItem(i, 4, new QTableWidgetItem(c.scanIn + " -> " + c.flops.join(" -> ") + " -> " + c.scanOut));
    }
    summary_->setText(QStringLiteral("%1 chain(s), %2 flop(s), avg depth %3 flops/ch")
                          .arg(chains_.size()).arg(totalFlops()).arg(compressionRatio(), 0, 'f', 2));
}

int ScanDftViewWidget::totalFlops() const {
    int sum = 0;
    for (const ScanChainSpec& c : chains_) sum += c.flops.size();
    return sum;
}

double ScanDftViewWidget::compressionRatio() const {
    if (chains_.isEmpty()) return 1.0;
    int ext = 0;
    for (const ScanChainSpec& c : chains_) ext += std::max(1, c.externalChannels);
    return static_cast<double>(totalFlops()) / static_cast<double>(std::max(1, ext));
}

QJsonObject ScanDftViewWidget::stateJson() const {
    return QJsonObject{{"chains", chains_.size()}, {"totalFlops", totalFlops()}, {"compressionRatio", compressionRatio()}};
}

}  // namespace app
