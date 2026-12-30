#pragma once
// Unified View Settings table across every canvas (layout, schematic, timing, waveform, graph):
// per-object-kind Visible / Selectable / Colour / Brightness / Hierarchy Levels, text filter, sorting,
// bulk actions, and versioned JSON presets stored beside the workspace (<workspace>/view_settings/<name>.json).
#include "app/session.h"

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <map>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace app {

// Supported canvases in canonical order: layout, schematic, timing, waveform, graph.
QStringList viewSettingCanvases();
bool isValidViewSettingCanvas(const QString& canvas);

// Scales RGB channels by brightness in [0, 100] (preserving alpha) for display swatches.
QColor applyViewSettingBrightness(const QColor& base, int brightness);

struct ViewSettingRow {
    QString canvas;
    QString kind;
    QString id;
    QString label;
    bool visible = true;
    bool selectable = true;
    QColor color;
    int brightness = 100;    // [0, 100]
    int hierarchyLevel = 0;  // >= 0

    // Fail-closed validation: returns false with a plain-English explanation on any bad field.
    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, ViewSettingRow* out, QString* error = nullptr,
                         const QString& expectedCanvas = {});

    bool operator==(const ViewSettingRow& o) const;
    bool operator!=(const ViewSettingRow& o) const { return !(*this == o); }
};

// Adapter implemented by each canvas owner (ViewEditor, LayoutViewer, WaveformViewer, RunDock).
class ViewSettingsTarget {
public:
    virtual ~ViewSettingsTarget() = default;
    virtual QString canvasId() const = 0;
    virtual std::vector<ViewSettingRow> readRows() const = 0;
    // Returns false and writes a plain-English reason into *error when the row cannot be applied.
    virtual bool applyRow(const ViewSettingRow& row, QString* error = nullptr) = 0;
    // Default validates the batch and delegates to applyRow(); override to batch redraws into one update.
    virtual bool applyAll(const std::vector<ViewSettingRow>& rows, QString* error = nullptr);
};

// Versioned JSON preset persistence beside the workspace: <workspaceDir>/view_settings/<name>.json.
class ViewSettingsStore {
public:
    static constexpr int kSchemaVersion = 1;
    using RowMap = std::map<QString, std::vector<ViewSettingRow>>;

    explicit ViewSettingsStore(const QString& workspaceDir);
    static ViewSettingsStore fromWorkspaceFile(const QString& workspaceFile);

    QString workspaceDir() const { return workspaceDir_; }
    QString presetsDir() const;
    // Returns the resolved path for a valid preset name, or "" and *error on invalid names/traversal.
    QString presetPath(const QString& name, QString* error = nullptr) const;

    static bool isValidPresetName(const QString& name, QString* error = nullptr);
    static bool validateCanvasRows(const QString& canvas, const std::vector<ViewSettingRow>& rows,
                                   QString* error = nullptr);
    static bool validatePreset(const QJsonObject& doc, const QString& expectedName,
                               RowMap* out, QString* error = nullptr);

    // Atomic write via QSaveFile. Refuses invalid names, unknown canvases, duplicate (kind, id), or bad rows.
    bool savePreset(const QString& name, const RowMap& canvases, QString* error = nullptr) const;
    // Strict load and validate. Leaves *out untouched on any error.
    bool loadPreset(const QString& name, RowMap* out, QString* error = nullptr) const;
    // Sorted preset names (without .json) in presetsDir(); empty list when directory does not exist yet.
    QStringList listPresets(QString* error = nullptr) const;
    // Removes <presetsDir>/<name>.json; refuses invalid names or missing presets.
    bool deletePreset(const QString& name, QString* error = nullptr) const;

private:
    QString workspaceDir_;
};

class ViewSettingsPanel : public QWidget {
    Q_OBJECT
public:
    enum Column {
        ColItem = 0,
        ColKind,
        ColVisible,
        ColSelectable,
        ColColor,
        ColBrightness,
        ColLevels,
        ColCount
    };

    explicit ViewSettingsPanel(ViewSettingsStore* store = nullptr, QWidget* parent = nullptr);

    void setStore(ViewSettingsStore* store);
    ViewSettingsStore* store() const { return store_; }
    // Optional session used by buttons so edits route through view_settings_* commands when wired.
    void setSession(Session* session) { session_ = session; }

    void registerTarget(ViewSettingsTarget* target);
    void unregisterTarget(const QString& canvasId);
    ViewSettingsTarget* target(const QString& canvasId) const;
    QStringList registeredCanvases() const;

    bool setCanvas(const QString& canvasId, QString* error = nullptr);
    QString activeCanvas() const;
    void setFilter(const QString& text);
    QString filter() const;

    void reload();
    void refreshPresets();

