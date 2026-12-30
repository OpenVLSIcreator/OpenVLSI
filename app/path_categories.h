#pragma once
// Timing path categories / collections with custom ordered rules (P1 gap T3):
// builds on app::TimingPath (app/path_inspector.h) with priority-ordered or multi-tag
// classification, per-category WNS/TNS/top-endpoint summaries, strict validation,
// atomic QSaveFile JSON preset persistence, and an inline-editable PathCategoriesPanel.
#include "app/path_inspector.h"
#include "app/theme.h"

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <optional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace app {

constexpr int kPathCategorySchemaVersion = 1;

// Counts combinational logic levels (non-net arcs) in a TimingPath.
// Uses dataSegs when present; otherwise mirrors path_inspector's point-to-segment rule.
int pathLogicLevels(const TimingPath& path);

// True when launch and capture clocks are both non-empty and differ.
bool isCrossDomainPath(const TimingPath& path);

struct PathCategoryRule {
    QString name;
    int priority = 100;                // lower runs first (ties preserve order)
    bool enabled = true;
    QString color;                     // "#rrggbb" or valid colour name; empty uses Theme accent
    QString kind;                      // "", "setup", or "hold"
    QString fromGlob;                  // anchored wildcard on startpoint (leading '!' negates non-empty match)
    QString throughGlob;               // anchored wildcard on any point/segment/net/CRP (leading '!' negates)
    QString toGlob;                    // anchored wildcard on endpoint (leading '!' negates non-empty match)
    QString launchClockGlob;           // anchored wildcard on launchClock (leading '!' negates non-empty match)
    QString captureClockGlob;          // anchored wildcard on captureClock (leading '!' negates non-empty match)
    bool crossDomainOnly = false;      // require non-empty launchClock != captureClock
    bool failingOnly = false;          // require slackNs < 0.0
    std::optional<double> minSlackNs;  // inclusive lower bound on slackNs
    std::optional<double> maxSlackNs;  // inclusive upper bound on slackNs
    std::optional<int> minLevels;      // inclusive lower bound on pathLogicLevels(path)
    std::optional<int> maxLevels;      // inclusive upper bound on pathLogicLevels(path)

    bool isCatchAll() const;
    bool validate(QString* error = nullptr) const;
    bool matches(const TimingPath& path, QString* error = nullptr, bool* ok = nullptr) const;
    QString ruleSummary() const;
    QColor displayColor(const Theme& theme = Theme::current()) const;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, PathCategoryRule* out, QString* error = nullptr);

    bool operator==(const PathCategoryRule& other) const;
    bool operator!=(const PathCategoryRule& other) const { return !(*this == other); }
};

struct PathCategorySummary {
    QString name;
    QString color;
    QString ruleSummary;
    bool enabled = true;
    bool isFallback = false;    // true only for synthetic unmatched "Uncategorized" bucket
    int count = 0;
    int failingCount = 0;
    bool hasSlack = false;      // false when count == 0
    double worstSlackNs = 0.0;  // minimum slackNs across matched paths when hasSlack == true
    double tnsNs = 0.0;         // exact sum of negative slacks only (0.0 when failingCount == 0)
    QStringList topEndpoints;   // unique endpoints ordered worst-slack-first
    QList<int> pathIndices;     // matched indices into input paths, ordered worst-slack-first

    QJsonObject toJson() const;
};

struct PathCategorizationResult {
    QList<PathCategorySummary> summaries;
    QList<QStringList> pathCategories;  // parallel to input paths
    int totalPaths = 0;
    int uncategorizedCount = 0;
};

// Built-in starter categories ordered by priority:
// Violating Setup, Violating Hold, Cross-Domain, Reg-to-Reg, Input-to-Reg, Reg-to-Output, Feedthrough, Uncategorized.
QList<PathCategoryRule> defaultPathCategories(const Theme& theme = Theme::current());

