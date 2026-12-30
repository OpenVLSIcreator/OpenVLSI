#pragma once
// Constraint store with full SDC Tcl parser/importer, atomic .sdc/.json round-trip, syntax checker,
// and spreadsheet widget with category browser tree, inline editing, inline adder row, and diagnostics strip (P1 gap F2).
#include "app/constraint_forms.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QWidget>

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QTableWidget;
class QTreeWidget;

namespace app {

constexpr int kConstraintStoreSchemaVersion = 1;

enum class SdcSeverity {
    Info,
    Warning,
    Error,
};

QString sdcSeverityName(SdcSeverity severity);

struct SdcDiagnostic {
    int line = 0;         // 1-based source line when importing SDC, or 0 if not line-specific
    int rowId = 0;        // ConstraintRow::id, or 0 if not row-specific
    SdcSeverity severity = SdcSeverity::Error;
    QString message;
    QString sdc;          // Equivalent or offending SDC command text

    QJsonObject toJson() const;
};

struct SdcImportResult {
    bool ok = true;
    int importedCount = 0;
    int passthroughCount = 0;  // Unknown SDC commands preserved verbatim (comments/blanks excluded)
    int commentCount = 0;
    int blankCount = 0;
    int warningCount = 0;
    int errorCount = 0;
    QList<SdcDiagnostic> diagnostics;

    QString summary() const;
    QString firstError() const;
};

struct ConstraintRow {
    int id = 0;
    bool enabled = true;
    TimingConstraint constraint;
    QString comment;
    bool isPassthrough = false;
    QString rawSdc;

    bool isBlankLine() const;
    bool isCommentLine() const;
    bool isUnknownCommand() const;
    QString effectiveSdc(QString* error = nullptr) const;
    bool operator==(const ConstraintRow& other) const;
    bool operator!=(const ConstraintRow& other) const { return !(*this == other); }
};

enum class ConstraintCategory {
    All,
    Clocks,
    GeneratedClocks,
    IoDelays,
    FalsePaths,
    MulticyclePaths,
    DelayBounds,
    ClockGroups,
    ClockUncertainty,
    Passthrough,
    Invalid,
};

QString constraintCategoryName(ConstraintCategory category);
QString constraintCategoryLabel(ConstraintCategory category);
bool parseConstraintCategory(const QString& text, ConstraintCategory* out);
bool rowMatchesCategory(const ConstraintRow& row, ConstraintCategory category);

// Standalone SDC command parser for a single command or paired setup+hold lines (used by importer, inline edit, and adder row).
// Fails closed with a plain-word message in *error and leaves *out untouched on failure.
bool parseSdcCommand(const QString& text, TimingConstraint* out, QString* error = nullptr);

// Formats and applies compact spreadsheet Key Params edits (e.g. "period=8 wave=1:4", "-0.25 min fall", "setup=3 hold=2").
QString formatConstraintKeyParams(const TimingConstraint& constraint);
bool applyConstraintKeyParams(const TimingConstraint& base, const QString& text,
                              TimingConstraint* out, QString* error = nullptr);
QString formatConstraintTargetSummary(const ConstraintRow& row);

// Ordered collection of TimingConstraint and preserved passthrough SDC rows with atomic persistence and undo/redo.
class ConstraintStore : public QObject {
    Q_OBJECT
public:
    explicit ConstraintStore(QObject* parent = nullptr);

    // CRUD (returns assigned positive row id, or 0 on failure)
    int addConstraint(const TimingConstraint& constraint, const QString& comment = {}, bool enabled = true);
    int addPassthrough(const QString& rawSdc, const QString& comment = {}, bool enabled = true);
    int insertConstraint(int index, const TimingConstraint& constraint, const QString& comment = {}, bool enabled = true);
    bool updateConstraint(int id, const TimingConstraint& constraint, QString* error = nullptr);
    bool updatePassthrough(int id, const QString& rawSdc, QString* error = nullptr);
    bool replaceRowWithConstraint(int id, const TimingConstraint& constraint, QString* error = nullptr);
    bool removeConstraint(int id);
    int duplicateConstraint(int id);
    bool moveConstraint(int id, int newIndex);
    bool moveConstraintBy(int id, int delta);
    bool setEnabled(int id, bool enabled);
    bool setComment(int id, const QString& comment);
    void clear();

