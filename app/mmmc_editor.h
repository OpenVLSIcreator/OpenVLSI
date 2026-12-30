#pragma once
// MMMC (Multi-Mode Multi-Corner) configuration editor (P2 gap T15):
// library sets, RC corners, delay corners, constraint modes, and analysis views (setup/hold active flags),
// strict validation, Tcl/OpenSTA snippet export, and JSON round-trip.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct MmmcAnalysisView {
    QString name;
    QString constraintMode;
    QString delayCorner;
    QString librarySet;
    QString rcCorner;
    bool activeSetup = true;
    bool activeHold = true;
};

struct MmmcConfig {
    QList<MmmcAnalysisView> views;

    bool validate(QString* error = nullptr) const;
    QString exportTcl() const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, MmmcConfig* out, QString* error = nullptr);
};

class MmmcEditorWidget : public QWidget {
    Q_OBJECT
public:
    explicit MmmcEditorWidget(QWidget* parent = nullptr);
    bool setConfig(const MmmcConfig& cfg, QString* error = nullptr);
    bool saveConfigJson(const QString& path) const;
    bool loadConfigJson(const QString& path, QString* error = nullptr);
    bool exportTclFile(const QString& path) const;
    MmmcConfig config() const { return cfg_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {880, 420}; }

private:
    MmmcConfig cfg_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