// Validates every rule and rejects duplicate names (case-insensitive trimmed).
bool validatePathCategoryRules(const QList<PathCategoryRule>& rules, QString* error = nullptr);

// Deterministic classifier: evaluates enabled rules in (priority ascending, input index ascending) order.
// multiTag == false: first matching enabled rule wins.
// multiTag == true: all matching enabled non-catch-all rules receive the path; catch-all rules apply only if none matched.
// Fails closed (sets *ok=false, writes *error, returns empty result) on invalid rules, duplicate names, negative maxTopEndpoints,
// or non-finite path slack.
PathCategorizationResult categorizePaths(const QList<TimingPath>& paths,
                                         const QList<PathCategoryRule>& rules,
                                         bool multiTag = false,
                                         int maxTopEndpoints = 5,
                                         QString* error = nullptr,
                                         bool* ok = nullptr);

class PathCategoryStore {
public:
    PathCategoryStore() = default;
    explicit PathCategoryStore(QList<PathCategoryRule> rules, bool multiTag = false);

    const QList<PathCategoryRule>& rules() const { return rules_; }
    bool multiTag() const { return multiTag_; }
    void setMultiTag(bool on) { multiTag_ = on; }
    int count() const { return (int)rules_.size(); }
    bool isEmpty() const { return rules_.isEmpty(); }

    int indexOf(const QString& name) const;
    const PathCategoryRule* find(const QString& name) const;

    bool replaceAll(const QList<PathCategoryRule>& rules, QString* error = nullptr);
    bool addRule(const PathCategoryRule& rule, QString* error = nullptr);
    bool updateRule(const QString& existingName, const PathCategoryRule& updated, QString* error = nullptr);
    bool removeRule(const QString& name, QString* error = nullptr);
    bool setRuleEnabled(const QString& name, bool enabled, QString* error = nullptr);
    bool moveRule(const QString& name, int delta, QString* error = nullptr);
    void loadDefaults(const Theme& theme = Theme::current());

    PathCategorizationResult categorize(const QList<TimingPath>& paths,
                                        int maxTopEndpoints = 5,
                                        QString* error = nullptr,
                                        bool* ok = nullptr) const;

    QJsonObject toJson() const;
    bool fromJson(const QJsonObject& obj, QString* error = nullptr);
    bool saveToFile(const QString& filePath, QString* error = nullptr) const;
    bool loadFromFile(const QString& filePath, QString* error = nullptr);

private:
    void sortByPriority();
    void normalizePriorities();

    QList<PathCategoryRule> rules_;
    bool multiTag_ = false;
};

class PathCategoriesPanel : public QWidget {
    Q_OBJECT
public:
    explicit PathCategoriesPanel(QWidget* parent = nullptr);

    void setPaths(const QList<TimingPath>& paths);
    const QList<TimingPath>& paths() const { return paths_; }

    const PathCategoryStore& store() const { return store_; }
    bool setRules(const QList<PathCategoryRule>& rules, QString* error = nullptr);
    void loadDefaultRules();
    void setMultiTag(bool on);
    bool multiTag() const { return store_.multiTag(); }

    bool savePreset(const QString& filePath, QString* error = nullptr) const;
    bool loadPreset(const QString& filePath, QString* error = nullptr);

    bool selectCategory(const QString& name);
    QString selectedCategory() const;
    QList<TimingPath> pathsInCategory(const QString& name) const;
    const PathCategorizationResult& lastResult() const { return result_; }

    QTableWidget* table() const { return table_; }
    QLabel* errorLabel() const { return errorLabel_; }
    QWidget* editorWidget() const { return editor_; }
    QCheckBox* multiTagCheck() const { return multiTagCheck_; }
    QPushButton* addButton() const { return addBtn_; }
    QPushButton* editButton() const { return editBtn_; }
    QPushButton* deleteButton() const { return deleteBtn_; }
    QPushButton* moveUpButton() const { return moveUpBtn_; }
    QPushButton* moveDownButton() const { return moveDownBtn_; }
    QPushButton* toggleButton() const { return toggleBtn_; }
    QPushButton* defaultsButton() const { return defaultsBtn_; }
    QPushButton* saveRuleButton() const { return saveRuleBtn_; }
    QPushButton* cancelRuleButton() const { return cancelRuleBtn_; }

