#include "app/exploration_form.h"

#include <QFile>
#include <QFormLayout>
#include <QHeaderView>
#include <QProcess>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryFile>
#include <QVBoxLayout>
#include <algorithm>
#include <numeric>
#include <random>

namespace app {

QVector<QMap<QString, double>> ExplorationFormWidget::generateCartesian() const {
    if (params_.isEmpty()) return {};
    QVector<QMap<QString, double>> out{QMap<QString, double>{}};
    for (const auto& p : params_) {
        const int n = std::max(1, p.steps);
        QVector<QMap<QString, double>> next;
        next.reserve(out.size() * n);
        for (const auto& base : out) {
            for (int k = 0; k < n; ++k) {
                QMap<QString, double> row = base;
                const double val = (n == 1) ? p.minVal : p.minVal + (p.maxVal - p.minVal) * static_cast<double>(k) / static_cast<double>(n - 1);
                row.insert(p.name, val);
                next.push_back(std::move(row));
            }
        }
        out = std::move(next);
    }
    return out;
}

QVector<QMap<QString, double>> ExplorationFormWidget::generateLhs(int samples, uint32_t seed) const {
    if (params_.isEmpty() || samples <= 0) return {};
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    QVector<QMap<QString, double>> out(samples);
    for (const auto& p : params_) {
        std::vector<int> perm(samples);
        std::iota(perm.begin(), perm.end(), 0);
        std::shuffle(perm.begin(), perm.end(), rng);
        for (int i = 0; i < samples; ++i) {
            const double u = (static_cast<double>(perm[i]) + uni(rng)) / static_cast<double>(samples);
            out[i].insert(p.name, p.minVal + u * (p.maxVal - p.minVal));
        }
    }
    return out;
}

bool ExplorationFormWidget::runBatchCsv(const QString& templateDeckPath, const QString& outCsvPath,
                                        const QVector<QMap<QString, double>>& points,
                                        const QString& treespiceBin) {
    QFile tmpl(templateDeckPath);
    if (!tmpl.open(QIODevice::ReadOnly | QIODevice::Text) || points.isEmpty()) return false;
    QString exe = QStandardPaths::findExecutable(treespiceBin);
    if (exe.isEmpty() && QFile::exists(treespiceBin)) exe = treespiceBin;
    if (exe.isEmpty()) return false;
    const QString text = QString::fromUtf8(tmpl.readAll());
    QFile out(outCsvPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) return false;

    QStringList keys;
    for (const auto& p : params_) keys.append(p.name);
    out.write((QStringLiteral("run,") + keys.join(QLatin1Char(',')) + QStringLiteral(",status,summary\n")).toUtf8());
    bool allOk = true;
    for (int i = 0; i < points.size(); ++i) {
        QString deck = text;
        QStringList vals;
        for (const QString& k : keys) {
            const double v = points[i].value(k);
            deck.replace(QLatin1Char('{') + k + QLatin1Char('}'), QString::number(v, 'g', 12));
            vals.append(QString::number(v, 'g', 12));
        }
        QTemporaryFile tf(QStringLiteral("XXXXXX.sp"));
        if (!tf.open()) { allOk = false; continue; }
        tf.write(deck.toUtf8());
        tf.flush();
        QProcess proc;
        proc.start(exe, {tf.fileName()});
        const bool ok = proc.waitForFinished(30000) && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
        if (!ok) allOk = false;
        const QString sum = QString::fromUtf8(proc.readAllStandardOutput()).simplified().replace(QLatin1Char(','), QLatin1Char(';')).left(200);
        out.write((QString::number(i) + QLatin1Char(',') + vals.join(QLatin1Char(',')) + QLatin1Char(',') +
                   (ok ? QStringLiteral("ok") : QStringLiteral("fail")) + QLatin1Char(',') + sum + QLatin1Char('\n')).toUtf8());
    }
    return allOk;
}

ExplorationFormWidget::ExplorationFormWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Exploration and variation form"));
    auto* root = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    mcSpin_ = new QSpinBox(this);
    mcSpin_->setRange(1, 1000000);
    mcSpin_->setValue(100);
    mcSpin_->setProperty("api", "ui_exploration_form");
    form->addRow(QStringLiteral("Monte Carlo samples"), mcSpin_);
    root->addLayout(form);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Parameter"), QStringLiteral("Min"), QStringLiteral("Max"), QStringLiteral("Steps")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void ExplorationFormWidget::setParams(const QList<SweepParam>& params, int mcSamples) {
    params_ = params;
    mcSpin_->setValue(std::max(1, mcSamples));
    table_->setRowCount(params_.size());
    for (int i = 0; i < params_.size(); ++i) {
        const auto& p = params_[i];
        table_->setItem(i, 0, new QTableWidgetItem(p.name));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(p.minVal)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(p.maxVal)));
        table_->setItem(i, 3, new QTableWidgetItem(QString::number(p.steps)));
    }
}

int ExplorationFormWidget::totalSweepPoints() const {
    if (params_.isEmpty()) return 0;
    int prod = 1;
    for (const auto& p : params_) prod *= std::max(1, p.steps);
    return prod;
}

QJsonObject ExplorationFormWidget::stateJson() const {
    return QJsonObject{{"params", params_.size()}, {"sweepPoints", totalSweepPoints()}, {"mcSamples", mcSpin_->value()}};
}

}  // namespace app
