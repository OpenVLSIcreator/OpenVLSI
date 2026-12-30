#pragma once
// Low-power UPF rule-check violation browser (P2 gap U4), UPF error/warning view (P2 gap U6),
// and Golden + Supplemental UPF flow helper (P2 gap L14).
#include "app/power_intent.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QPushButton;
class QTableWidget;
class QTabWidget;
class QTextBrowser;
class QTreeWidget;

namespace app {

struct UpfDiagnostic {
    QString rule;         // e.g. "MV-001", "UPF-002", "PST-001"
    QString category;     // e.g. "Supply Nets", "Isolation", "Power States", "Domains"
    QString severity;     // "error" | "warning"
    QString description;
    QString commandHint;  // clickable command link inside report pane

    QJsonObject toJson() const;
};

QList<UpfDiagnostic> checkPowerIntentRules(const PowerIntentModel& model);

// L14: Keep golden UPF file strictly untouched; append tool edits into supplementalPath.
bool appendSupplementalUpf(const QString& goldenPath, const QString& supplementalPath,
                           const QStringList& deltaLines, QString* combinedOut = nullptr,
                           QString* error = nullptr);

// U4: Category tree (Title / Count / Description) beside report pane with clickable commands.
class UpfViolationsWidget : public QWidget {
    Q_OBJECT
public:
    explicit UpfViolationsWidget(QWidget* parent = nullptr);
    void setModel(const PowerIntentModel& model);
    void regenerate();
    QTreeWidget* categoryTree() const { return tree_; }
    QTextBrowser* reportPane() const { return report_; }
    int diagnosticCount() const { return diags_.size(); }
    QJsonObject stateJson() const;

signals:
    void commandClicked(const QString& command);

private:
    void updateReportForCategory(const QString& category);

    PowerIntentModel model_;
    QList<UpfDiagnostic> diags_;
    QTreeWidget* tree_ = nullptr;
    QTextBrowser* report_ = nullptr;
    QPushButton* regenBtn_ = nullptr;
};

// U6: Type / Description table with count badge, disabled when empty.
class UpfDiagnosticsWidget : public QWidget {
    Q_OBJECT
public:
    explicit UpfDiagnosticsWidget(QWidget* parent = nullptr);
    void setDiagnostics(const QList<UpfDiagnostic>& diags);
    QTableWidget* table() const { return table_; }
    int count() const { return diags_.size(); }
    QJsonObject stateJson() const;

private:
    QList<UpfDiagnostic> diags_;
    QTableWidget* table_ = nullptr;
};

// Combined tabbed window housing U4 + U6 (disables U6 tab when count == 0).
class UpfCheckerWindow : public QWidget {
    Q_OBJECT
public:
    explicit UpfCheckerWindow(QWidget* parent = nullptr);
    void setModel(const PowerIntentModel& model);
    QTabWidget* tabs() const { return tabs_; }
    UpfViolationsWidget* violations() const { return violations_; }
    UpfDiagnosticsWidget* diagnostics() const { return diagnostics_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {900, 520}; }

private:
    QTabWidget* tabs_ = nullptr;
    UpfViolationsWidget* violations_ = nullptr;
    UpfDiagnosticsWidget* diagnostics_ = nullptr;
};

}  // namespace app
