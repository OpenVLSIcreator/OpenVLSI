#pragma once
// Open PDK and declarative flow-config interop (P2 gap C6):
// neutral schema v1 JSON round-trip with zero hardcoded foundry names or paths.
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPlainTextEdit;

namespace app {

struct FlowConfigInterop {
    QString designName;
    QString topModule;
    QString pdkName;
    QString techLef;
    QStringList stdcellLefs;
    QStringList libertyFiles;
    double clockPeriodNs = 0.0;

    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, FlowConfigInterop* out, QString* error = nullptr);
};

class FlowConfigPanel : public QWidget {
    Q_OBJECT
public:
    explicit FlowConfigPanel(QWidget* parent = nullptr);
    void setConfig(const FlowConfigInterop& cfg);
    bool saveConfigJson(const QString& path) const;
    bool loadConfigJson(const QString& path, QString* error = nullptr);
    bool exportOpenRoadVars(const QString& path) const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {640, 380}; }

private:
    FlowConfigInterop cfg_;
    QLabel* status_ = nullptr;
    QPlainTextEdit* jsonView_ = nullptr;
};

}  // namespace app
