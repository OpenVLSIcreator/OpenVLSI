#include "app/lp_opt_form.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFormLayout>
#include <QJsonDocument>
#include <QSpinBox>
#include <QVBoxLayout>

namespace app {

LowPowerOptForm::LowPowerOptForm(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Low-power optimization form"));
    auto* root = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    style_ = new QComboBox(this);
    style_->addItems({QStringLiteral("latch"), QStringLiteral("latch_free"), QStringLiteral("auto")});
    style_->setProperty("api", "ui_lp_opt");
    stages_ = new QSpinBox(this);
    stages_->setRange(1, 8);
    stages_->setValue(1);
    icg_ = new QCheckBox(QStringLiteral("Use integrated clock-gating cell"), this);
    icg_->setChecked(true);
    form->addRow(QStringLiteral("Clock-gating style"), style_);
    form->addRow(QStringLiteral("Max stages"), stages_);
    form->addRow(QString(), icg_);
    root->addLayout(form);
    root->addStretch(1);
}

void LowPowerOptForm::setOptions(const QString& style, int stages, bool integratedCell) {
    const int idx = style_->findText(style);
    if (idx >= 0) style_->setCurrentIndex(idx);
    stages_->setValue(stages);
    icg_->setChecked(integratedCell);
}

bool LowPowerOptForm::saveConfigJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(QJsonDocument(stateJson()).toJson(QJsonDocument::Indented));
    return true;
}

bool LowPowerOptForm::loadConfigJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const auto o = doc.object();
    const QString style = o.value(QStringLiteral("style")).toString();
    if (style_->findText(style) < 0) return false;
    const int stages = o.value(QStringLiteral("stages")).toInt(-1);
    if (stages < 1 || stages > 8) return false;
    setOptions(style, stages, o.value(QStringLiteral("integratedCell")).toBool(true));
    return true;
}

bool LowPowerOptForm::exportOpenRoadTcl(const QString& path, const QString& cellPattern) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    const QString icgTcl = icg_->isChecked() ? QStringLiteral("1") : QStringLiteral("0");
    QString out = QStringLiteral(
        "# Neutral clock-gating / low-power optimization config\n"
        "set LP_CG_STYLE {%1}\n"
        "set LP_CG_MAX_STAGES %2\n"
        "set LP_USE_ICG %3\n")
        .arg(style_->currentText()).arg(stages_->value()).arg(icgTcl);
    if (!cellPattern.trimmed().isEmpty())
        out += QStringLiteral("set LP_ICG_PATTERN {%1}\n").arg(cellPattern.trimmed());
    f.write(out.toUtf8());
    return true;
}

QJsonObject LowPowerOptForm::stateJson() const {
    return QJsonObject{{"style", style_->currentText()}, {"stages", stages_->value()}, {"integratedCell", icg_->isChecked()}};
}

}  // namespace app
