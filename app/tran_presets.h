#pragma once
// Transient accuracy presets + initial-condition matrix + convergence settings (P2 gap F13):
// liberal/moderate/conservative preset rows filling reltol/relref/method/maxstep/iteration, simulation interval,
// time step, IC radio grid (dc/node/dev/all), skipdc, ramp time, readic, convergence (readns/cols),
// strict JSON round-trip, and SPICE .options/.tran card emission.
#include <QJsonObject>
#include <QString>
#include <QWidget>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QRadioButton;
class QSpinBox;

namespace app {

enum class TranAccuracyPreset { Liberal, Moderate, Conservative, Custom };
enum class TranIcMode { Dc, Node, Dev, All };

QString tranPresetName(TranAccuracyPreset p);
bool parseTranPreset(const QString& text, TranAccuracyPreset* out);
QString tranIcModeName(TranIcMode m);
bool parseTranIcMode(const QString& text, TranIcMode* out);

struct TranPresetConfig {
    TranAccuracyPreset preset = TranAccuracyPreset::Moderate;
    // Accuracy options
    double reltol = 1e-3;
    QString relref = QStringLiteral("sigglobal");
    QString method = QStringLiteral("trap");
    double maxstep_s = 0.0;       // 0 = auto
    int maxIterations = 5;
    // Simulation interval & time step
    double start_s = 0.0;
    double outputStart_s = 0.0;
    double stop_s = 1e-6;
    double step_s = 1e-9;
    // Initial condition matrix
    TranIcMode icMode = TranIcMode::All;
    bool skipdc = false;
    double rampTime_s = 0.0;
    QString readIcFile;
    // Convergence
    QString readNsFile;
    int cols = 80;

    static TranPresetConfig forPreset(TranAccuracyPreset p);
    bool validate(QString* error = nullptr) const;
    QString toSpiceOptionsCard(QString* error = nullptr) const;
    QString toSpiceTranCard(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, TranPresetConfig* out, QString* error = nullptr);
};

class TranPresetWidget : public QWidget {
    Q_OBJECT
public:
    explicit TranPresetWidget(QWidget* parent = nullptr);

    void applyPreset(TranAccuracyPreset p);
    bool setConfig(const TranPresetConfig& cfg, QString* error = nullptr);
    TranPresetConfig config() const;
    bool isValid() const { return valid_; }
    QString validationError() const { return error_; }
    QString optionsPreview() const { return optionsCard_; }
    QString tranPreview() const { return tranCard_; }
    QJsonObject stateJson() const;

signals:
    void configChanged(const app::TranPresetConfig& cfg, bool valid);

private:
    void syncFromConfig(const TranPresetConfig& cfg);
    void recompute();

    bool quiet_ = false;
    bool valid_ = true;
    QString error_;
    QString optionsCard_;
    QString tranCard_;

    QComboBox* presetCombo_ = nullptr;
    QLineEdit* reltolEdit_ = nullptr;
    QComboBox* relrefCombo_ = nullptr;
    QComboBox* methodCombo_ = nullptr;
    QLineEdit* maxstepEdit_ = nullptr;
    QSpinBox* iterSpin_ = nullptr;
    QLineEdit* startEdit_ = nullptr;
    QLineEdit* outStartEdit_ = nullptr;
    QLineEdit* stepEdit_ = nullptr;
    QLineEdit* stopEdit_ = nullptr;
    QButtonGroup* icGroup_ = nullptr;
    QRadioButton* icDc_ = nullptr;
    QRadioButton* icNode_ = nullptr;
    QRadioButton* icDev_ = nullptr;
    QRadioButton* icAll_ = nullptr;
    QCheckBox* skipdcCheck_ = nullptr;
    QLineEdit* rampEdit_ = nullptr;
    QLineEdit* readIcEdit_ = nullptr;
    QLineEdit* readNsEdit_ = nullptr;
    QSpinBox* colsSpin_ = nullptr;
    QLabel* previewLabel_ = nullptr;
    QLabel* errorLabel_ = nullptr;
};

}  // namespace app
