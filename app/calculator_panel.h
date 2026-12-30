#pragma once
// Standalone Calculator form (P1 gap W4): in-context results DB bar, expression buffer, algebraic/RPN stack,
// numeric/operator/SI keypad, searchable categorized panel over all sim::functions(), named memories with atomic JSON
// persistence, reusable templates, step-by-step derivation, and exact CLI parity via sim::evaluate().
#include "sim/calc.h"
#include "sim/run.h"

#include <QDialog>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTreeWidget;

namespace app {

constexpr int kCalculatorStoreSchemaVersion = 1;

struct MemoryEntry {
    QString name;
    QString expression;
    QString lastValueText;
    QString comment;
};

struct CalcTemplate {
    QString name;
    QString category;
    QString expression;
    QString description;
    bool builtIn = false;
};

struct CalcHistoryEntry {
    QString expression;
    QString resultText;
    bool ok = false;
};

class CalculatorStore : public QObject {
    Q_OBJECT
public:
    explicit CalculatorStore(QObject* parent = nullptr);

    // Memories (substitutes @name or $name with parenthesized expression; rejects cycles fail-closed)
    bool setMemory(const QString& name, const QString& expression, const QString& comment = {},
                   const QString& lastValueText = {}, QString* error = nullptr);
    const MemoryEntry* findMemory(const QString& name) const;
    bool removeMemory(const QString& name);
    const QList<MemoryEntry>& memories() const { return memories_; }
    bool expandMemories(const QString& expr, QString* out, QString* error = nullptr) const;

    // Templates
    const QList<CalcTemplate>& templates() const { return templates_; }
    bool addTemplate(const CalcTemplate& tpl, QString* error = nullptr);
    bool removeTemplate(const QString& name);

    // Algebraic/RPN Stack
    const QStringList& stack() const { return stack_; }
    void push(const QString& expr);
    QString pop();
    bool dup();
    bool swap();
    bool combineBinaryOp(const QString& op, QString* error = nullptr);
    bool applyUnaryFunc(const QString& funcName, QString* error = nullptr);
    void clearStack();

    // History
    const QList<CalcHistoryEntry>& history() const { return history_; }
    void recordHistory(const QString& expr, const QString& resultText, bool ok);

    // Strict schema-v1 JSON persistence (atomic QSaveFile; leaves state untouched on failure)
    QJsonObject toJson() const;
    bool fromJson(const QJsonObject& obj, QString* error = nullptr);
    bool saveJsonFile(const QString& path, QString* error = nullptr) const;
    bool loadJsonFile(const QString& path, QString* error = nullptr);

signals:
    void changed();

private:
    void loadBuiltInTemplates();
    QList<MemoryEntry> memories_;
    QList<CalcTemplate> templates_;
    QStringList stack_;
    QList<CalcHistoryEntry> history_;
    static constexpr int kMaxHistory = 100;
};

class CalculatorPanel : public QWidget {
    Q_OBJECT
public:
    explicit CalculatorPanel(QWidget* parent = nullptr);
    explicit CalculatorPanel(CalculatorStore* store, QWidget* parent = nullptr);

    CalculatorStore* store() const { return store_; }

    void setPlots(const std::vector<sim::Plot>& plots, const QString& dbLabel = {});
    void setLookup(sim::Lookup lookup, const QStringList& signalHints = {}, const QString& dbLabel = {});

    void setExpression(const QString& expr);
    QString expression() const;
    void insertText(const QString& text);
    QString parenBalanceWarning() const;

    // Expands @mem/$mem, evaluates via sim::evaluate() with full derivation steps. Exact CLI parity.
    bool evaluateExpression(const QString& expr, bool recordHistory = true,
                            sim::Wave* outWave = nullptr, QString* outText = nullptr, QString* outError = nullptr);
    QString lastResultText() const { return lastResultText_; }
    QString lastError() const { return lastError_; }
    QString derivationText() const;

    void setFunctionFilter(const QString& filter);
    int visibleFunctionCount() const;
    QJsonObject stateJson() const;

    // Widget accessors for UI tests
    QPlainTextEdit* expressionEdit() const { return exprEdit_; }
    QLineEdit* functionSearchEdit() const { return funcSearch_; }
    QTreeWidget* functionTree() const { return funcTree_; }
    QListWidget* stackList() const { return stackList_; }
    QTableWidget* memoryTable() const { return memTable_; }
    QListWidget* templateList() const { return tplList_; }
    QPlainTextEdit* derivationEdit() const { return derivEdit_; }
    QLabel* resultLabel() const { return resultLabel_; }
    QTabWidget* assistantTabs() const { return tabs_; }

signals:
    void expressionEvaluated(const QString& expr, bool ok, const QString& resultText);
    void plotRequested(const QString& expr);
    void addOutputRequested(const QString& name, const QString& expr);

private:
    void buildUi();
    void rebuildFunctionTree(const QString& filter);
    void refreshStack();
    void refreshMemories();
    void refreshTemplates();
    void refreshParenIndicator();
    void applyTheme();

    CalculatorStore* store_ = nullptr;
    bool ownsStore_ = false;
    std::vector<sim::Plot> ownedPlots_;
    sim::Lookup lookup_;
    QString dbLabel_;
    QString lastResultText_;
    QString lastError_;
    bool lastOk_ = false;

    QLabel* dbLabelWidget_ = nullptr;
    QLabel* plotKindsLabel_ = nullptr;
    QComboBox* signalCombo_ = nullptr;
    QPlainTextEdit* exprEdit_ = nullptr;
    QLabel* parenLabel_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QLineEdit* funcSearch_ = nullptr;
    QTreeWidget* funcTree_ = nullptr;
    QLabel* funcDoc_ = nullptr;
    QListWidget* stackList_ = nullptr;
    QTableWidget* memTable_ = nullptr;
    QLineEdit* memNameEdit_ = nullptr;
    QLineEdit* memCommentEdit_ = nullptr;
    QLineEdit* tplFilter_ = nullptr;
    QListWidget* tplList_ = nullptr;
    QPlainTextEdit* derivEdit_ = nullptr;
    QLabel* resultLabel_ = nullptr;
    QPushButton* evalBtn_ = nullptr;
    QPushButton* plotBtn_ = nullptr;
    QPushButton* outBtn_ = nullptr;
    QPushButton* copyBtn_ = nullptr;
};

class CalculatorDialog : public QDialog {
    Q_OBJECT
public:
    explicit CalculatorDialog(QWidget* parent = nullptr);
    CalculatorPanel* panel() const { return panel_; }
    QSize sizeHint() const override { return {1020, 640}; }
private:
    CalculatorPanel* panel_ = nullptr;
};

}  // namespace app
