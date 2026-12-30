#pragma once
// Low-power UPF intent model and Power State Table (PST) panel (P2 gaps U1 + U3):
// power domains, supply ports/nets, isolation & retention rules, legal/illegal PST matrix,
// UPF script exporter, and strict JSON round-trip.
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct PowerDomain {
    QString name;
    QString supplyNet;
    QString groundNet;
    QStringList elements;
    bool hasIsolation = false;
    QString clampValue = QStringLiteral("0");
    bool hasRetention = false;
};

struct PstRow {
    QString stateName;
    QMap<QString, QString> supplyStates;  // supply -> "on_1v2" | "off" | "sleep_0v8"
    bool legal = true;
};

struct PowerIntentModel {
    QList<PowerDomain> domains;
    QList<PstRow> pst;

    bool validate(QString* error = nullptr) const;
    QString exportUpf() const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, PowerIntentModel* out, QString* error = nullptr);
};

class PowerIntentWidget : public QWidget {
    Q_OBJECT
public:
    explicit PowerIntentWidget(QWidget* parent = nullptr);
    void setModel(const PowerIntentModel& model);
    QTableWidget* domainsTable() const { return domainsTable_; }
    QTableWidget* pstTable() const { return pstTable_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {840, 480}; }

private:
    PowerIntentModel model_;
    QLabel* summary_ = nullptr;
    QTableWidget* domainsTable_ = nullptr;
    QTableWidget* pstTable_ = nullptr;
};

}  // namespace app
