#pragma once
// Testbench summary window (P2 gap F12): ADE-shaped combined view over a single JSON run config:
// Design (lib/cell/view), Analyses table (#, Type, Arguments, Enable), Design Variables table (#, Name, Value),
// Outputs table (#, Name, Expr, Value, Plot, Save, March), status bar (temperature/simulator/plotting mode),
// right-hand quick launcher strip, and bidirectional SPICE netlist/run-config round-trip.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace app {

struct TbAnalysisRow {
    QString type;
    QString arguments;
    bool enabled = true;
};

struct TbVariableRow {
    QString name;
    QString value;
};

struct TbOutputRow {
    QString name;
    QString expression;
    QString lastValue;
    bool plot = true;
    bool save = true;
    bool march = false;
};

struct TestbenchConfig {
    QString library;
    QString cell;
    QString view;
    QString simulator = QStringLiteral("treespice");
    double temperatureC = 27.0;
    QString plotMode = QStringLiteral("replace");  // "replace" | "append"
    QList<TbAnalysisRow> analyses;
    QList<TbVariableRow> variables;
    QList<TbOutputRow> outputs;

    bool validate(QString* error = nullptr) const;
    QString toSpiceDeckFragment(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, TestbenchConfig* out, QString* error = nullptr);
};

class TestbenchSummaryWidget : public QWidget {
    Q_OBJECT
public:
    explicit TestbenchSummaryWidget(QWidget* parent = nullptr);

    bool setConfig(const TestbenchConfig& cfg, QString* error = nullptr);
    TestbenchConfig config() const;
    QJsonObject stateJson() const;

    QLineEdit* libraryEdit() const { return libEdit_; }
    QLineEdit* cellEdit() const { return cellEdit_; }
    QLineEdit* viewEdit() const { return viewEdit_; }
    QTableWidget* analysesTable() const { return analysesTable_; }
    QTableWidget* variablesTable() const { return varsTable_; }
    QTableWidget* outputsTable() const { return outputsTable_; }
    QComboBox* plotModeCombo() const { return plotModeCombo_; }

    QSize sizeHint() const override { return {980, 620}; }

signals:
    void configChanged(const app::TestbenchConfig& cfg);
    void runRequested(const app::TestbenchConfig& cfg);
    void launchRequested(const QString& tool);

private:
    void syncUi(const TestbenchConfig& cfg);
    void collectFromUi();
    void addAnalysisRow(const TbAnalysisRow& r = {});
    void addVariableRow(const TbVariableRow& r = {});
    void addOutputRow(const TbOutputRow& r = {});

    TestbenchConfig cfg_;
    bool quiet_ = false;
    QLineEdit* libEdit_ = nullptr;
    QLineEdit* cellEdit_ = nullptr;
    QLineEdit* viewEdit_ = nullptr;
    QLineEdit* tempEdit_ = nullptr;
    QComboBox* simCombo_ = nullptr;
    QComboBox* plotModeCombo_ = nullptr;
    QTableWidget* analysesTable_ = nullptr;
    QTableWidget* varsTable_ = nullptr;
    QTableWidget* outputsTable_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

}  // namespace app
