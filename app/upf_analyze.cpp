#include "app/upf_analyze.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QPushButton>
#include <QRadioButton>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace app {

UpfPathReport UpfAnalyzeWidget::analyzeModelPath(const PowerIntentModel& model, const QString& fromDomain,
                                                 const QString& toDomain, const QString& targetNet) {
    const PowerDomain* src = nullptr;
    const PowerDomain* dst = nullptr;
    for (const auto& d : model.domains) {
        if (d.name == fromDomain) src = &d;
        if (d.name == toDomain) dst = &d;
    }
    if (!src || !dst) {
        UpfPathReport bad;
        bad.fromPin = fromDomain;
        bad.toPin = toDomain;
        bad.targetNet = targetNet;
        bad.clean = false;
        bad.summary = QStringLiteral("Missing domain in PowerIntentModel");
        last_ = bad;
        return bad;
    }
    const bool sameSupply = (src->supplyNet == dst->supplyNet && !src->supplyNet.isEmpty());
    const bool hasIsoOrLs = sameSupply || src->hasIsolation || dst->hasIsolation;
    const bool aoSafe = sameSupply || src->hasRetention || dst->hasRetention || src->hasIsolation;
    setSelection(lsRadio_->isChecked() ? UpfAnalysisKind::LevelShifter : UpfAnalysisKind::AlwaysOn,
                 fromDomain, toDomain, targetNet);
    return runAnalysis(fromDomain, toDomain, hasIsoOrLs, aoSafe);
}

QJsonObject UpfPathReport::toJson() const {
    return QJsonObject{
        {"kind", kind == UpfAnalysisKind::LevelShifter ? QStringLiteral("level_shifter") : QStringLiteral("always_on")},
        {"fromPin", fromPin},
        {"toPin", toPin},
        {"targetNet", targetNet},
        {"clean", clean},
        {"summary", summary},
        {"highlightedObjects", QJsonArray::fromStringList(highlightedObjects)},
    };
}

UpfPathReport analyzeLowPowerPath(UpfAnalysisKind kind, const QString& fromPin, const QString& toPin,
                                  const QString& targetNet, const QString& fromDomain,
                                  const QString& toDomain, bool hasLevelShifter, bool alwaysOnSafe) {
    UpfPathReport r;
    r.kind = kind;
    r.fromPin = fromPin.trimmed();
    r.toPin = toPin.trimmed();
    r.targetNet = targetNet.trimmed();
    for (const QString& s : {r.fromPin, r.targetNet, r.toPin}) {
        if (!s.isEmpty() && !r.highlightedObjects.contains(s)) r.highlightedObjects.append(s);
    }

    if (r.fromPin.isEmpty() || r.toPin.isEmpty()) {
        r.clean = false;
        r.summary = QStringLiteral("Select both From Pin and To Pin before running analysis.");
        return r;
    }

    if (kind == UpfAnalysisKind::LevelShifter) {
        if (fromDomain != toDomain && !hasLevelShifter) {
            r.clean = false;
            r.summary = QStringLiteral("Missing level shifter on crossing %1 (%2) -> %3 (%4) via %5.")
                            .arg(r.fromPin, fromDomain, r.toPin, toDomain,
                                 r.targetNet.isEmpty() ? QStringLiteral("<net>") : r.targetNet);
        } else {
            r.clean = true;
            r.summary = QStringLiteral("Level shifter check passed: %1 (%2) -> %3 (%4).")
                            .arg(r.fromPin, fromDomain, r.toPin, toDomain);
        }
    } else {
        if (!alwaysOnSafe) {
            r.clean = false;
            r.summary = QStringLiteral("Always-On violation: net %1 between %2 and %3 passes through a switchable domain.")
                            .arg(r.targetNet.isEmpty() ? QStringLiteral("<net>") : r.targetNet, r.fromPin, r.toPin);
        } else {
            r.clean = true;
            r.summary = QStringLiteral("Always-On check passed for %1 -> %2.").arg(r.fromPin, r.toPin);
        }
    }
    return r;
}

UpfAnalyzeWidget::UpfAnalyzeWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Low-power connectivity analyze dialog"));
    auto* root = new QVBoxLayout(this);

    auto* modeRow = new QHBoxLayout();
    auto* grp = new QButtonGroup(this);
    lsRadio_ = new QRadioButton(QStringLiteral("Level Shifter"), this);
    aoRadio_ = new QRadioButton(QStringLiteral("Always On"), this);
    lsRadio_->setChecked(true);
    grp->addButton(lsRadio_);
    grp->addButton(aoRadio_);
    modeRow->addWidget(lsRadio_);
    modeRow->addWidget(aoRadio_);
    modeRow->addStretch(1);
    root->addLayout(modeRow);

    auto* form = new QFormLayout();
    fromCombo_ = new QComboBox(this);
    fromCombo_->setEditable(true);
    toCombo_ = new QComboBox(this);
    toCombo_->setEditable(true);
    netCombo_ = new QComboBox(this);
    netCombo_->setEditable(true);
    form->addRow(QStringLiteral("From Pin"), fromCombo_);
    form->addRow(QStringLiteral("To Pin"), toCombo_);
    form->addRow(QStringLiteral("Target Net"), netCombo_);
    root->addLayout(form);

    auto* runBtn = new QPushButton(QStringLiteral("Analyze"), this);
    runBtn->setProperty("api", "ui_upf_analyze");
    root->addWidget(runBtn);

    reportPane_ = new QTextBrowser(this);
    root->addWidget(reportPane_, 1);

    connect(runBtn, &QPushButton::clicked, this, [this] { runAnalysis(); });
}

void UpfAnalyzeWidget::setCandidates(const QStringList& pins, const QStringList& nets) {
    fromCombo_->clear();
    toCombo_->clear();
    netCombo_->clear();
    fromCombo_->addItems(pins);
    toCombo_->addItems(pins);
    netCombo_->addItems(nets);
}

void UpfAnalyzeWidget::setSelection(UpfAnalysisKind kind, const QString& fromPin,
                                    const QString& toPin, const QString& targetNet) {
    if (kind == UpfAnalysisKind::LevelShifter) lsRadio_->setChecked(true);
    else aoRadio_->setChecked(true);
    fromCombo_->setEditText(fromPin);
    toCombo_->setEditText(toPin);
    netCombo_->setEditText(targetNet);
}

UpfPathReport UpfAnalyzeWidget::runAnalysis(const QString& fromDomain, const QString& toDomain,
                                            bool hasLevelShifter, bool alwaysOnSafe) {
    const UpfAnalysisKind kind = lsRadio_->isChecked() ? UpfAnalysisKind::LevelShifter : UpfAnalysisKind::AlwaysOn;
    last_ = analyzeLowPowerPath(kind, fromCombo_->currentText(), toCombo_->currentText(), netCombo_->currentText(),
                                fromDomain, toDomain, hasLevelShifter, alwaysOnSafe);
    reportPane_->setHtml(QStringLiteral("<p><b>%1</b></p><p>%2</p><p>Highlighted: %3</p>")
                             .arg(last_.clean ? QStringLiteral("PASS") : QStringLiteral("VIOLATION"),
                                  last_.summary.toHtmlEscaped(),
                                  last_.highlightedObjects.join(QStringLiteral(", ")).toHtmlEscaped()));
    emit analysisFinished(last_);
    return last_;
}

QJsonObject UpfAnalyzeWidget::stateJson() const {
    return last_.toJson();
}

}  // namespace app
