#include "app/visual_modes.h"

#include <QComboBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QVBoxLayout>

namespace app {

QString visualModeName(VisualModeKind m) {
    switch (m) {
        case VisualModeKind::None:           return QStringLiteral("none");
        case VisualModeKind::CellSlack:      return QStringLiteral("cell_slack");
        case VisualModeKind::ClockTree:      return QStringLiteral("clock_tree");
        case VisualModeKind::ScanChain:      return QStringLiteral("scan_chain");
        case VisualModeKind::Hierarchy:      return QStringLiteral("hierarchy");
        case VisualModeKind::RpGroups:       return QStringLiteral("rp_groups");
        case VisualModeKind::NetConnections: return QStringLiteral("net_connections");
    }
    return QStringLiteral("none");
}

bool parseVisualMode(const QString& name, VisualModeKind* out) {
    const QString k = name.trimmed().toLower();
    for (VisualModeKind m : {VisualModeKind::None, VisualModeKind::CellSlack, VisualModeKind::ClockTree,
                             VisualModeKind::ScanChain, VisualModeKind::Hierarchy, VisualModeKind::RpGroups,
                             VisualModeKind::NetConnections}) {
        if (visualModeName(m) == k) {
            if (out) *out = m;
            return true;
        }
    }
    return false;
}

QStringList visualModeLegend(VisualModeKind m) {
    switch (m) {
        case VisualModeKind::CellSlack:      return {QStringLiteral("Negative slack"), QStringLiteral("Tight (<10%)"), QStringLiteral("Positive slack")};
        case VisualModeKind::ClockTree:      return {QStringLiteral("Root"), QStringLiteral("Trunk/Branch"), QStringLiteral("Leaf FF")};
        case VisualModeKind::ScanChain:      return {QStringLiteral("Scan In"), QStringLiteral("Chain"), QStringLiteral("Scan Out")};
        case VisualModeKind::Hierarchy:      return {QStringLiteral("Top"), QStringLiteral("Submodule"), QStringLiteral("Macro")};
        case VisualModeKind::RpGroups:       return {QStringLiteral("RP Group A"), QStringLiteral("RP Group B")};
        case VisualModeKind::NetConnections: return {QStringLiteral("Fanin"), QStringLiteral("Selected"), QStringLiteral("Fanout")};
        case VisualModeKind::None:           return {};
    }
    return {};
}

VisualModesPanel::VisualModesPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Layout visual modes"));
    auto* root = new QVBoxLayout(this);
    combo_ = new QComboBox(this);
    combo_->setProperty("api", "ui_visual_modes");
    for (VisualModeKind m : {VisualModeKind::None, VisualModeKind::CellSlack, VisualModeKind::ClockTree,
                             VisualModeKind::ScanChain, VisualModeKind::Hierarchy, VisualModeKind::RpGroups,
                             VisualModeKind::NetConnections}) {
        combo_->addItem(visualModeName(m));
    }
    root->addWidget(combo_);
    legend_ = new QLabel(QStringLiteral("Legend: (none)"), this);
    legend_->setWordWrap(true);
    root->addWidget(legend_);
    root->addStretch(1);

    connect(combo_, &QComboBox::currentTextChanged, this, [this](const QString& txt) {
        VisualModeKind m;
        if (parseVisualMode(txt, &m)) setMode(m);
    });
}

void VisualModesPanel::setMode(VisualModeKind mode) {
    mode_ = mode;
    const int idx = combo_->findText(visualModeName(mode));
    if (idx >= 0 && combo_->currentIndex() != idx) {
        combo_->blockSignals(true);
        combo_->setCurrentIndex(idx);
        combo_->blockSignals(false);
    }
    const QStringList leg = visualModeLegend(mode);
    legend_->setText(leg.isEmpty() ? QStringLiteral("Legend: (none)") : QStringLiteral("Legend: %1").arg(leg.join(QStringLiteral(" | "))));
    emit modeChanged(mode_);
}

bool VisualModesPanel::saveModeJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(QJsonDocument(stateJson()).toJson(QJsonDocument::Indented));
    return true;
}

bool VisualModesPanel::loadModeJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    VisualModeKind m;
    if (!parseVisualMode(doc.object().value(QStringLiteral("mode")).toString(), &m)) return false;
    setMode(m);
    return true;
}

QJsonObject VisualModesPanel::stateJson() const {
    return QJsonObject{{"mode", visualModeName(mode_)}, {"legend", QJsonArray::fromStringList(visualModeLegend(mode_))}};
}

}  // namespace app
