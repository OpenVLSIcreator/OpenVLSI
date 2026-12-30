#include "app/si_delay_panel.h"
#include "flow/crosstalk.h"

#include <QCheckBox>
#include <QHeaderView>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <exception>

namespace app {

bool SiDelayPanel::loadSpef(const QString& spefPath, double driverOhm) {
    try {
        const flow::Spef spef = flow::readSpef(spefPath.toStdString());
        QList<SiDelayRow> next;
        next.reserve(static_cast<int>(spef.nets.size()));
        for (const auto& net : spef.nets) {
            double cCouplePf = 0.0;
            for (const auto& [idx, cPf] : net.coupling) {
                (void)idx;
                cCouplePf += cPf;
            }
            const double rEff = std::max(0.0, driverOhm) + 0.5 * std::max(0.0, net.resistance);
            // Elmore delay estimates: ps = ohm * pF (0.693 ln2 factor for 50% threshold).
            const double basePs = 0.693 * rEff * std::max(0.0, net.ground);
            const double ccsPs = 0.693 * rEff * (std::max(0.0, net.ground) + cCouplePf);
            const double xtalkPs = 0.693 * rEff * cCouplePf;  // worst-case Miller factor delta (+1x)
            next.push_back({QString::fromStdString(net.name), basePs, ccsPs, xtalkPs});
        }
        std::sort(next.begin(), next.end(), [](const SiDelayRow& a, const SiDelayRow& b) {
            return (a.ccsDelayPs + a.crosstalkDeltaPs) > (b.ccsDelayPs + b.crosstalkDeltaPs);
        });
        setRows(next);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

SiDelayPanel::SiDelayPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("SI and waveform-aware delay panel"));
    auto* root = new QVBoxLayout(this);
    ewmBox_ = new QCheckBox(QStringLiteral("Enable EWM waveform-aware delay"), this);
    ewmBox_->setChecked(true);
    ewmBox_->setProperty("api", "ui_si_delay");
    root->addWidget(ewmBox_);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Net"), QStringLiteral("NLDM (ps)"), QStringLiteral("CCS/EWM (ps)"), QStringLiteral("Crosstalk dT (ps)")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
    connect(ewmBox_, &QCheckBox::toggled, this, [this] { refill(); });
}

void SiDelayPanel::setRows(const QList<SiDelayRow>& rows) { rows_ = rows; refill(); }
void SiDelayPanel::setEwmEnabled(bool on) { ewmBox_->setChecked(on); }
bool SiDelayPanel::ewmEnabled() const { return ewmBox_->isChecked(); }

double SiDelayPanel::worstEffectiveDelayPs() const {
    double worst = 0.0;
    for (const auto& r : rows_) {
        const double base = ewmEnabled() ? r.ccsDelayPs : r.nldmDelayPs;
        worst = std::max(worst, base + r.crosstalkDeltaPs);
    }
    return worst;
}

void SiDelayPanel::refill() {
    table_->setRowCount(rows_.size());
    for (int i = 0; i < rows_.size(); ++i) {
        const auto& r = rows_[i];
        table_->setItem(i, 0, new QTableWidgetItem(r.netName));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(r.nldmDelayPs, 'f', 2)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(ewmEnabled() ? r.ccsDelayPs : r.nldmDelayPs, 'f', 2)));
        table_->setItem(i, 3, new QTableWidgetItem(QString::number(r.crosstalkDeltaPs, 'f', 2)));
    }
}

QJsonObject SiDelayPanel::stateJson() const {
    return QJsonObject{{"nets", rows_.size()}, {"ewmEnabled", ewmEnabled()}, {"worstDelayPs", worstEffectiveDelayPs()}};
}

}  // namespace app