    std::vector<ViewSettingRow> rows(const QString& canvasId = {}) const;
    int visibleRowCount() const;
    QStringList visibleRowIds() const;

    bool applyRow(const ViewSettingRow& row, QString* error = nullptr);
    bool applyAll(const QString& canvasId, const std::vector<ViewSettingRow>& rows, QString* error = nullptr);

    bool setRowVisible(const QString& id, bool visible, const QString& kind = {},
                       const QString& canvasId = {}, QString* error = nullptr);
    bool setRowSelectable(const QString& id, bool selectable, const QString& kind = {},
                          const QString& canvasId = {}, QString* error = nullptr);
    bool setRowColor(const QString& id, const QColor& color, const QString& kind = {},
                     const QString& canvasId = {}, QString* error = nullptr);
    bool setRowBrightness(const QString& id, int brightness, const QString& kind = {},
                          const QString& canvasId = {}, QString* error = nullptr);
    bool setRowHierarchyLevel(const QString& id, int level, const QString& kind = {},
                              const QString& canvasId = {}, QString* error = nullptr);

    // Bulk updates; when filteredOnly is true, modifies only rows matching the current text filter.
    bool setVisibleAll(bool visible, bool filteredOnly = true, const QString& canvasId = {}, QString* error = nullptr);
    bool setSelectableAll(bool selectable, bool filteredOnly = true, const QString& canvasId = {}, QString* error = nullptr);

    // Saves the specified canvas (or all registered canvases when canvasOnly is empty).
    bool savePreset(const QString& name, const QString& canvasOnly = {}, QString* error = nullptr);
    // Loads and applies preset canvases to registered targets. Refuses missing requested canvas or bad presets.
    bool loadPreset(const QString& name, const QString& canvasOnly = {},
                    QStringList* applied = nullptr, QStringList* skipped = nullptr, QString* error = nullptr);
    bool deletePreset(const QString& name, QString* error = nullptr);

    QComboBox* canvasSelector() const { return canvasCombo_; }
    QLineEdit* filterEdit() const { return filterEdit_; }
    QTableWidget* table() const { return table_; }
    QComboBox* presetCombo() const { return presetCombo_; }
    QLabel* statusLabel() const { return status_; }

signals:
    void canvasChanged(const QString& canvasId);
    void rowApplied(const app::ViewSettingRow& row);
    void presetChanged(const QString& action, const QString& name);
    void errorOccurred(const QString& message);

private:
    QString resolveCanvas(const QString& canvasId, QString* error) const;
    int findRowIndex(const std::vector<ViewSettingRow>& list, const QString& id,
                     const QString& kind, QString* error) const;
    bool mutateSingleRow(const QString& id, const QString& kind, const QString& canvasId,
                         const std::function<bool(ViewSettingRow*, QString*)>& edit, QString* error);
    bool setBulkFlag(bool visibleFlag, bool value, bool filteredOnly, const QString& canvasId, QString* error);
    bool matchesFilter(const ViewSettingRow& row) const;
    void applyFilter();
    void updateSwatch(int tableRow, const ViewSettingRow& row) const;
    void setStatus(const QString& text, bool isError = false);
    void runButtonCommand(const QString& command, const QJsonObject& args, const std::function<bool(QString*)>& fallback);
    void handleItemChanged(int tableRow, int column);
    void handleCellDoubleClicked(int tableRow, int column);
    void handleNumericEdit(int tableRow, int column, int value);
    bool rowKeyAt(int tableRow, QString* kind, QString* id) const;

    ViewSettingsStore* store_ = nullptr;
    Session* session_ = nullptr;
    std::map<QString, ViewSettingsTarget*> targets_;
    std::vector<ViewSettingRow> currentRows_;
    QString activeCanvas_;
    bool updating_ = false;

    QComboBox* canvasCombo_ = nullptr;
    QLineEdit* filterEdit_ = nullptr;
    QTableWidget* table_ = nullptr;
    QPushButton* showAllBtn_ = nullptr;
    QPushButton* hideAllBtn_ = nullptr;
    QPushButton* allSelBtn_ = nullptr;
    QPushButton* noneSelBtn_ = nullptr;
    QComboBox* presetCombo_ = nullptr;
    QPushButton* savePresetBtn_ = nullptr;
    QPushButton* loadPresetBtn_ = nullptr;
    QPushButton* deletePresetBtn_ = nullptr;
    QLabel* status_ = nullptr;
};

// Registers:
//   view_settings_get (readOnly), view_settings_set,
//   view_settings_preset_save, view_settings_preset_load,
//   view_settings_preset_list (readOnly), view_settings_preset_delete.
void addViewSettingsCommands(Session& s, ViewSettingsStore* store, ViewSettingsPanel* panel = nullptr);

}  // namespace app

Q_DECLARE_METATYPE(app::ViewSettingRow)
