#include "app/timing_driver.h"
#include "app/theme.h"

#include <QComboBox>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QRegularExpression>
#include <QSet>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace app {

TimingDriverWidget::TimingDriverWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Timing analysis driver"));
    auto* root = new QVBoxLayout(this);

    auto* bar = new QHBoxLayout();
    bar->addWidget(new QLabel(QStringLiteral("Path group:"), this));
    groupCombo_ = new QComboBox(this);
    groupCombo_->addItem(QStringLiteral("All"));
    groupCombo_->setProperty("api", "ui_timing_driver");
    bar->addWidget(groupCombo_);
    bar->addWidget(new QLabel(QStringLiteral("Max paths:"), this));
    maxSpin_ = new QSpinBox(this);
    maxSpin_->setRange(1, 10000);
    maxSpin_->setValue(50);
    bar->addWidget(maxSpin_);
    bar->addStretch(1);
    root->addLayout(bar);

    table_ = new QTableWidget(0, 6, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Slack (ns)"), QStringLiteral("Startpoint"),
                                       QStringLiteral("Endpoint"), QStringLiteral("Path Group"),
                                       QStringLiteral("End Stage"), QStringLiteral("Clock Skew (ns)")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    root->addWidget(table_, 1);

    connect(groupCombo_, &QComboBox::currentTextChanged, this, [this](const QString& g) {
        groupFilter_ = (g == QStringLiteral("All")) ? QString() : g;
        refill();
    });
    connect(maxSpin_, &QSpinBox::valueChanged, this, [this](int v) {
        maxPaths_ = v;
        refill();
    });
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0 && table_->item(row, 1) && table_->item(row, 2)) {
            emit pathSelected(table_->item(row, 1)->text(), table_->item(row, 2)->text());
        }
    });
}

void TimingDriverWidget::setPaths(const QList<TimingDriverPath>& paths) {
    paths_ = paths;
    std::sort(paths_.begin(), paths_.end(), [](const TimingDriverPath& a, const TimingDriverPath& b) {
        return a.slackNs < b.slackNs;
    });
    QSet<QString> groups;
    for (const TimingDriverPath& p : paths_) if (!p.pathGroup.isEmpty()) groups.insert(p.pathGroup);
    groupCombo_->blockSignals(true);
    groupCombo_->clear();
    groupCombo_->addItem(QStringLiteral("All"));
    QStringList sorted = groups.values();
    sorted.sort();
    groupCombo_->addItems(sorted);
    groupCombo_->blockSignals(false);
    refill();
}

bool TimingDriverWidget::loadPathsFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString text = QString::fromUtf8(f.readAll());
    QList<TimingDriverPath> out;
    // First try OpenSTA report_checks text blocks.
    const QRegularExpression spRe(QStringLiteral("^Startpoint:\\s*(\\S+)"), QRegularExpression::MultilineOption);
    const QRegularExpression epRe(QStringLiteral("^Endpoint:\\s*(\\S+)"), QRegularExpression::MultilineOption);
    const QRegularExpression pgRe(QStringLiteral("^Path Group:\\s*(\\S+)"), QRegularExpression::MultilineOption);
    const QRegularExpression slRe(QStringLiteral("^\\s*(-?\\d+(?:\\.\\d+)?)\\s+slack\\b"), QRegularExpression::MultilineOption);
    if (spRe.match(text).hasMatch() && slRe.match(text).hasMatch()) {
        for (const QString& block : text.split(QStringLiteral("Startpoint:")).mid(1)) {
            const QString chunk = QStringLiteral("Startpoint:") + block;
            auto msp = spRe.match(chunk);
            auto mep = epRe.match(chunk);
            auto mpg = pgRe.match(chunk);
            auto msl = slRe.match(chunk);
            if (msp.hasMatch() && msl.hasMatch()) {
                out.append({msl.captured(1).toDouble(), msp.captured(1), mep.captured(1),
                            mpg.hasMatch() ? mpg.captured(1) : QStringLiteral("default"), QString(), 0.0});
            }
        }
    } else {
        for (const QString& ln : text.split(QLatin1Char('\n'))) {
            const QString t = ln.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')) || t.startsWith(QStringLiteral("slackNs,"))) continue;
            const QStringList c = t.split(QLatin1Char(','));
            if (c.size() < 4) continue;
            bool okS = false;
            const double sl = c[0].trimmed().toDouble(&okS);
            if (!okS) continue;
            out.append({sl, c[1].trimmed(), c[2].trimmed(), c[3].trimmed(),
                        c.size() > 4 ? c[4].trimmed() : QString(),
                        c.size() > 5 ? c[5].trimmed().toDouble() : 0.0});
        }
    }
    if (out.isEmpty()) return false;
    setPaths(out);
    return true;
}

bool TimingDriverWidget::exportCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("slackNs,startpoint,endpoint,pathGroup,endStage,clockSkewNs\n");
    for (const auto& p : paths_)
        f.write(QStringLiteral("%1,%2,%3,%4,%5,%6\n")
                    .arg(p.slackNs, 0, 'f', 4).arg(p.startpoint, p.endpoint, p.pathGroup, p.endStage)
                    .arg(p.clockSkewNs, 0, 'f', 4).toUtf8());
    return true;
}

void TimingDriverWidget::setGroupFilter(const QString& group) {
    groupFilter_ = group;
    const int idx = group.isEmpty() ? 0 : groupCombo_->findText(group);
    if (idx >= 0) groupCombo_->setCurrentIndex(idx);
    refill();
}

void TimingDriverWidget::setMaxPaths(int maxPaths) {
    maxPaths_ = std::max(1, maxPaths);
    maxSpin_->setValue(maxPaths_);
    refill();
}

int TimingDriverWidget::visibleRowCount() const { return table_->rowCount(); }

void TimingDriverWidget::refill() {
    const Theme& t = Theme::current();
    QList<TimingDriverPath> shown;
    for (const TimingDriverPath& p : paths_) {
        if (!groupFilter_.isEmpty() && p.pathGroup != groupFilter_) continue;
        shown.append(p);
        if (shown.size() >= maxPaths_) break;
    }
    table_->setRowCount(shown.size());
    for (int i = 0; i < shown.size(); ++i) {
        const TimingDriverPath& p = shown[i];
        auto* sl = new QTableWidgetItem(QString::number(p.slackNs, 'f', 3));
        sl->setForeground(p.slackNs < 0.0 ? t.fail : t.pass);
        table_->setItem(i, 0, sl);
        table_->setItem(i, 1, new QTableWidgetItem(p.startpoint));
        table_->setItem(i, 2, new QTableWidgetItem(p.endpoint));
        table_->setItem(i, 3, new QTableWidgetItem(p.pathGroup));
        table_->setItem(i, 4, new QTableWidgetItem(p.endStage));
        table_->setItem(i, 5, new QTableWidgetItem(std::isfinite(p.clockSkewNs) ? QString::number(p.clockSkewNs, 'f', 3) : QString()));
    }
}

QJsonObject TimingDriverWidget::stateJson() const {
    return QJsonObject{{"totalPaths", paths_.size()}, {"visiblePaths", visibleRowCount()}, {"groupFilter", groupFilter_}, {"maxPaths", maxPaths_}};
}

}  // namespace app
