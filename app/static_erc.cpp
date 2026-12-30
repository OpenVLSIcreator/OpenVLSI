#include "app/static_erc.h"
#include "app/theme.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace app {

QJsonObject ErcViolation::toJson() const {
    return QJsonObject{{"mode", mode}, {"rule", rule}, {"device", device}, {"net", net}, {"detail", detail}};
}

QList<ErcViolation> runStaticErc(const QList<MosDevice>& devices,
                                 const QList<PowerMode>& modes,
                                 double wellForwardTolV) {
    QList<ErcViolation> out;
    for (const PowerMode& pm : modes) {
        const auto& vmap = pm.netVoltages;
        for (const MosDevice& d : devices) {
            // 1. Floating gate
            if (!vmap.contains(d.gateNet)) {
                out.append({pm.name, "floating_gate", d.name, d.gateNet,
                            QStringLiteral("Gate net '%1' has no driven voltage in mode '%2'.").arg(d.gateNet, pm.name)});
                continue;
            }
            const double vg = vmap.value(d.gateNet);
            const bool hasS = vmap.contains(d.sourceNet);
            const bool hasD = vmap.contains(d.drainNet);
            const bool hasB = vmap.contains(d.bulkNet);

            // 2. Gate-oxide overvoltage
            if (hasS && std::fabs(vg - vmap.value(d.sourceNet)) > d.maxVgsAbs) {
                out.append({pm.name, "overvoltage", d.name, d.gateNet,
                            QStringLiteral("|Vgs|=%1 V exceeds limit %2 V").arg(std::fabs(vg - vmap.value(d.sourceNet)), 0, 'f', 3).arg(d.maxVgsAbs, 0, 'f', 3)});
            } else if (hasD && std::fabs(vg - vmap.value(d.drainNet)) > d.maxVgsAbs) {
                out.append({pm.name, "overvoltage", d.name, d.gateNet,
                            QStringLiteral("|Vgd|=%1 V exceeds limit %2 V").arg(std::fabs(vg - vmap.value(d.drainNet)), 0, 'f', 3).arg(d.maxVgsAbs, 0, 'f', 3)});
            }

            // 3. Pass-gate Vth drop (NMOS passing high > Vg - Vth, PMOS passing low < Vg + |Vth|)
            if (hasS && hasD) {
                const double hi = std::max(vmap.value(d.sourceNet), vmap.value(d.drainNet));
                const double lo = std::min(vmap.value(d.sourceNet), vmap.value(d.drainNet));
                if (!d.isPmos && hi > vg + 1e-6 && lo < vg && (hi - vg) < d.vthMag) {
                    out.append({pm.name, "pass_gate_vth", d.name, d.sourceNet,
                                QStringLiteral("NMOS pass-gate high level suffers Vth drop (~%1 V).").arg(d.vthMag, 0, 'f', 2)});
                } else if (d.isPmos && lo < vg - 1e-6 && hi > vg && (vg - lo) < d.vthMag) {
                    out.append({pm.name, "pass_gate_vth", d.name, d.sourceNet,
                                QStringLiteral("PMOS pass-gate low level suffers |Vth| drop (~%1 V).").arg(d.vthMag, 0, 'f', 2)});
                }
            }

            // 4. Bulk / well forward bias
            if (hasB) {
                const double vb = vmap.value(d.bulkNet);
                for (const QString& tn : {d.sourceNet, d.drainNet}) {
                    if (!vmap.contains(tn)) continue;
                    const double vt = vmap.value(tn);
                    const bool fwd = d.isPmos ? (vt - vb > wellForwardTolV) : (vb - vt > wellForwardTolV);
                    if (fwd) {
                        out.append({pm.name, "well_bias", d.name, d.bulkNet,
                                    QStringLiteral("Junction forward-biased between %1 (%2 V) and bulk %3 (%4 V).")
                                        .arg(tn).arg(vt, 0, 'f', 3).arg(d.bulkNet).arg(vb, 0, 'f', 3)});
                        break;
                    }
                }
            }
        }
    }
    return out;
}

StaticErcWidget::StaticErcWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Static ERC matrix"));
    auto* root = new QVBoxLayout(this);
    auto* top = new QHBoxLayout();
    modeFilter_ = new QComboBox(this);
    modeFilter_->addItem("All modes");
    summary_ = new QLabel("0 violations", this);
    top->addWidget(new QLabel("Power mode:", this));
    top->addWidget(modeFilter_);
    top->addWidget(summary_, 1);
    root->addLayout(top);

    table_ = new QTableWidget(0, 5, this);
    table_->setHorizontalHeaderLabels({"Mode", "Rule", "Device", "Net", "Detail"});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(table_, 1);

    connect(modeFilter_, &QComboBox::currentTextChanged, this, [this] { refill(); });
}

void StaticErcWidget::setResults(const QList<ErcViolation>& violations) {
    violations_ = violations;
    modeFilter_->blockSignals(true);
    modeFilter_->clear();
    modeFilter_->addItem("All modes");
    QStringList seen;
    for (const ErcViolation& v : violations_) {
        if (!seen.contains(v.mode)) { seen.append(v.mode); modeFilter_->addItem(v.mode); }
    }
    modeFilter_->blockSignals(false);
    refill();
}

void StaticErcWidget::setModeFilter(const QString& mode) {
    const int idx = modeFilter_->findText(mode.isEmpty() ? "All modes" : mode);
    if (idx >= 0) modeFilter_->setCurrentIndex(idx);
}

int StaticErcWidget::visibleRowCount() const { return table_->rowCount(); }

void StaticErcWidget::refill() {
    const QString f = modeFilter_->currentIndex() <= 0 ? QString() : modeFilter_->currentText();
    QList<ErcViolation> vis;
    for (const ErcViolation& v : violations_) if (f.isEmpty() || v.mode == f) vis.append(v);
    table_->setRowCount(vis.size());
    const Theme& t = Theme::current();
    for (int i = 0; i < vis.size(); ++i) {
        table_->setItem(i, 0, new QTableWidgetItem(vis[i].mode));
        auto* ri = new QTableWidgetItem(vis[i].rule);
        ri->setForeground(t.fail);
        table_->setItem(i, 1, ri);
        table_->setItem(i, 2, new QTableWidgetItem(vis[i].device));
        table_->setItem(i, 3, new QTableWidgetItem(vis[i].net));
        table_->setItem(i, 4, new QTableWidgetItem(vis[i].detail));
    }
    summary_->setText(QStringLiteral("%1 violation(s) shown (%2 total)").arg(vis.size()).arg(violations_.size()));
}

QJsonObject StaticErcWidget::stateJson() const {
    QJsonArray arr;
    for (const ErcViolation& v : violations_) arr.append(v.toJson());
    return QJsonObject{{"total", violations_.size()}, {"visible", visibleRowCount()}, {"violations", arr}};
}

}  // namespace app
