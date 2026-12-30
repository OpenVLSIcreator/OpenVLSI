#include "app/rf_kit_check.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

QList<KitCheckFinding> validateRfPdkKit(const RfKitSpec& spec) {
    QList<KitCheckFinding> out;
    out.append({QStringLiteral("kit_name"), !spec.kitName.trimmed().isEmpty(),
                spec.kitName.trimmed().isEmpty() ? QStringLiteral("Kit name missing") : QStringLiteral("Kit: %1").arg(spec.kitName)});
    for (const QString& req : spec.requiredDevices) {
        const bool ok = spec.availableDevices.contains(req);
        out.append({QStringLiteral("device:%1").arg(req), ok,
                    ok ? QStringLiteral("Device '%1' present").arg(req) : QStringLiteral("Missing required device '%1'").arg(req)});
    }
    const bool fOk = spec.maxFreqGhz > 0.0;
    out.append({QStringLiteral("max_freq"), fOk, fOk ? QStringLiteral("Max freq %1 GHz").arg(spec.maxFreqGhz) : QStringLiteral("maxFreqGhz must be > 0")});
    const bool dOk = spec.actualViaDensity >= spec.minViaDensity;
    out.append({QStringLiteral("via_density"), dOk,
                QStringLiteral("Via density %1 vs min %2").arg(spec.actualViaDensity).arg(spec.minViaDensity)});
    return out;
}

RfKitCheckPanel::RfKitCheckPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("BiCMOS and RF PDK kit checks"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("No kit evaluated"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 3, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Check"), QStringLiteral("Status"), QStringLiteral("Message")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void RfKitCheckPanel::evaluate(const RfKitSpec& spec) {
    findings_ = validateRfPdkKit(spec);
    const Theme& t = Theme::current();
    table_->setRowCount(findings_.size());
    for (int i = 0; i < findings_.size(); ++i) {
        const auto& f = findings_[i];
        table_->setItem(i, 0, new QTableWidgetItem(f.check));
        auto* st = new QTableWidgetItem(f.passed ? QStringLiteral("PASS") : QStringLiteral("FAIL"));
        st->setForeground(f.passed ? t.pass : t.fail);
        table_->setItem(i, 1, st);
        table_->setItem(i, 2, new QTableWidgetItem(f.message));
    }
    summary_->setText(QStringLiteral("%1 check(s), %2 failure(s)").arg(findings_.size()).arg(failureCount()));
}

bool RfKitCheckPanel::loadKitJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const auto o = doc.object();
    RfKitSpec spec;
    spec.kitName = o.value(QStringLiteral("kitName")).toString();
    for (const auto& v : o.value(QStringLiteral("requiredDevices")).toArray()) spec.requiredDevices.append(v.toString());
    for (const auto& v : o.value(QStringLiteral("availableDevices")).toArray()) spec.availableDevices.append(v.toString());
    spec.maxFreqGhz = o.value(QStringLiteral("maxFreqGhz")).toDouble();
    spec.minViaDensity = o.value(QStringLiteral("minViaDensity")).toDouble();
    spec.actualViaDensity = o.value(QStringLiteral("actualViaDensity")).toDouble();
    evaluate(spec);
    return true;
}

bool RfKitCheckPanel::loadAvailableDevicesFromSpice(const QString& path, RfKitSpec* spec) const {
    if (!spec) return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QRegularExpression re(QStringLiteral("^\\s*\\.(?:model|subckt)\\s+([A-Za-z0-9_]+)"), QRegularExpression::CaseInsensitiveOption);
    bool any = false;
    for (const QString& ln : QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'))) {
        if (auto m = re.match(ln); m.hasMatch()) {
            const QString name = m.captured(1);
            if (!spec->availableDevices.contains(name)) spec->availableDevices.append(name);
            any = true;
        }
    }
    return any;
}

int RfKitCheckPanel::failureCount() const {
    int n = 0;
    for (const auto& f : findings_) if (!f.passed) ++n;
    return n;
}

QJsonObject RfKitCheckPanel::stateJson() const {
    return QJsonObject{{"checks", findings_.size()}, {"failures", failureCount()}};
}

}  // namespace app
