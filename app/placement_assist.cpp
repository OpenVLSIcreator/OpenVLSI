#include "app/placement_assist.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFormLayout>
#include <QJsonDocument>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>

namespace app {

QJsonObject PlacementAssistConfig::toJson() const {
    return QJsonObject{{"pinEdge", pinEdge}, {"style", style}, {"targetDensity", targetDensity},
                       {"showOrientation", showOrientation}, {"spacingUm", spacingUm}};
}

PlacementAssistWidget::PlacementAssistWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Placement assistant"));
    auto* root = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    pinEdge_ = new QComboBox(this);
    pinEdge_->addItems({QStringLiteral("auto"), QStringLiteral("perimeter"), QStringLiteral("north_south"), QStringLiteral("east_west")});
    style_ = new QComboBox(this);
    style_->addItems({QStringLiteral("standard"), QStringLiteral("analog_symmetric"), QStringLiteral("row_aligned")});
    density_ = new QDoubleSpinBox(this);
    density_->setRange(0.1, 0.99);
    density_->setSingleStep(0.05);
    density_->setValue(0.6);
    orient_ = new QCheckBox(QStringLiteral("Show orientation / spacing"), this);
    orient_->setChecked(true);
    spacing_ = new QDoubleSpinBox(this);
    spacing_->setRange(0.0, 100.0);
    spacing_->setValue(0.5);
    form->addRow(QStringLiteral("Pin placement"), pinEdge_);
    form->addRow(QStringLiteral("Placement style"), style_);
    form->addRow(QStringLiteral("Placer density"), density_);
    form->addRow(QStringLiteral("Spacing (um)"), spacing_);
    form->addRow(QString(), orient_);
    root->addLayout(form);

    auto* applyBtn = new QPushButton(QStringLiteral("Apply"), this);
    applyBtn->setProperty("api", "ui_placement_assist");
    root->addWidget(applyBtn);
    connect(applyBtn, &QPushButton::clicked, this, [this] { emit applyRequested(config()); });
}

void PlacementAssistWidget::setConfig(const PlacementAssistConfig& c) {
    const int e = pinEdge_->findText(c.pinEdge);
    if (e >= 0) pinEdge_->setCurrentIndex(e);
    const int s = style_->findText(c.style);
    if (s >= 0) style_->setCurrentIndex(s);
    density_->setValue(std::clamp(c.targetDensity, 0.1, 0.99));
    orient_->setChecked(c.showOrientation);
    spacing_->setValue(std::max(0.0, c.spacingUm));
}

bool PlacementAssistWidget::saveConfigJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(QJsonDocument(config().toJson()).toJson(QJsonDocument::Indented));
    return true;
}

bool PlacementAssistWidget::loadConfigJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const auto o = doc.object();
    PlacementAssistConfig c;
    c.pinEdge = o.value(QStringLiteral("pinEdge")).toString(QStringLiteral("auto"));
    c.style = o.value(QStringLiteral("style")).toString(QStringLiteral("standard"));
    c.targetDensity = o.value(QStringLiteral("targetDensity")).toDouble(0.6);
    c.showOrientation = o.value(QStringLiteral("showOrientation")).toBool(true);
    c.spacingUm = o.value(QStringLiteral("spacingUm")).toDouble(0.5);
    setConfig(c);
    return true;
}

bool PlacementAssistWidget::exportOpenRoadTcl(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    const auto c = config();
    const QString tcl = QStringLiteral(
        "# Neutral OpenROAD placement settings\n"
        "set PLACE_DENSITY %1\n"
        "set PLACE_PIN_EDGE {%2}\n"
        "set PLACE_STYLE {%3}\n"
        "set PLACE_SPACING_UM %4\n")
        .arg(c.targetDensity, 0, 'f', 3).arg(c.pinEdge, c.style).arg(c.spacingUm, 0, 'f', 3);
    f.write(tcl.toUtf8());
    return true;
}

PlacementAssistConfig PlacementAssistWidget::config() const {
    return {pinEdge_->currentText(), style_->currentText(), density_->value(), orient_->isChecked(), spacing_->value()};
}

QJsonObject PlacementAssistWidget::stateJson() const { return config().toJson(); }

}  // namespace app
