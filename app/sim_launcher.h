#pragma once
// Simulator Launcher Form (P2 gap W9):
// beginner-friendly launcher for netlist input, run title, listing file, simulator engine/version,
// CPU count, persistent JSON configuration, and toolbar shortcuts (Simulate / Open Waves / Open Listing).
#include <QJsonObject>
#include <QString>
#include <QWidget>

class QComboBox;
class QLineEdit;
class QSpinBox;
class QLabel;

namespace app {

struct SimLauncherConfig {
    QString inputFile;
    QString title;
    QString listingFile;
    QString simulator = QStringLiteral("treespice");
    QString version = QStringLiteral("default");
    int cpuCount = 1;

    QString buildCommandPreview() const;
    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, SimLauncherConfig* out, QString* error = nullptr);
    bool saveToFile(const QString& path, QString* error = nullptr) const;
    static bool loadFromFile(const QString& path, SimLauncherConfig* out, QString* error = nullptr);
};

class SimLauncherWidget : public QWidget {
    Q_OBJECT
public:
    explicit SimLauncherWidget(const QString& configPath = {}, QWidget* parent = nullptr);

    void setConfig(const SimLauncherConfig& cfg);
    SimLauncherConfig config() const;
    QString configPath() const { return configPath_; }
    bool persist(QString* error = nullptr);
    bool restore(QString* error = nullptr);
    QJsonObject stateJson() const;
    void say(const QString& what);  // on its status line
    QSize sizeHint() const override { return {680, 320}; }

signals:
    void simulateRequested(const app::SimLauncherConfig& cfg);
    void openWavesRequested(const QString& listingFile);
    void openListingRequested(const QString& listingFile);

private:
    void updatePreview();

    QString configPath_;
    QLineEdit* inputEdit_ = nullptr;
    QLineEdit* titleEdit_ = nullptr;
    QLineEdit* listingEdit_ = nullptr;
    QComboBox* simCombo_ = nullptr;
    QLineEdit* versionEdit_ = nullptr;
    QSpinBox* cpuSpin_ = nullptr;
    QLabel* preview_ = nullptr;
    QLabel* status_ = nullptr;
};

}  // namespace app
