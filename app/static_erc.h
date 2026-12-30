#pragma once
// Voltage-aware transistor-level static ERC matrix (P2 gap C16, CVC-class):
// evaluates floating gates, gate-oxide overvoltage, pass-gate Vth drops, and bulk/well forward-bias violations
// across a user-defined power-mode voltage matrix. No hardcoded PDK voltages: all limits come from input rules.
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QTableWidget;

namespace app {

struct MosDevice {
    QString name;
    bool isPmos = false;
    QString gateNet;
    QString drainNet;
    QString sourceNet;
    QString bulkNet;
    double vthMag = 0.4;       // |Vth| in V (from kit/model)
    double maxVgsAbs = 1.32;   // oxide breakdown limit (from kit/rule)
};

struct PowerMode {
    QString name;                       // e.g. "active", "sleep", "power_down"
    QMap<QString, double> netVoltages;  // known rail/net DC voltages (absent = floating/unknown)
};

struct ErcViolation {
    QString mode;
    QString rule;       // "floating_gate" | "overvoltage" | "pass_gate_vth" | "well_bias"
    QString device;
    QString net;
    QString detail;

    QJsonObject toJson() const;
};

QList<ErcViolation> runStaticErc(const QList<MosDevice>& devices,
                                 const QList<PowerMode>& modes,
                                 double wellForwardTolV = 0.05);

class StaticErcWidget : public QWidget {
    Q_OBJECT
public:
    explicit StaticErcWidget(QWidget* parent = nullptr);

    void setResults(const QList<ErcViolation>& violations);
    void setModeFilter(const QString& mode);
    int visibleRowCount() const;
    QJsonObject stateJson() const;

    QSize sizeHint() const override { return {860, 480}; }

private:
    void refill();

    QList<ErcViolation> violations_;
    QComboBox* modeFilter_ = nullptr;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