    // Inline editor fields (accessible for direct tests and automation)
    QLineEdit* nameEdit() const { return nameEdit_; }
    QSpinBox* prioritySpin() const { return prioritySpin_; }
    QLineEdit* colorEdit() const { return colorEdit_; }
    QComboBox* kindCombo() const { return kindCombo_; }
    QLineEdit* fromEdit() const { return fromEdit_; }
    QLineEdit* throughEdit() const { return throughEdit_; }
    QLineEdit* toEdit() const { return toEdit_; }
    QLineEdit* launchClockEdit() const { return launchClockEdit_; }
    QLineEdit* captureClockEdit() const { return captureClockEdit_; }
    QCheckBox* crossDomainCheck() const { return crossDomainCheck_; }
    QCheckBox* failingOnlyCheck() const { return failingOnlyCheck_; }
    QLineEdit* minSlackEdit() const { return minSlackEdit_; }
    QLineEdit* maxSlackEdit() const { return maxSlackEdit_; }
    QLineEdit* minLevelsEdit() const { return minLevelsEdit_; }
    QLineEdit* maxLevelsEdit() const { return maxLevelsEdit_; }

    QJsonObject state() const;

signals:
    void categorySelected(const QString& name, const QList<TimingPath>& matchingPaths);
    void rulesChanged();
    void validationError(const QString& message);

private:
    void openAddEditor();
    void openEditEditor();
    void closeEditor();
    bool commitEditor();
    void deleteSelectedRule();
    void moveSelectedRule(int delta);
    void toggleSelectedRule();
    void refreshTable(const QString& keepSelected = {});
    void updateActionStates();
    void emitCurrentSelection();
    void showError(const QString& message);
    void clearError();
    bool readEditorRule(PathCategoryRule* out, QString* error) const;

    PathCategoryStore store_;
    QList<TimingPath> paths_;
    PathCategorizationResult result_;
    QString editingName_;  // non-empty while editing an existing rule
    bool quiet_ = false;

    QTableWidget* table_ = nullptr;
    QLabel* errorLabel_ = nullptr;
    QCheckBox* multiTagCheck_ = nullptr;
    QPushButton* addBtn_ = nullptr;
    QPushButton* editBtn_ = nullptr;
    QPushButton* deleteBtn_ = nullptr;
    QPushButton* moveUpBtn_ = nullptr;
    QPushButton* moveDownBtn_ = nullptr;
    QPushButton* toggleBtn_ = nullptr;
    QPushButton* defaultsBtn_ = nullptr;

    QWidget* editor_ = nullptr;
    QLineEdit* nameEdit_ = nullptr;
    QSpinBox* prioritySpin_ = nullptr;
    QLineEdit* colorEdit_ = nullptr;
    QComboBox* kindCombo_ = nullptr;
    QLineEdit* fromEdit_ = nullptr;
    QLineEdit* throughEdit_ = nullptr;
    QLineEdit* toEdit_ = nullptr;
    QLineEdit* launchClockEdit_ = nullptr;
    QLineEdit* captureClockEdit_ = nullptr;
    QCheckBox* crossDomainCheck_ = nullptr;
    QCheckBox* failingOnlyCheck_ = nullptr;
    QLineEdit* minSlackEdit_ = nullptr;
    QLineEdit* maxSlackEdit_ = nullptr;
    QLineEdit* minLevelsEdit_ = nullptr;
    QLineEdit* maxLevelsEdit_ = nullptr;
    QPushButton* saveRuleBtn_ = nullptr;
    QPushButton* cancelRuleBtn_ = nullptr;
};

}  // namespace app
