#pragma once
// Connectivity-scoped low-power "analyze" dialog (P2 gap U5):
// Level Shifter / Always On analysis mode radio, From Pin / To Pin / Target Net pickers,
// produces a structured report and highlighted path segment list for schematic cross-probing.
#include "app/power_intent.h"
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QRadioButton;
class QTextBrowser;

namespace app {

enum class UpfAnalysisKind { LevelShifter, AlwaysOn };

struct UpfPathReport {
    UpfAnalysisKind kind = UpfAnalysisKind::LevelShifter;
    QString fromPin;
    QString toPin;
    QString targetNet;
    bool clean = true;
    QString summary;
    QStringList highlightedObjects;

    QJsonObject toJson() const;
};

UpfPathReport analyzeLowPowerPath(UpfAnalysisKind kind, const QString& fromPin, const QString& toPin,
                                  const QString& targetNet, const QString& fromDomain,
                                  const QString& toDomain, bool hasLevelShifter, bool alwaysOnSafe);

class UpfAnalyzeWidget : public QWidget {
    Q_OBJECT
public:
    explicit UpfAnalyzeWidget(QWidget* parent = nullptr);
    void setCandidates(const QStringList& pins, const QStringList& nets);
    void setSelection(UpfAnalysisKind kind, const QString& fromPin, const QString& toPin, const QString& targetNet);
    UpfPathReport runAnalysis(const QString& fromDomain = QStringLiteral("PD_A"),
                              const QString& toDomain = QStringLiteral("PD_B"),
                              bool hasLevelShifter = false, bool alwaysOnSafe = true);
    // Evaluates a domain crossing directly against a parsed PowerIntentModel.
    UpfPathReport analyzeModelPath(const PowerIntentModel& model, const QString& fromDomain,
                                   const QString& toDomain, const QString& targetNet);
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {620, 400}; }

signals:
    void analysisFinished(const app::UpfPathReport& report);

private:
    QRadioButton* lsRadio_ = nullptr;
    QRadioButton* aoRadio_ = nullptr;
    QComboBox* fromCombo_ = nullptr;
    QComboBox* toCombo_ = nullptr;
    QComboBox* netCombo_ = nullptr;
    QTextBrowser* reportPane_ = nullptr;
    UpfPathReport last_;
};

}  // namespace app
