#include "app/pg_pattern_view.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

PgPatternDiagramWidget::PgPatternDiagramWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("PG pattern and UPF intent diagram"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 PG stripes, 0 domains"), this);
    root->addWidget(summary_);

    auto* split = new QSplitter(Qt::Horizontal, this);
    stripeTable_ = new QTableWidget(0, 4, split);
    stripeTable_->setHorizontalHeaderLabels({QStringLiteral("Net"), QStringLiteral("Layer"),
                                             QStringLiteral("Width (um)"), QStringLiteral("Pitch (um)")});
    stripeTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);

    intentTable_ = new QTableWidget(0, 3, split);
    intentTable_->setHorizontalHeaderLabels({QStringLiteral("Domain"), QStringLiteral("Power"), QStringLiteral("Ground")});
    intentTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(split, 1);

    connect(intentTable_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0 && row < intent_.domains.size()) selectDomain(intent_.domains[row].name);
    });
}

void PgPatternDiagramWidget::setData(const QList<PgStripeSpec>& stripes, const PowerIntentModel& intent) {
    stripes_ = stripes;
    intent_ = intent;
    stripeTable_->setRowCount(stripes_.size());
    for (int i = 0; i < stripes_.size(); ++i) {
        const PgStripeSpec& s = stripes_[i];
        stripeTable_->setItem(i, 0, new QTableWidgetItem(s.netName));
        stripeTable_->setItem(i, 1, new QTableWidgetItem(s.layer));
        stripeTable_->setItem(i, 2, new QTableWidgetItem(QString::number(s.widthUm, 'f', 2)));
        stripeTable_->setItem(i, 3, new QTableWidgetItem(QString::number(s.pitchUm, 'f', 2)));
    }
    intentTable_->setRowCount(intent_.domains.size());
    for (int i = 0; i < intent_.domains.size(); ++i) {
        const PowerDomain& d = intent_.domains[i];
        intentTable_->setItem(i, 0, new QTableWidgetItem(d.name));
        intentTable_->setItem(i, 1, new QTableWidgetItem(d.supplyNet));
        intentTable_->setItem(i, 2, new QTableWidgetItem(d.groundNet));
    }
    summary_->setText(QStringLiteral("%1 PG stripe(s), %2 domain(s)").arg(stripes_.size()).arg(intent_.domains.size()));
}

bool PgPatternDiagramWidget::loadConfigJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const auto root = doc.object();
    QList<PgStripeSpec> ss;
    for (const auto& v : root.value(QStringLiteral("stripes")).toArray()) {
        const auto o = v.toObject();
        ss.append({o.value(QStringLiteral("net")).toString(), o.value(QStringLiteral("layer")).toString(),
                   o.value(QStringLiteral("widthUm")).toDouble(), o.value(QStringLiteral("pitchUm")).toDouble(),
                   o.value(QStringLiteral("isPower")).toBool(true)});
    }
    PowerIntentModel model;
    for (const auto& v : root.value(QStringLiteral("domains")).toArray()) {
        const auto o = v.toObject();
        model.domains.append({o.value(QStringLiteral("name")).toString(),
                              o.value(QStringLiteral("supplyNet")).toString(),
                              o.value(QStringLiteral("groundNet")).toString(), {}, false, QStringLiteral("0"), false});
    }
    if (ss.isEmpty() && model.domains.isEmpty()) return false;
    setData(ss, model);
    return true;
}

bool PgPatternDiagramWidget::exportOpenRoadPdngenTcl(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QString out = QStringLiteral("# Neutral OpenROAD PDN grid stripes\n");
    for (const auto& s : stripes_) {
        out += QStringLiteral("add_pdn_stripe -grid stdcell_grid -layer {%1} -width %2 -pitch %3 -nets {%4}\n")
                   .arg(s.layer).arg(s.widthUm).arg(s.pitchUm).arg(s.netName);
    }
    f.write(out.toUtf8());
    return true;
}

void PgPatternDiagramWidget::selectDomain(const QString& domainName) {
    selectedDomain_ = domainName;
    for (int i = 0; i < intent_.domains.size(); ++i) {
        if (intent_.domains[i].name == domainName) {
            intentTable_->selectRow(i);
            break;
        }
    }
    emit domainSelected(selectedDomain_);
}

QJsonObject PgPatternDiagramWidget::stateJson() const {
    QJsonArray ss;
    for (const PgStripeSpec& s : stripes_) {
        ss.append(QJsonObject{{"net", s.netName}, {"layer", s.layer}, {"widthUm", s.widthUm}, {"pitchUm", s.pitchUm}, {"isPower", s.isPower}});
    }
    return QJsonObject{
        {"stripes", ss},
        {"selectedDomain", selectedDomain_},
        {"intent", intent_.toJson()},
    };
}

}  // namespace app
