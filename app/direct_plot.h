#pragma once
// Direct Plot form (P1 gap F5): analysis selector, function x analysis validity matrix, modifier/unit radios,
// harmonic/sideband/port pickers, plot mode, live sim::calc expression preview, and Add-to-Outputs action.
#include "app/session.h"

#include <QDialog>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <vector>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QRadioButton;
class QSpinBox;

namespace app {

enum class DirectPlotMode { Append, Replace, NewStrip, NewWindow };
QString directPlotModeName(DirectPlotMode mode);
bool parseDirectPlotMode(const QString& text, DirectPlotMode* out);

enum class DirectPlotModifier { None, Mag, dB20, dB10, Phase, Real, Imag };
QString directPlotModifierName(DirectPlotModifier mod);
QString directPlotModifierLabel(DirectPlotModifier mod);
bool parseDirectPlotModifier(const QString& text, DirectPlotModifier* out);

struct DirectPlotFunction {
    QString id;
    QString label;
    QString category;
    QStringList validAnalyses;  // lowercase: op, dc, tran, ac, noise, stb, sp, pz, pss, pac, pnoise, hb
    bool needsTarget = true;
    bool needsSecondTarget = false;
    bool targetIsSource = false;
    bool needsPorts = false;
    bool needsHarmonic = false;
    bool needsSideband = false;
    bool needsParamA = false;
    QString paramALabel;
    double paramADefault = 0.0;
    QList<DirectPlotModifier> modifiers;
    DirectPlotModifier defaultModifier = DirectPlotModifier::None;
    bool supportsContour = false;
    QString unit;
    QString summary;
};

struct DirectPlotRequest {
    QString analysisType;
    QString functionId;
    DirectPlotModifier modifier = DirectPlotModifier::None;
    QString primaryTarget;
    QString secondaryTarget;
    int portI = 1;
    int portJ = 1;
    int harmonic = 1;
    int sideband = 0;
    double paramA = 0.0;
    bool contour = false;
    DirectPlotMode plotMode = DirectPlotMode::Append;
    QString outputName;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, DirectPlotRequest* out, QString* error = nullptr);
};

struct DirectPlotContext {
    QStringList availableAnalyses;
    QStringList nodes;
    QStringList sources;
    int portCount = 2;
    QList<int> harmonics{0, 1, 2, 3, 4, 5};
    QList<int> sidebands{-2, -1, 0, 1, 2};
};

// Complete analysis x function matrix backed strictly by functions present in sim/calc.cpp.
const QList<DirectPlotFunction>& allDirectPlotFunctions();
QStringList directPlotAnalyses();
QList<DirectPlotFunction> directPlotFunctionsFor(const QString& analysisType);
const DirectPlotFunction* findDirectPlotFunction(const QString& functionId);

// Validates request against the matrix and emits a sim::evaluate()-ready expression. Fails closed on error.
bool buildDirectPlotExpression(const DirectPlotRequest& req, QString* expr, QString* error = nullptr);

class DirectPlotPanel : public QWidget {
    Q_OBJECT
public:
    explicit DirectPlotPanel(QWidget* parent = nullptr);

    void setContext(const DirectPlotContext& ctx);
    void setAnalysis(const QString& analysisType);
    QString analysis() const;
    bool applyRequest(const DirectPlotRequest& req, QString* error = nullptr);
    DirectPlotRequest currentRequest() const;
    QString currentExpression() const { return expr_; }
    QString validationError() const { return error_; }
    bool isValid() const { return valid_; }
    QStringList visibleFunctionIds() const;
    QJsonObject stateJson() const;

    QPushButton* plotButton() const { return plotBtn_; }
    QPushButton* addOutputButton() const { return addOutBtn_; }
    QPushButton* copyButton() const { return copyBtn_; }
    QComboBox* analysisCombo() const { return analysisCombo_; }
    QLineEdit* primaryTargetEdit() const { return targetEdit_; }
    QLineEdit* outputNameEdit() const { return outNameEdit_; }

signals:
    void plotRequested(const QString& expression, app::DirectPlotMode mode, const app::DirectPlotRequest& req);
    void addOutputRequested(const QString& name, const QString& expression, const app::DirectPlotRequest& req);
    void expressionChanged(const QString& expression, bool valid);

private:
    void rebuildFunctions();
    void rebuildModifiers();
    void updateVisibility();
    void recompute();
    void applyTheme();

    DirectPlotContext ctx_;
    QString currentFuncId_;
    DirectPlotModifier currentMod_ = DirectPlotModifier::None;
    QString expr_;
    QString error_;
    bool valid_ = false;
    bool quiet_ = false;

    QComboBox* analysisCombo_ = nullptr;
    QComboBox* categoryCombo_ = nullptr;
    QWidget* funcContainer_ = nullptr;
    QButtonGroup* funcGroup_ = nullptr;
    QList<QRadioButton*> funcRadios_;
    QWidget* modContainer_ = nullptr;
    QButtonGroup* modGroup_ = nullptr;
    QList<QRadioButton*> modRadios_;
    QLineEdit* targetEdit_ = nullptr;
    QComboBox* targetCombo_ = nullptr;
    QWidget* secondRow_ = nullptr;
    QLineEdit* secondEdit_ = nullptr;
    QWidget* portRow_ = nullptr;
    QSpinBox* portI_ = nullptr;
    QSpinBox* portJ_ = nullptr;
    QWidget* harmRow_ = nullptr;
    QListWidget* harmList_ = nullptr;
    QWidget* paramRow_ = nullptr;
    QLabel* paramLabel_ = nullptr;
    QLineEdit* paramEdit_ = nullptr;
    QCheckBox* contourCheck_ = nullptr;
    QComboBox* modeCombo_ = nullptr;
    QLineEdit* outNameEdit_ = nullptr;
    QLineEdit* exprPreview_ = nullptr;
    QLabel* banner_ = nullptr;
    QPushButton* plotBtn_ = nullptr;
    QPushButton* addOutBtn_ = nullptr;
    QPushButton* copyBtn_ = nullptr;
};

class DirectPlotDialog : public QDialog {
    Q_OBJECT
public:
    explicit DirectPlotDialog(QWidget* parent = nullptr);
    DirectPlotPanel* panel() const { return panel_; }
    QSize sizeHint() const override { return {760, 620}; }
private:
    DirectPlotPanel* panel_ = nullptr;
};

}  // namespace app
