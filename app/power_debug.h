#pragma once
// Power-aware debug cockpit (P2 gap V8):
// UPF source code pane, domain tree, and state/mode table.
#include "app/power_intent.h"

#include <QJsonObject>
#include <QString>
#include <QWidget>

class QPlainTextEdit;
class QTableWidget;
class QTreeWidget;

namespace app {

class PowerDebugWidget : public QWidget {
    Q_OBJECT
public:
    explicit PowerDebugWidget(QWidget* parent = nullptr);
    void setModel(const PowerIntentModel& model);
    // Parses an IEEE 1801 UPF file (create_power_domain, set_domain_supply_net, set_isolation, set_retention) into the cockpit.
    bool loadUpfFile(const QString& path);
    QString sourceText() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {880, 480}; }

private:
    PowerIntentModel model_;
    QTreeWidget* domainTree_ = nullptr;
    QTableWidget* stateTable_ = nullptr;
    QPlainTextEdit* sourcePane_ = nullptr;
};

}  // namespace app
