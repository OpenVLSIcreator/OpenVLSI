#include "app/tran_presets.h"
#include "app/theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

namespace app {
namespace {

bool parseDouble(const QLineEdit* e, double* out) {
    bool ok = false;
    const double v = e->text().trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(v)) return false;
    *out = v;
    return true;
}

QString fmt(double v) {
    return QString::number(v, 'g', 10);
}

}  // namespace

QString tranPresetName(TranAccuracyPreset p) {
    switch (p) {
        case TranAccuracyPreset::Liberal: return QStringLiteral("liberal");
        case TranAccuracyPreset::Moderate: return QStringLiteral("moderate");
        case TranAccuracyPreset::Conservative: return QStringLiteral("conservative");
        case TranAccuracyPreset::Custom: return QStringLiteral("custom");
    }
    return QStringLiteral("moderate");
}

bool parseTranPreset(const QString& text, TranAccuracyPreset* out) {
    const QString k = text.trimmed().toLower();
    TranAccuracyPreset p;
    if (k == "liberal") p = TranAccuracyPreset::Liberal;
    else if (k == "moderate") p = TranAccuracyPreset::Moderate;
    else if (k == "conservative") p = TranAccuracyPreset::Conservative;
    else if (k == "custom") p = TranAccuracyPreset::Custom;
    else return false;
    if (out) *out = p;
    return true;
}

QString tranIcModeName(TranIcMode m) {
    switch (m) {
        case TranIcMode::Dc: return QStringLiteral("dc");
        case TranIcMode::Node: return QStringLiteral("node");
        case TranIcMode::Dev: return QStringLiteral("dev");
        case TranIcMode::All: return QStringLiteral("all");
    }
    return QStringLiteral("all");
}

bool parseTranIcMode(const QString& text, TranIcMode* out) {
    const QString k = text.trimmed().toLower();
    TranIcMode m;
    if (k == "dc") m = TranIcMode::Dc;
    else if (k == "node") m = TranIcMode::Node;
    else if (k == "dev") m = TranIcMode::Dev;
    else if (k == "all") m = TranIcMode::All;
    else return false;
    if (out) *out = m;
    return true;
}

TranPresetConfig TranPresetConfig::forPreset(TranAccuracyPreset p) {
    TranPresetConfig c;
    c.preset = p;
    if (p == TranAccuracyPreset::Liberal) {
        c.reltol = 1e-2;
        c.relref = QStringLiteral("allglobal");
        c.method = QStringLiteral("trap");
        c.maxstep_s = 0.0;
        c.maxIterations = 3;
    } else if (p == TranAccuracyPreset::Conservative) {
        c.reltol = 1e-4;
        c.relref = QStringLiteral("alllocal");
        c.method = QStringLiteral("gear");
        c.maxstep_s = 1e-10;
        c.maxIterations = 10;
    } else {
        c.reltol = 1e-3;
        c.relref = QStringLiteral("sigglobal");
        c.method = QStringLiteral("trap");
        c.maxstep_s = 0.0;
        c.maxIterations = 5;
    }
    return c;
}

bool TranPresetConfig::validate(QString* error) const {
    if (!std::isfinite(reltol) || reltol <= 0.0 || reltol >= 1.0) {
        if (error) *error = QStringLiteral("reltol must be in (0, 1).");
        return false;
    }
    if (!std::isfinite(maxstep_s) || maxstep_s < 0.0) {
        if (error) *error = QStringLiteral("maxstep must be non-negative.");
        return false;
    }
    if (maxIterations < 1 || maxIterations > 200) {
        if (error) *error = QStringLiteral("Iteration limit must be between 1 and 200.");
        return false;
    }
    if (!std::isfinite(start_s) || !std::isfinite(outputStart_s) || !std::isfinite(stop_s) || !std::isfinite(step_s)) {
        if (error) *error = QStringLiteral("Time interval values must be finite.");
        return false;
    }
    if (start_s < 0.0 || outputStart_s < start_s || stop_s <= outputStart_s || step_s <= 0.0) {
        if (error) *error = QStringLiteral("Require 0 <= start <= outputStart < stop and step > 0.");
        return false;
    }
    if (!std::isfinite(rampTime_s) || rampTime_s < 0.0) {
        if (error) *error = QStringLiteral("Ramp time must be non-negative.");
        return false;
    }
    if (cols < 40 || cols > 500) {
        if (error) *error = QStringLiteral("cols must be between 40 and 500.");
        return false;
    }
    return true;
}

