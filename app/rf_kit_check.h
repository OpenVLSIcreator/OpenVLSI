#pragma once
// BiCMOS / RF PDK kit rule validator (P2 gap C20):
// strictly kit-driven checks (zero hardcoded foundry names, layers, or voltages).
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct RfKitSpec {
    QString kitName;
    QStringList requiredDevices;     // caller supplies e.g. {"hbt", "mim", "inductor"}
    QStringList availableDevices;
    double maxFreqGhz = 0.0;
    double minViaDensity = 0.0;
    double actualViaDensity = 0.0;
};

struct KitCheckFinding {
    QString check;
    bool passed = true;
    QString message;
};

QList<KitCheckFinding> validateRfPdkKit(const RfKitSpec& spec);

class RfKitCheckPanel : public QWidget {
    Q_OBJECT
public:
    explicit RfKitCheckPanel(QWidget* parent = nullptr);
    void evaluate(const RfKitSpec& spec);
    // Loads a kit spec JSON {kitName, requiredDevices, availableDevices, maxFreqGhz, minViaDensity, actualViaDensity} and evaluates it.
    bool loadKitJson(const QString& path);
    // Scans a SPICE/model file (.model / .subckt) to auto-populate availableDevices before evaluation.
    bool loadAvailableDevicesFromSpice(const QString& path, RfKitSpec* spec) const;
    int failureCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {640, 300}; }

private:
    QList<KitCheckFinding> findings_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