    int rowCount() const { return rows_.size(); }
    const QList<ConstraintRow>& rows() const { return rows_; }
    int indexOfId(int id) const;
    const ConstraintRow* findById(int id) const;
    void replaceAll(const QList<ConstraintRow>& newRows);

    // Snapshot undo / redo
    bool canUndo() const { return !undoStack_.isEmpty(); }
    bool canRedo() const { return !redoStack_.isEmpty(); }
    bool undo();
    bool redo();
    void clearHistory();

    // SDC import / export (import fails closed atomically on any Error diagnostic; save uses QSaveFile)
    bool importSdcText(const QString& text, SdcImportResult* result = nullptr, bool replace = true);
    bool loadSdcFile(const QString& path, SdcImportResult* result = nullptr, bool replace = true);
    QString exportSdcText(QString* error = nullptr) const;
    bool saveSdcFile(const QString& path, QString* error = nullptr) const;

    // Strict schema-v1 JSON persistence (leaves store untouched on error; save uses QSaveFile)
    QJsonObject toJson(QString* error = nullptr) const;
    bool fromJson(const QJsonObject& obj, QString* error = nullptr);
    bool saveJsonFile(const QString& path, QString* error = nullptr) const;
    bool loadJsonFile(const QString& path, QString* error = nullptr);

    // Validation & diagnostics
    SdcDiagnostic checkRow(int id) const;
    QList<SdcDiagnostic> checkAll(bool includeOk = false) const;
    int errorCount() const;
    int warningCount() const;
    int countForCategory(ConstraintCategory category) const;

signals:
    void changed();

private:
    void pushUndoSnapshot();
    int allocateId();
    static bool parseSdcStatements(const QString& text, QList<ConstraintRow>* outRows,
                                   SdcImportResult* result);

    QList<ConstraintRow> rows_;
    int nextId_ = 1;
    QList<QList<ConstraintRow>> undoStack_;
    QList<QList<ConstraintRow>> redoStack_;
    static constexpr int kMaxUndoSteps = 100;
};

// Spreadsheet + category browser tree + inline adder row + context menu + diagnostics/preview strip.
class ConstraintTableWidget : public QWidget {
    Q_OBJECT
public:
    enum Column {
        ColOn = 0,
        ColIndex = 1,
        ColKind = 2,
        ColTarget = 3,
        ColParams = 4,
        ColSdc = 5,
        ColStatus = 6,
        ColCount = 7,
    };

    explicit ConstraintTableWidget(QWidget* parent = nullptr);
    explicit ConstraintTableWidget(ConstraintStore* store, QWidget* parent = nullptr);

    ConstraintStore* store() const { return store_; }

    void setEditable(bool editable);
    bool isEditable() const { return editable_; }

    void selectCategory(ConstraintCategory category);
    ConstraintCategory selectedCategory() const { return category_; }

    void setFilterText(const QString& text);
    QString filterText() const;

    int selectedRowId() const;
    bool selectRowById(int rowId);
    QList<int> visibleRowIds() const;

    // Programmatic actions matching toolbar / context menu
    bool addConstraintFromDialog();
    bool editSelectedInDialog();
    bool editRow(int rowId, const TimingConstraint& constraint, QString* error = nullptr);
    int duplicateSelected();
    bool deleteSelected();
    bool toggleSelectedEnabled();
    bool moveSelectedUp();
    bool moveSelectedDown();
    bool copySelectedSdc();
    QList<SdcDiagnostic> validateAll();