QString TranPresetConfig::toSpiceOptionsCard(QString* error) const {
    if (!validate(error)) return {};
    QString line = QStringLiteral(".options reltol=%1 method=%2 itl4=%3 cols=%4")
                       .arg(fmt(reltol), method).arg(maxIterations).arg(cols);
    if (!relref.trimmed().isEmpty()) line += QStringLiteral(" relref=%1").arg(relref.trimmed());
    if (rampTime_s > 0.0) line += QStringLiteral(" ramptime=%1").arg(fmt(rampTime_s));
    if (!readIcFile.trimmed().isEmpty()) line += QStringLiteral(" readic=\"%1\"").arg(readIcFile.trimmed());
    if (!readNsFile.trimmed().isEmpty()) line += QStringLiteral(" readns=\"%1\"").arg(readNsFile.trimmed());
    return line;
}

QString TranPresetConfig::toSpiceTranCard(QString* error) const {
    if (!validate(error)) return {};
    QString line = QStringLiteral(".tran %1 %2 %3").arg(fmt(step_s), fmt(stop_s), fmt(outputStart_s));
    if (maxstep_s > 0.0) line += QStringLiteral(" %1").arg(fmt(maxstep_s));
    if (skipdc || icMode == TranIcMode::Node || icMode == TranIcMode::Dev) line += QStringLiteral(" uic");
    return line;
}

QJsonObject TranPresetConfig::toJson() const {
    return QJsonObject{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("preset"), tranPresetName(preset)},
        {QStringLiteral("reltol"), reltol},
        {QStringLiteral("relref"), relref},
        {QStringLiteral("method"), method},
        {QStringLiteral("maxstep_s"), maxstep_s},
        {QStringLiteral("maxIterations"), maxIterations},
        {QStringLiteral("start_s"), start_s},
        {QStringLiteral("outputStart_s"), outputStart_s},
        {QStringLiteral("stop_s"), stop_s},
        {QStringLiteral("step_s"), step_s},
        {QStringLiteral("icMode"), tranIcModeName(icMode)},
        {QStringLiteral("skipdc"), skipdc},
        {QStringLiteral("rampTime_s"), rampTime_s},
        {QStringLiteral("readIcFile"), readIcFile},
        {QStringLiteral("readNsFile"), readNsFile},
        {QStringLiteral("cols"), cols},
    };
}

bool TranPresetConfig::fromJson(const QJsonObject& obj, TranPresetConfig* out, QString* error) {
    if (!out) return false;
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported transient preset schemaVersion.");
        return false;
    }
    TranPresetConfig c;
    if (!parseTranPreset(obj.value("preset").toString("moderate"), &c.preset)) {
        if (error) *error = QStringLiteral("Unknown accuracy preset.");
        return false;
    }
    c.reltol = obj.value("reltol").toDouble(1e-3);
    c.relref = obj.value("relref").toString("sigglobal");
    c.method = obj.value("method").toString("trap");
    c.maxstep_s = obj.value("maxstep_s").toDouble(0.0);
    c.maxIterations = obj.value("maxIterations").toInt(5);
    c.start_s = obj.value("start_s").toDouble(0.0);
    c.outputStart_s = obj.value("outputStart_s").toDouble(0.0);
    c.stop_s = obj.value("stop_s").toDouble(1e-6);
    c.step_s = obj.value("step_s").toDouble(1e-9);
    if (!parseTranIcMode(obj.value("icMode").toString("all"), &c.icMode)) {
        if (error) *error = QStringLiteral("Unknown IC mode.");
        return false;
    }
    c.skipdc = obj.value("skipdc").toBool(false);
    c.rampTime_s = obj.value("rampTime_s").toDouble(0.0);
    c.readIcFile = obj.value("readIcFile").toString();
    c.readNsFile = obj.value("readNsFile").toString();
    c.cols = obj.value("cols").toInt(80);
    if (!c.validate(error)) return false;
    *out = c;
    return true;
}

