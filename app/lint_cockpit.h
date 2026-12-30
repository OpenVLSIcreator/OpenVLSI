#pragma once
// Lint cockpit Rule Organizer (P2 gap V12):
// rule groups, enable checkboxes, rule ID, description, severity, and args.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QTableWidget;

namespace app {

struct LintRuleEntry {
    QString group;
    QString ruleId;
    QString description;
    QString severity;  // "error" | "warning" | "info"
    QString args;
    bool enabled = true;
};

class LintCockpitWidget : public QWidget {
    Q_OBJECT
public:
    explicit LintCockpitWidget(QWidget* parent = nullptr);
    void setRules(const QList<LintRuleEntry>& rules);
    // Runs live verilator --lint-only -Wall on verilogPath and populates structured rule entries.
    bool runVerilatorLint(const QString& verilogPath);
    bool setRuleEnabled(const QString& ruleId, bool enabled);
    int enabledCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {840, 420}; }

private:
    QList<LintRuleEntry> rules_;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