    // Inline adder row controls & commit helper
    void setAdderConstraintKind(int comboIndex);  // 0 = Auto (SDC), 1..10 = allConstraintKinds()[i-1]
    void setAdderTargetText(const QString& text);
    void setAdderParamsText(const QString& text);
    void setAdderSdcText(const QString& text);
    bool commitAdderRow(QString* error = nullptr);
    QString adderError() const { return adderError_; }

    // Command-ready helpers
    QJsonObject stateJson() const;
    bool loadFile(const QString& path, QString* error = nullptr);
    bool saveFile(const QString& path, QString* error = nullptr) const;

    // Widget accessors for inspection & UI tests
    QTreeWidget* categoryTree() const { return tree_; }
    QTableWidget* tableWidget() const { return table_; }
    QLineEdit* filterEdit() const { return filterEdit_; }
    QSplitter* splitter() const { return splitter_; }
    QLabel* statusSummaryLabel() const { return statusSummary_; }
    QLabel* diagnosticLabel() const { return diagMessage_; }
    QPlainTextEdit* sdcPreviewEdit() const { return sdcPreview_; }
    QComboBox* adderKindCombo() const { return adderKind_; }
    QLineEdit* adderTargetEdit() const { return adderTarget_; }
    QLineEdit* adderParamsEdit() const { return adderParams_; }
    QLineEdit* adderSdcEdit() const { return adderSdc_; }
    QString inlineEditError(int rowId) const;
    QMenu* buildContextMenu(int rowId, QWidget* parent = nullptr);

    QSize sizeHint() const override { return {1120, 620}; }
    QSize minimumSizeHint() const override { return {720, 420}; }

public slots:
    void refresh();
    void applyTheme();

signals:
    void constraintActivated(int rowId);
    void storeChanged();

private:
    void buildUi();
    void connectSignals();
    void refreshTreeCounts();
    void refreshTable();
    void populateAdderRow(int tableRow);
    void updateAdderPlaceholders();
    void refreshStatusStrip();
    void refreshToolbarState();
    void handleItemChanged(int tableRow, int column);
    void showContextMenu(const QPoint& pos);
    void importWithDialog();
    void exportWithDialog();
    bool rowMatchesFilter(const ConstraintRow& row) const;
    int rowIdAtTableRow(int tableRow) const;
    int tableRowForId(int rowId) const;
    bool isAdderTableRow(int tableRow) const;
    void setInlineError(int rowId, int column, const QString& message);
    void clearInlineError(int rowId);

    ConstraintStore* store_ = nullptr;
    bool ownsStore_ = false;
    bool editable_ = true;
    bool filling_ = false;
    ConstraintCategory category_ = ConstraintCategory::All;
    QString filterText_;
    int pendingRowId_ = 0;

    // Last inline edit failure per row (kept without overwriting valid store data)
    QHash<int, QPair<int, QString>> inlineErrors_;
    QString adderError_;
    QString lastActionMessage_;
    SdcSeverity lastActionSeverity_ = SdcSeverity::Info;

    // Widgets
    QLineEdit* filterEdit_ = nullptr;
    QPushButton* addBtn_ = nullptr;
    QPushButton* editBtn_ = nullptr;
    QPushButton* dupBtn_ = nullptr;
    QPushButton* delBtn_ = nullptr;
    QPushButton* importBtn_ = nullptr;
    QPushButton* exportBtn_ = nullptr;
    QPushButton* validateBtn_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* statusSummary_ = nullptr;
    QLabel* diagMessage_ = nullptr;
    QPlainTextEdit* sdcPreview_ = nullptr;

    // Adder row cell widgets (owned by QTableWidget when inserted)
    QComboBox* adderKind_ = nullptr;
    QLineEdit* adderTarget_ = nullptr;
    QLineEdit* adderParams_ = nullptr;
    QLineEdit* adderSdc_ = nullptr;
    QString adderTargetDraft_;
    QString adderParamsDraft_;
    QString adderSdcDraft_;
    int adderKindDraftIndex_ = 0;
};

}  // namespace app