TranPresetWidget::TranPresetWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Transient accuracy presets"));
    auto* root = new QVBoxLayout(this);

    auto* accBox = new QGroupBox(QStringLiteral("Accuracy Preset"), this);
    auto* accForm = new QFormLayout(accBox);
    presetCombo_ = new QComboBox(accBox);
    presetCombo_->addItems({"Liberal", "Moderate", "Conservative", "Custom"});
    presetCombo_->setCurrentIndex(1);
    reltolEdit_ = new QLineEdit(accBox);
    relrefCombo_ = new QComboBox(accBox);
    relrefCombo_->addItems({"sigglobal", "allglobal", "alllocal", "siglocal"});
    methodCombo_ = new QComboBox(accBox);
    methodCombo_->addItems({"trap", "gear", "traponly", "euler"});
    maxstepEdit_ = new QLineEdit(accBox);
    iterSpin_ = new QSpinBox(accBox);
    iterSpin_->setRange(1, 200);
    accForm->addRow("Preset:", presetCombo_);
    accForm->addRow("reltol:", reltolEdit_);
    accForm->addRow("relref:", relrefCombo_);
    accForm->addRow("method:", methodCombo_);
    accForm->addRow("maxstep (s, 0=auto):", maxstepEdit_);
    accForm->addRow("Max iterations:", iterSpin_);
    root->addWidget(accBox);

    auto* intBox = new QGroupBox(QStringLiteral("Simulation Interval & Time Step"), this);
    auto* intForm = new QFormLayout(intBox);
    startEdit_ = new QLineEdit(intBox);
    outStartEdit_ = new QLineEdit(intBox);
    stepEdit_ = new QLineEdit(intBox);
    stopEdit_ = new QLineEdit(intBox);
    intForm->addRow("Start (s):", startEdit_);
    intForm->addRow("Output start (s):", outStartEdit_);
    intForm->addRow("Step (s):", stepEdit_);
    intForm->addRow("Stop (s):", stopEdit_);
    root->addWidget(intBox);

    auto* icBox = new QGroupBox(QStringLiteral("Initial Condition Matrix"), this);
    auto* icLay = new QVBoxLayout(icBox);
    auto* radRow = new QHBoxLayout();
    icGroup_ = new QButtonGroup(icBox);
    icDc_ = new QRadioButton("dc", icBox);
    icNode_ = new QRadioButton("node", icBox);
    icDev_ = new QRadioButton("dev", icBox);
    icAll_ = new QRadioButton("all", icBox);
    for (QRadioButton* rb : {icDc_, icNode_, icDev_, icAll_}) { icGroup_->addButton(rb); radRow->addWidget(rb); }
    icLay->addLayout(radRow);
    auto* icForm = new QFormLayout();
    skipdcCheck_ = new QCheckBox("Skip DC operating point (skipdc / uic)", icBox);
    rampEdit_ = new QLineEdit(icBox);
    readIcEdit_ = new QLineEdit(icBox);
    icForm->addRow(skipdcCheck_);
    icForm->addRow("Ramp time (s):", rampEdit_);
    icForm->addRow("readic file:", readIcEdit_);
    icLay->addLayout(icForm);
    root->addWidget(icBox);

    auto* convBox = new QGroupBox(QStringLiteral("Convergence"), this);
    auto* convForm = new QFormLayout(convBox);
    readNsEdit_ = new QLineEdit(convBox);
    colsSpin_ = new QSpinBox(convBox);
    colsSpin_->setRange(40, 500);
    convForm->addRow("readns file:", readNsEdit_);
    convForm->addRow("cols:", colsSpin_);
    root->addWidget(convBox);

    previewLabel_ = new QLabel(this);
    previewLabel_->setFont(QFont("Menlo"));
    previewLabel_->setWordWrap(true);
    errorLabel_ = new QLabel(this);
    errorLabel_->setWordWrap(true);
    root->addWidget(previewLabel_);
    root->addWidget(errorLabel_);

    connect(presetCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (quiet_ || idx == 3) return;
        applyPreset(static_cast<TranAccuracyPreset>(idx));
    });
    for (QLineEdit* e : {reltolEdit_, maxstepEdit_, startEdit_, outStartEdit_, stepEdit_, stopEdit_, rampEdit_, readIcEdit_, readNsEdit_}) {
        connect(e, &QLineEdit::textChanged, this, [this] { if (!quiet_) recompute(); });
    }
    for (QComboBox* c : {relrefCombo_, methodCombo_}) {
        connect(c, &QComboBox::currentTextChanged, this, [this] { if (!quiet_) recompute(); });
    }
    connect(iterSpin_, &QSpinBox::valueChanged, this, [this] { if (!quiet_) recompute(); });
    connect(colsSpin_, &QSpinBox::valueChanged, this, [this] { if (!quiet_) recompute(); });
    connect(icGroup_, &QButtonGroup::buttonClicked, this, [this] { if (!quiet_) recompute(); });
    connect(skipdcCheck_, &QCheckBox::toggled, this, [this] { if (!quiet_) recompute(); });

    syncFromConfig(TranPresetConfig::forPreset(TranAccuracyPreset::Moderate));
}

void TranPresetWidget::applyPreset(TranAccuracyPreset p) {
    TranPresetConfig cfg = config();
    const TranPresetConfig tpl = TranPresetConfig::forPreset(p);
    cfg.preset = p;
    cfg.reltol = tpl.reltol;
    cfg.relref = tpl.relref;
    cfg.method = tpl.method;
    cfg.maxstep_s = tpl.maxstep_s;
    cfg.maxIterations = tpl.maxIterations;
    syncFromConfig(cfg);
}

bool TranPresetWidget::setConfig(const TranPresetConfig& cfg, QString* error) {
    if (!cfg.validate(error)) return false;
    syncFromConfig(cfg);
    return true;
}

void TranPresetWidget::syncFromConfig(const TranPresetConfig& cfg) {
    quiet_ = true;
    presetCombo_->setCurrentIndex(static_cast<int>(cfg.preset));
    reltolEdit_->setText(fmt(cfg.reltol));
    relrefCombo_->setCurrentText(cfg.relref);
    methodCombo_->setCurrentText(cfg.method);
    maxstepEdit_->setText(fmt(cfg.maxstep_s));
    iterSpin_->setValue(cfg.maxIterations);
    startEdit_->setText(fmt(cfg.start_s));
    outStartEdit_->setText(fmt(cfg.outputStart_s));
    stepEdit_->setText(fmt(cfg.step_s));
    stopEdit_->setText(fmt(cfg.stop_s));
    (cfg.icMode == TranIcMode::Dc ? icDc_ : cfg.icMode == TranIcMode::Node ? icNode_ : cfg.icMode == TranIcMode::Dev ? icDev_ : icAll_)->setChecked(true);
    skipdcCheck_->setChecked(cfg.skipdc);
    rampEdit_->setText(fmt(cfg.rampTime_s));
    readIcEdit_->setText(cfg.readIcFile);
    readNsEdit_->setText(cfg.readNsFile);
    colsSpin_->setValue(cfg.cols);
    quiet_ = false;
    recompute();
}

TranPresetConfig TranPresetWidget::config() const {
    TranPresetConfig c;
    c.preset = static_cast<TranAccuracyPreset>(presetCombo_->currentIndex());
    parseDouble(reltolEdit_, &c.reltol);
    c.relref = relrefCombo_->currentText();
    c.method = methodCombo_->currentText();
    parseDouble(maxstepEdit_, &c.maxstep_s);
    c.maxIterations = iterSpin_->value();
    parseDouble(startEdit_, &c.start_s);
    parseDouble(outStartEdit_, &c.outputStart_s);
    parseDouble(stepEdit_, &c.step_s);
    parseDouble(stopEdit_, &c.stop_s);
    c.icMode = icDc_->isChecked() ? TranIcMode::Dc : icNode_->isChecked() ? TranIcMode::Node : icDev_->isChecked() ? TranIcMode::Dev : TranIcMode::All;
    c.skipdc = skipdcCheck_->isChecked();
    parseDouble(rampEdit_, &c.rampTime_s);
    c.readIcFile = readIcEdit_->text().trimmed();
    c.readNsFile = readNsEdit_->text().trimmed();
    c.cols = colsSpin_->value();
    return c;
}

void TranPresetWidget::recompute() {
    const TranPresetConfig c = config();
    valid_ = c.validate(&error_);
    if (valid_) {
        optionsCard_ = c.toSpiceOptionsCard();
        tranCard_ = c.toSpiceTranCard();
        previewLabel_->setText(optionsCard_ + "\n" + tranCard_);
        errorLabel_->clear();
    } else {
        optionsCard_.clear();
        tranCard_.clear();
        previewLabel_->clear();
        errorLabel_->setText(error_);
        errorLabel_->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::current().fail.name()));
    }
    emit configChanged(c, valid_);
}

QJsonObject TranPresetWidget::stateJson() const {
    return QJsonObject{
        {QStringLiteral("valid"), valid_},
        {QStringLiteral("error"), error_},
        {QStringLiteral("options_card"), optionsCard_},
        {QStringLiteral("tran_card"), tranCard_},
        {QStringLiteral("config"), config().toJson()},
    };
}

}  // namespace app
