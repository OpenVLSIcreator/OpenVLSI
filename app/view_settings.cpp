#include "app/view_settings.h"

#include "app/theme.h"

#include <QAbstractItemModel>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

namespace app {

namespace {

constexpr const char* kPresetsDirName = "view_settings";
constexpr int kMaxHierarchyLevel = 999;

const QStringList& canvasList() {
    static const QStringList kCanvases{"layout", "schematic", "timing", "waveform", "graph"};
    return kCanvases;
}

QJsonArray canvasJsonArray() {
    QJsonArray arr;
    for (const QString& c : canvasList()) arr.append(c);
    return arr;
}

bool setErr(QString* out, const QString& msg) {
    if (out) *out = msg;
    return false;
}

[[noreturn]] void refuse(const QString& msg) {
    throw std::runtime_error(msg.toStdString());
}

bool strictInt(const QJsonValue& v, int* out, QString* error, const QString& field) {
    if (!v.isDouble()) return setErr(error, field + " must be an integer");
    const double d = v.toDouble();
    if (!std::isfinite(d) || std::floor(d) != d) return setErr(error, field + " must be an integer");
    if (d < std::numeric_limits<int>::min() || d > std::numeric_limits<int>::max())
        return setErr(error, field + " is out of integer range");
    *out = static_cast<int>(d);
    return true;
}

bool parseColorString(const QString& text, QColor* out, QString* error, const QString& field) {
    const QString trimmed = text.trimmed();
    const QColor c = QColor::fromString(trimmed);
    if (trimmed.isEmpty() || !c.isValid())
        return setErr(error, field + " '" + text + "' is not a valid color (expected #rrggbb, #aarrggbb, or a color name)");
    *out = c;
    return true;
}

QString formatColor(const QColor& c) {
    return c.alpha() < 255 ? c.name(QColor::HexArgb) : c.name(QColor::HexRgb);
}

QString makeRowKey(const QString& kind, const QString& id) {
    return kind + QChar('\x1f') + id;
}

QString rowDisplayMatchText(const ViewSettingRow& r) {
    return r.label + " " + r.kind + " " + r.id + " " + formatColor(r.color);
}

QIcon colorSwatchIcon(const QColor& color, int brightness) {
    QPixmap pm(14, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.fillRect(pm.rect().adjusted(1, 1, -1, -1), applyViewSettingBrightness(color, brightness));
    p.setPen(Theme::current().line);
    p.drawRect(pm.rect().adjusted(0, 0, -1, -1));
    return QIcon(pm);
}

// Sorts numeric columns by integer EditRole and checkable columns by check state.
class SortableSettingItem : public QTableWidgetItem {
public:
    enum class Mode { Text, Int, Bool };
    explicit SortableSettingItem(Mode mode, const QString& text = {})
        : QTableWidgetItem(text), mode_(mode) {}

    bool operator<(const QTableWidgetItem& other) const override {
        if (mode_ == Mode::Int) return data(Qt::EditRole).toInt() < other.data(Qt::EditRole).toInt();
        if (mode_ == Mode::Bool) {
            const int a = checkState() == Qt::Checked ? 1 : 0;
            const int b = other.checkState() == Qt::Checked ? 1 : 0;
            return a < b;
        }
        return text().compare(other.text(), Qt::CaseInsensitive) < 0;
    }

private:
    Mode mode_;
};

class IntSpinDelegate : public QStyledItemDelegate {
public:
    using CommitFn = std::function<void(int row, int col, int value)>;
    IntSpinDelegate(QObject* parent, CommitFn commit)
        : QStyledItemDelegate(parent), commit_(std::move(commit)) {}

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& index) const override {
        auto* spin = new QSpinBox(parent);
        if (index.column() == ViewSettingsPanel::ColBrightness) {
            spin->setRange(0, 100);
            spin->setSuffix("%");
        } else {
            spin->setRange(0, kMaxHierarchyLevel);
        }
        return spin;
    }

    void setEditorData(QWidget* editor, const QModelIndex& index) const override {
        auto* spin = qobject_cast<QSpinBox*>(editor);
        if (spin) spin->setValue(index.data(Qt::EditRole).toInt());
    }

    void setModelData(QWidget* editor, QAbstractItemModel*, const QModelIndex& index) const override {
        auto* spin = qobject_cast<QSpinBox*>(editor);
        if (!spin) return;
        spin->interpretText();
        commit_(index.row(), index.column(), spin->value());
    }

private:
    CommitFn commit_;
};

bool applyPatchToRow(const QJsonObject& patch, ViewSettingRow* row, QString* error,
                     const QString& expectedCanvas, bool requireChange) {
    static const QSet<QString> kAllowed{"canvas", "kind", "id", "label", "visible",
                                        "selectable", "color", "brightness", "hierarchy_level"};
    for (auto it = patch.constBegin(); it != patch.constEnd(); ++it) {
        if (!kAllowed.contains(it.key()))
            return setErr(error, "unknown field '" + it.key() + "' in view setting row");
    }
    if (patch.contains("canvas")) {
        const QJsonValue v = patch.value("canvas");
        if (!v.isString() || v.toString() != expectedCanvas)
            return setErr(error, "row canvas '" + v.toString() + "' does not match canvas '" + expectedCanvas + "'");
    }
    int changed = 0;
    if (patch.contains("label")) {
        const QJsonValue v = patch.value("label");
        if (!v.isString() || v.toString().trimmed().isEmpty())
            return setErr(error, "row label must be a non-empty string");
        row->label = v.toString();
        ++changed;
    }
    if (patch.contains("visible")) {
        const QJsonValue v = patch.value("visible");
        if (!v.isBool()) return setErr(error, "visible must be a boolean");
        row->visible = v.toBool();
        ++changed;
    }
    if (patch.contains("selectable")) {
        const QJsonValue v = patch.value("selectable");
        if (!v.isBool()) return setErr(error, "selectable must be a boolean");
        row->selectable = v.toBool();
        ++changed;
    }
    if (patch.contains("color")) {
        const QJsonValue v = patch.value("color");
        if (!v.isString()) return setErr(error, "color must be a string");
        if (!parseColorString(v.toString(), &row->color, error, "color")) return false;
        ++changed;
    }
    if (patch.contains("brightness")) {
        int b = 0;
        if (!strictInt(patch.value("brightness"), &b, error, "brightness")) return false;
        if (b < 0 || b > 100)
            return setErr(error, QString("brightness must be between 0 and 100, got %1").arg(b));
        row->brightness = b;
        ++changed;
    }
    if (patch.contains("hierarchy_level")) {
        int lvl = 0;
        if (!strictInt(patch.value("hierarchy_level"), &lvl, error, "hierarchy_level")) return false;
        if (lvl < 0)
            return setErr(error, QString("hierarchy_level must be >= 0, got %1").arg(lvl));
        row->hierarchyLevel = lvl;
        ++changed;
    }
    if (requireChange && changed == 0)
        return setErr(error, "specify at least one setting to update (visible, selectable, color, brightness, hierarchy_level, or label)");
    return row->validate(error);
}

QJsonArray rowsToJson(const std::vector<ViewSettingRow>& rows) {
    QJsonArray arr;
    for (const ViewSettingRow& r : rows) arr.append(r.toJson());
    return arr;
}

bool rowMatchesSubstring(const ViewSettingRow& r, const QString& filter) {
    const QString needle = filter.trimmed();
    if (needle.isEmpty()) return true;
    return rowDisplayMatchText(r).contains(needle, Qt::CaseInsensitive);
}

int findRowInList(const std::vector<ViewSettingRow>& list, const QString& id, const QString& kind, QString* error) {
    int match = -1;
    for (int i = 0; i < (int)list.size(); ++i) {
        if (list[i].id != id) continue;
        if (!kind.isEmpty() && list[i].kind != kind) continue;
        if (match >= 0) {
            setErr(error, "row id '" + id + "' is ambiguous; specify 'kind' as well");
            return -1;
        }
        match = i;
    }
    if (match < 0) {
        const QString what = kind.isEmpty() ? id : (kind + ":" + id);
        setErr(error, "no view setting row '" + what + "' exists on this canvas");
    }
    return match;
}

bool checkCanonicalDirMatch(const QString& filePath, const QString& expectedDirPath, QString* error) {
    const QString canonicalDir = QFileInfo(expectedDirPath).canonicalFilePath();
    if (canonicalDir.isEmpty()) return true;
    const QFileInfo fi(filePath);
    if (fi.isSymLink()) {
        return setErr(error, "preset path must not be a symbolic link");
    }
    const QString canonicalParent = QFileInfo(fi.absolutePath()).canonicalFilePath();
    if (!canonicalParent.isEmpty() && canonicalParent != canonicalDir) {
        return setErr(error, "preset path resolves outside the workspace view_settings folder");
    }
    if (fi.exists()) {
        const QString canonicalFile = fi.canonicalFilePath();
        if (!canonicalFile.isEmpty() && !canonicalFile.startsWith(canonicalDir + "/")) {
            return setErr(error, "preset path resolves outside the workspace view_settings folder");
        }
    }
    return true;
}

}  // namespace

QStringList viewSettingCanvases() {
    return canvasList();
}

bool isValidViewSettingCanvas(const QString& canvas) {
    return canvasList().contains(canvas);
}

QColor applyViewSettingBrightness(const QColor& base, int brightness) {
    if (!base.isValid()) return base;
    const double scale = std::clamp(brightness, 0, 100) / 100.0;
    return QColor(qRound(base.red() * scale),
                  qRound(base.green() * scale),
                  qRound(base.blue() * scale),
                  base.alpha());
}

bool ViewSettingRow::validate(QString* error) const {
    if (!isValidViewSettingCanvas(canvas)) {
        return setErr(error, "unknown canvas '" + canvas + "'; expected one of: " + canvasList().join(", "));
    }
    if (kind.trimmed().isEmpty()) return setErr(error, "row kind must be a non-empty string");
    if (id.trimmed().isEmpty()) return setErr(error, "row id must be a non-empty string");
    if (label.trimmed().isEmpty()) return setErr(error, "row label must be a non-empty string");
    if (!color.isValid()) return setErr(error, "row color must be a valid color");
    if (brightness < 0 || brightness > 100) {
        return setErr(error, QString("brightness must be an integer between 0 and 100, got %1").arg(brightness));
    }
    if (hierarchyLevel < 0) {
        return setErr(error, QString("hierarchy_level must be >= 0, got %1").arg(hierarchyLevel));
    }
    return true;
}

QJsonObject ViewSettingRow::toJson() const {
    return QJsonObject{
        {"canvas", canvas},
        {"kind", kind},
        {"id", id},
        {"label", label},
        {"visible", visible},
        {"selectable", selectable},
        {"color", formatColor(color)},
        {"brightness", brightness},
        {"hierarchy_level", hierarchyLevel},
    };
}

bool ViewSettingRow::fromJson(const QJsonObject& obj, ViewSettingRow* out, QString* error,
                              const QString& expectedCanvas) {
    static const QSet<QString> kKeys{"canvas", "kind", "id", "label", "visible",
                                     "selectable", "color", "brightness", "hierarchy_level"};
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!kKeys.contains(it.key()))
            return setErr(error, "unknown key '" + it.key() + "' in view setting row");
    }
    for (const char* req : {"canvas", "kind", "id", "label", "visible", "selectable", "color", "brightness", "hierarchy_level"}) {
        if (!obj.contains(req))
            return setErr(error, QString("missing required field '%1' in view setting row").arg(req));
    }
    ViewSettingRow row;
    if (!obj.value("canvas").isString()) return setErr(error, "canvas must be a string");
    row.canvas = obj.value("canvas").toString();
    if (!expectedCanvas.isEmpty() && row.canvas != expectedCanvas) {
        return setErr(error, "row canvas '" + row.canvas + "' does not match expected canvas '" + expectedCanvas + "'");
    }
    if (!obj.value("kind").isString()) return setErr(error, "kind must be a string");
    row.kind = obj.value("kind").toString();
    if (!obj.value("id").isString()) return setErr(error, "id must be a string");
    row.id = obj.value("id").toString();
    if (!obj.value("label").isString()) return setErr(error, "label must be a string");
    row.label = obj.value("label").toString();
    if (!obj.value("visible").isBool()) return setErr(error, "visible must be a boolean");
    row.visible = obj.value("visible").toBool();
    if (!obj.value("selectable").isBool()) return setErr(error, "selectable must be a boolean");
    row.selectable = obj.value("selectable").toBool();
    if (!obj.value("color").isString()) return setErr(error, "color must be a string");
    if (!parseColorString(obj.value("color").toString(), &row.color, error, "color")) return false;
    if (!strictInt(obj.value("brightness"), &row.brightness, error, "brightness")) return false;
    if (!strictInt(obj.value("hierarchy_level"), &row.hierarchyLevel, error, "hierarchy_level")) return false;
    if (!row.validate(error)) return false;
    if (out) *out = std::move(row);
    return true;
}

bool ViewSettingRow::operator==(const ViewSettingRow& o) const {
    return canvas == o.canvas && kind == o.kind && id == o.id && label == o.label &&
           visible == o.visible && selectable == o.selectable &&
           formatColor(color) == formatColor(o.color) &&
           brightness == o.brightness && hierarchyLevel == o.hierarchyLevel;
}

bool ViewSettingsTarget::applyAll(const std::vector<ViewSettingRow>& rows, QString* error) {
    if (!ViewSettingsStore::validateCanvasRows(canvasId(), rows, error)) return false;
    for (const ViewSettingRow& row : rows) {
        if (!applyRow(row, error)) return false;
    }
    return true;
}

ViewSettingsStore::ViewSettingsStore(const QString& workspaceDir)
    : workspaceDir_(QDir::cleanPath(workspaceDir)) {}

ViewSettingsStore ViewSettingsStore::fromWorkspaceFile(const QString& workspaceFile) {
    return ViewSettingsStore(QFileInfo(workspaceFile).absolutePath());
}

QString ViewSettingsStore::presetsDir() const {
    return QDir(workspaceDir_).filePath(kPresetsDirName);
}

bool ViewSettingsStore::isValidPresetName(const QString& name, QString* error) {
    static const QRegularExpression kPattern("^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$");
    if (name.isEmpty() || name.contains("..") || name.contains('/') || name.contains('\\') ||
        !kPattern.match(name).hasMatch()) {
        return setErr(error, "preset name '" + name +
                                 "' is invalid; use 1 to 64 letters, digits, '.', '_' or '-', starting with a letter or digit, with no '..' or path separators");
    }
    return true;
}

QString ViewSettingsStore::presetPath(const QString& name, QString* error) const {
    if (workspaceDir_.trimmed().isEmpty()) {
        setErr(error, "workspace directory is not set");
        return {};
    }
    if (!isValidPresetName(name, error)) return {};
    const QDir dir(presetsDir());
    const QString full = QDir::cleanPath(dir.filePath(name + ".json"));
    const QString prefix = QDir::cleanPath(dir.absolutePath()) + "/";
    if (!QFileInfo(full).absoluteFilePath().startsWith(prefix)) {
        setErr(error, "preset name '" + name + "' escapes the view_settings folder");
        return {};
    }
    return full;
}

bool ViewSettingsStore::validateCanvasRows(const QString& canvas, const std::vector<ViewSettingRow>& rows,
                                           QString* error) {
    if (!isValidViewSettingCanvas(canvas)) {
        return setErr(error, "unknown canvas '" + canvas + "'; expected one of: " + canvasList().join(", "));
    }
    QSet<QString> seen;
    for (size_t i = 0; i < rows.size(); ++i) {
        QString rowErr;
        if (!rows[i].validate(&rowErr)) {
            return setErr(error, QString("canvas '%1' row %2: %3").arg(canvas).arg(i).arg(rowErr));
        }
        if (rows[i].canvas != canvas) {
            return setErr(error, QString("canvas '%1' row %2 has mismatched canvas '%3'")
                                     .arg(canvas).arg(i).arg(rows[i].canvas));
        }
        const QString key = makeRowKey(rows[i].kind, rows[i].id);
        if (seen.contains(key)) {
            return setErr(error, QString("canvas '%1' has duplicate row '%2:%3'")
                                     .arg(canvas, rows[i].kind, rows[i].id));
        }
        seen.insert(key);
    }
    return true;
}

bool ViewSettingsStore::validatePreset(const QJsonObject& doc, const QString& expectedName,
                                       RowMap* out, QString* error) {
    static const QSet<QString> kTopKeys{"schema_version", "name", "canvases"};
    for (auto it = doc.constBegin(); it != doc.constEnd(); ++it) {
        if (!kTopKeys.contains(it.key()))
            return setErr(error, "unknown top-level key '" + it.key() + "' in view settings preset");
    }
    for (const char* req : {"schema_version", "name", "canvases"}) {
        if (!doc.contains(req))
            return setErr(error, QString("missing required top-level field '%1' in view settings preset").arg(req));
    }
    int version = 0;
    if (!strictInt(doc.value("schema_version"), &version, error, "schema_version")) return false;
    if (version != kSchemaVersion) {
        return setErr(error, QString("unsupported view settings schema_version %1; expected %2")
                                 .arg(version).arg(kSchemaVersion));
    }
    const QJsonValue nameVal = doc.value("name");
    if (!nameVal.isString()) return setErr(error, "preset name must be a string");
    const QString name = nameVal.toString();
    if (!isValidPresetName(name, error)) return false;
    if (!expectedName.isEmpty() && name != expectedName) {
        return setErr(error, "preset file name '" + expectedName + "' does not match stored preset name '" + name + "'");
    }
    const QJsonValue canvasesVal = doc.value("canvases");
    if (!canvasesVal.isObject()) return setErr(error, "canvases must be a JSON object");
    const QJsonObject canvasesObj = canvasesVal.toObject();
    if (canvasesObj.isEmpty()) return setErr(error, "preset must include at least one canvas");

    RowMap parsed;
    for (auto it = canvasesObj.constBegin(); it != canvasesObj.constEnd(); ++it) {
        const QString canvas = it.key();
        if (!isValidViewSettingCanvas(canvas)) {
            return setErr(error, "unknown canvas '" + canvas + "' in preset; expected one of: " + canvasList().join(", "));
        }
        if (!it.value().isArray()) {
            return setErr(error, "preset canvas '" + canvas + "' must be a JSON array of rows");
        }
        const QJsonArray arr = it.value().toArray();
        std::vector<ViewSettingRow> rows;
        rows.reserve(static_cast<size_t>(arr.size()));
        for (int i = 0; i < arr.size(); ++i) {
            if (!arr[i].isObject()) {
                return setErr(error, QString("preset canvas '%1' row %2 must be a JSON object").arg(canvas).arg(i));
            }
            ViewSettingRow row;
            QString rowErr;
            if (!ViewSettingRow::fromJson(arr[i].toObject(), &row, &rowErr, canvas)) {
                return setErr(error, QString("preset canvas '%1' row %2: %3").arg(canvas).arg(i).arg(rowErr));
            }
            rows.push_back(std::move(row));
        }
        if (!validateCanvasRows(canvas, rows, error)) return false;
        parsed.emplace(canvas, std::move(rows));
    }
    if (out) *out = std::move(parsed);
    return true;
}

bool ViewSettingsStore::savePreset(const QString& name, const RowMap& canvases, QString* error) const {
    const QString path = presetPath(name, error);
    if (path.isEmpty()) return false;
    if (canvases.empty()) return setErr(error, "preset must include at least one canvas");

    QJsonObject canvasesObj;
    for (const auto& [canvas, rows] : canvases) {
        if (!validateCanvasRows(canvas, rows, error)) return false;
        canvasesObj.insert(canvas, rowsToJson(rows));
    }
    const QJsonObject doc{
        {"schema_version", kSchemaVersion},
        {"name", name},
        {"canvases", canvasesObj},
    };
    if (!QDir().mkpath(presetsDir())) {
        return setErr(error, "could not create preset folder '" + presetsDir() + "'");
    }
    if (!checkCanonicalDirMatch(path, presetsDir(), error)) return false;

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return setErr(error, "could not open preset '" + path + "' for writing: " + file.errorString());
    }
    QByteArray payload = QJsonDocument(doc).toJson(QJsonDocument::Indented);
    if (!payload.endsWith('\n')) payload.append('\n');
    if (file.write(payload) != payload.size()) {
        file.cancelWriting();
        return setErr(error, "could not write preset '" + path + "': " + file.errorString());
    }
    if (!file.commit()) {
        return setErr(error, "could not commit preset '" + path + "': " + file.errorString());
    }
    return true;
}

bool ViewSettingsStore::loadPreset(const QString& name, RowMap* out, QString* error) const {
    const QString path = presetPath(name, error);
    if (path.isEmpty()) return false;
    QFile file(path);
    if (!file.exists()) return setErr(error, "preset '" + name + "' does not exist");
    if (!checkCanonicalDirMatch(path, presetsDir(), error)) return false;
    if (!file.open(QIODevice::ReadOnly)) {
        return setErr(error, "could not read preset '" + path + "': " + file.errorString());
    }
    const QByteArray bytes = file.readAll();
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return setErr(error, "preset '" + name + "' is corrupt JSON: " +
                                 (parseErr.error != QJsonParseError::NoError ? parseErr.errorString()
                                                                             : QString("expected a JSON object")));
    }
    RowMap parsed;
    if (!validatePreset(doc.object(), name, &parsed, error)) return false;
    if (out) *out = std::move(parsed);
    return true;
}

QStringList ViewSettingsStore::listPresets(QString* error) const {
    const QDir dir(presetsDir());
    if (!dir.exists()) return {};
    if (!QFileInfo(dir.absolutePath()).isReadable()) {
        setErr(error, "preset folder '" + dir.absolutePath() + "' is not readable");
        return {};
    }
    QStringList out;
    const QFileInfoList entries = dir.entryInfoList(QStringList{"*.json"}, QDir::Files, QDir::Name);
    for (const QFileInfo& info : entries) {
        const QString stem = info.completeBaseName();
        if (isValidPresetName(stem)) out.append(stem);
    }
    std::sort(out.begin(), out.end(), [](const QString& a, const QString& b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    return out;
}

bool ViewSettingsStore::deletePreset(const QString& name, QString* error) const {
    const QString path = presetPath(name, error);
    if (path.isEmpty()) return false;
    if (!QFileInfo::exists(path)) return setErr(error, "preset '" + name + "' does not exist");
    if (!checkCanonicalDirMatch(path, presetsDir(), error)) return false;
    if (!QFile::remove(path)) return setErr(error, "could not delete preset '" + path + "'");
    return true;
}

ViewSettingsPanel::ViewSettingsPanel(ViewSettingsStore* store, QWidget* parent)
    : QWidget(parent), store_(store) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    // Top row: canvas selector + text filter
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(6);
    auto* canvasLabel = new QLabel("Canvas:", this);
    canvasCombo_ = new QComboBox(this);
    canvasCombo_->setAccessibleName("Canvas");
    canvasCombo_->setMinimumWidth(110);
    filterEdit_ = new QLineEdit(this);
    filterEdit_->setPlaceholderText("Filter items, kinds, ids, or colours");
    filterEdit_->setClearButtonEnabled(true);
    filterEdit_->setAccessibleName("Filter view settings");
    topBar->addWidget(canvasLabel);
    topBar->addWidget(canvasCombo_);
    topBar->addWidget(filterEdit_, 1);
    root->addLayout(topBar);

    // Sortable settings table
    table_ = new QTableWidget(0, ColCount, this);
    table_->setAccessibleName("View settings table");
    table_->setHorizontalHeaderLabels({"Item", "Kind", "Visible", "Selectable", "Colour", "Brightness", "Levels"});
    table_->verticalHeader()->setVisible(false);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setAlternatingRowColors(true);
    table_->setSortingEnabled(true);
    table_->horizontalHeader()->setSectionsClickable(true);
    table_->horizontalHeader()->setSortIndicatorShown(true);
    table_->horizontalHeader()->setSectionResizeMode(ColItem, QHeaderView::Stretch);
    for (int col = ColKind; col < ColCount; ++col) {
        table_->horizontalHeader()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    }
    auto* delegate = new IntSpinDelegate(table_, [this](int r, int c, int v) { handleNumericEdit(r, c, v); });
    table_->setItemDelegateForColumn(ColBrightness, delegate);
    table_->setItemDelegateForColumn(ColLevels, delegate);
    root->addWidget(table_, 1);

    // Bulk action row
    auto* bulkBar = new QHBoxLayout();
    bulkBar->setSpacing(4);
    showAllBtn_ = new QPushButton("Show All", this);
    hideAllBtn_ = new QPushButton("Hide All", this);
    allSelBtn_ = new QPushButton("All Selectable", this);
    noneSelBtn_ = new QPushButton("None Selectable", this);
    for (QPushButton* b : {showAllBtn_, hideAllBtn_, allSelBtn_, noneSelBtn_}) {
        b->setProperty("api", "view_settings_set");
        bulkBar->addWidget(b);
    }
    showAllBtn_->setToolTip("Make all matching rows visible");
    hideAllBtn_->setToolTip("Hide all matching rows");
    allSelBtn_->setToolTip("Make all matching rows selectable");
    noneSelBtn_->setToolTip("Make all matching rows non-selectable");
    bulkBar->addStretch(1);
    root->addLayout(bulkBar);

    // Preset bar
    auto* presetBar = new QHBoxLayout();
    presetBar->setSpacing(4);
    auto* presetLabel = new QLabel("Preset:", this);
    presetCombo_ = new QComboBox(this);
    presetCombo_->setEditable(true);
    presetCombo_->setInsertPolicy(QComboBox::NoInsert);
    presetCombo_->setAccessibleName("Preset name");
    if (presetCombo_->lineEdit()) presetCombo_->lineEdit()->setPlaceholderText("Preset name");
    savePresetBtn_ = new QPushButton("Save", this);
    loadPresetBtn_ = new QPushButton("Load", this);
    deletePresetBtn_ = new QPushButton("Delete", this);
    savePresetBtn_->setProperty("api", "view_settings_preset_save");
    loadPresetBtn_->setProperty("api", "view_settings_preset_load");
    deletePresetBtn_->setProperty("api", "view_settings_preset_delete");
    presetBar->addWidget(presetLabel);
    presetBar->addWidget(presetCombo_, 1);
    presetBar->addWidget(savePresetBtn_);
    presetBar->addWidget(loadPresetBtn_);
    presetBar->addWidget(deletePresetBtn_);
    root->addLayout(presetBar);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setAccessibleName("View settings status");
    root->addWidget(status_);

    connect(canvasCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (updating_ || idx < 0) return;
        const QString id = canvasCombo_->itemData(idx).toString();
        QString err;
        if (!setCanvas(id, &err)) setStatus(err, true);
    });
    connect(filterEdit_, &QLineEdit::textChanged, this, [this](const QString&) { applyFilter(); });
    connect(table_, &QTableWidget::cellChanged, this, [this](int r, int c) { handleItemChanged(r, c); });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int r, int c) { handleCellDoubleClicked(r, c); });

    connect(showAllBtn_, &QPushButton::clicked, this, [this]() {
        const QString canvas = activeCanvas_;
        runButtonCommand("view_settings_set",
                         QJsonObject{{"canvas", canvas}, {"all_visible", true}, {"filter", filter()}},
                         [this](QString* err) { return setVisibleAll(true, true, {}, err); });
    });
    connect(hideAllBtn_, &QPushButton::clicked, this, [this]() {
        const QString canvas = activeCanvas_;
        runButtonCommand("view_settings_set",
                         QJsonObject{{"canvas", canvas}, {"all_visible", false}, {"filter", filter()}},
                         [this](QString* err) { return setVisibleAll(false, true, {}, err); });
    });
    connect(allSelBtn_, &QPushButton::clicked, this, [this]() {
        const QString canvas = activeCanvas_;
        runButtonCommand("view_settings_set",
                         QJsonObject{{"canvas", canvas}, {"all_selectable", true}, {"filter", filter()}},
                         [this](QString* err) { return setSelectableAll(true, true, {}, err); });
    });
    connect(noneSelBtn_, &QPushButton::clicked, this, [this]() {
        const QString canvas = activeCanvas_;
        runButtonCommand("view_settings_set",
                         QJsonObject{{"canvas", canvas}, {"all_selectable", false}, {"filter", filter()}},
                         [this](QString* err) { return setSelectableAll(false, true, {}, err); });
    });
    connect(savePresetBtn_, &QPushButton::clicked, this, [this]() {
        const QString name = presetCombo_->currentText().trimmed();
        runButtonCommand("view_settings_preset_save",
                         QJsonObject{{"name", name}},
                         [this, name](QString* err) { return savePreset(name, {}, err); });
    });
    connect(loadPresetBtn_, &QPushButton::clicked, this, [this]() {
        const QString name = presetCombo_->currentText().trimmed();
        runButtonCommand("view_settings_preset_load",
                         QJsonObject{{"name", name}},
                         [this, name](QString* err) { return loadPreset(name, {}, nullptr, nullptr, err); });
    });
    connect(deletePresetBtn_, &QPushButton::clicked, this, [this]() {
        const QString name = presetCombo_->currentText().trimmed();
        runButtonCommand("view_settings_preset_delete",
                         QJsonObject{{"name", name}},
                         [this, name](QString* err) { return deletePreset(name, err); });
    });

    if (auto* themeNotifier = qobject_cast<ThemeNotifier*>(Theme::notifier())) {
        connect(themeNotifier, &ThemeNotifier::changed, this, [this]() {
            for (int r = 0; r < table_->rowCount(); ++r) {
                QString kind, id;
                if (!rowKeyAt(r, &kind, &id)) continue;
                for (const ViewSettingRow& row : currentRows_) {
                    if (row.kind == kind && row.id == id) {
                        updateSwatch(r, row);
                        break;
                    }
                }
            }
        });
    }

    refreshPresets();
}

void ViewSettingsPanel::setStore(ViewSettingsStore* store) {
    store_ = store;
    refreshPresets();
}

void ViewSettingsPanel::registerTarget(ViewSettingsTarget* target) {
    if (!target) throw std::invalid_argument("registerTarget: target must not be null");
    const QString id = target->canvasId();
    if (!isValidViewSettingCanvas(id)) {
        throw std::invalid_argument(("unknown canvas '" + id + "'; expected one of: " + canvasList().join(", ")).toStdString());
    }
    targets_[id] = target;

    const bool prevUpdating = updating_;
    updating_ = true;
    canvasCombo_->clear();
    for (const QString& c : canvasList()) {
        if (targets_.count(c)) {
            QString display = c;
            if (!display.isEmpty()) display[0] = display[0].toUpper();
            canvasCombo_->addItem(display, c);
        }
    }
    if (activeCanvas_.isEmpty() || !targets_.count(activeCanvas_)) activeCanvas_ = id;
    const int idx = canvasCombo_->findData(activeCanvas_);
    if (idx >= 0) canvasCombo_->setCurrentIndex(idx);
    updating_ = prevUpdating;

    if (activeCanvas_ == id) reload();
}

void ViewSettingsPanel::unregisterTarget(const QString& canvasId) {
    targets_.erase(canvasId);
    const bool prevUpdating = updating_;
    updating_ = true;
    canvasCombo_->clear();
    for (const QString& c : canvasList()) {
        if (targets_.count(c)) {
            QString display = c;
            if (!display.isEmpty()) display[0] = display[0].toUpper();
            canvasCombo_->addItem(display, c);
        }
    }
    if (activeCanvas_ == canvasId) {
        activeCanvas_ = targets_.empty() ? QString() : targets_.begin()->first;
    }
    const int idx = canvasCombo_->findData(activeCanvas_);
    if (idx >= 0) canvasCombo_->setCurrentIndex(idx);
    updating_ = prevUpdating;
    reload();
}

ViewSettingsTarget* ViewSettingsPanel::target(const QString& canvasId) const {
    const auto it = targets_.find(canvasId);
    return it == targets_.end() ? nullptr : it->second;
}

QStringList ViewSettingsPanel::registeredCanvases() const {
    QStringList out;
    for (const QString& c : canvasList()) {
        if (targets_.count(c)) out.append(c);
    }
    return out;
}

bool ViewSettingsPanel::setCanvas(const QString& canvasId, QString* error) {
    if (!isValidViewSettingCanvas(canvasId)) {
        const QString msg = "unknown canvas '" + canvasId + "'; expected one of: " + canvasList().join(", ");
        setStatus(msg, true);
        return setErr(error, msg);
    }
    if (!targets_.count(canvasId)) {
        const QString msg = "no target is registered for canvas '" + canvasId + "'";
        setStatus(msg, true);
        return setErr(error, msg);
    }
    const bool changed = (activeCanvas_ != canvasId);
    activeCanvas_ = canvasId;
    const bool prevUpdating = updating_;
    updating_ = true;
    const int idx = canvasCombo_->findData(canvasId);
    if (idx >= 0) canvasCombo_->setCurrentIndex(idx);
    updating_ = prevUpdating;
    reload();
    if (changed) emit canvasChanged(canvasId);
    return true;
}

QString ViewSettingsPanel::activeCanvas() const {
    return activeCanvas_;
}

void ViewSettingsPanel::setFilter(const QString& text) {
    filterEdit_->setText(text);
    applyFilter();
}

QString ViewSettingsPanel::filter() const {
    return filterEdit_->text();
}

void ViewSettingsPanel::reload() {
    updating_ = true;
    const bool wasSorting = table_->isSortingEnabled();
    const int sortCol = table_->horizontalHeader()->sortIndicatorSection();
    const Qt::SortOrder sortOrder = table_->horizontalHeader()->sortIndicatorOrder();
    table_->setSortingEnabled(false);
    table_->blockSignals(true);
    table_->setRowCount(0);
    currentRows_.clear();

    if (ViewSettingsTarget* t = target(activeCanvas_)) {
        currentRows_ = t->readRows();
        table_->setRowCount(static_cast<int>(currentRows_.size()));
        for (int i = 0; i < (int)currentRows_.size(); ++i) {
            const ViewSettingRow& r = currentRows_[i];

            auto* itemCell = new SortableSettingItem(SortableSettingItem::Mode::Text, r.label);
            itemCell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            itemCell->setToolTip(r.kind + ": " + r.id);
            itemCell->setData(Qt::UserRole, r.id);
            itemCell->setData(Qt::UserRole + 1, r.kind);
            itemCell->setData(Qt::UserRole + 2, r.canvas);
            table_->setItem(i, ColItem, itemCell);

            auto* kindCell = new SortableSettingItem(SortableSettingItem::Mode::Text, r.kind);
            kindCell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            table_->setItem(i, ColKind, kindCell);

            auto* visCell = new SortableSettingItem(SortableSettingItem::Mode::Bool);
            visCell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            visCell->setCheckState(r.visible ? Qt::Checked : Qt::Unchecked);
            visCell->setTextAlignment(Qt::AlignCenter);
            table_->setItem(i, ColVisible, visCell);

            auto* selCell = new SortableSettingItem(SortableSettingItem::Mode::Bool);
            selCell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            selCell->setCheckState(r.selectable ? Qt::Checked : Qt::Unchecked);
            selCell->setTextAlignment(Qt::AlignCenter);
            table_->setItem(i, ColSelectable, selCell);

            auto* colorCell = new SortableSettingItem(SortableSettingItem::Mode::Text, formatColor(r.color));
            colorCell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            colorCell->setToolTip("Double-click to change colour");
            table_->setItem(i, ColColor, colorCell);
            updateSwatch(i, r);

            auto* brightCell = new SortableSettingItem(SortableSettingItem::Mode::Int, QString("%1%").arg(r.brightness));
            brightCell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
            brightCell->setData(Qt::EditRole, r.brightness);
            brightCell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            table_->setItem(i, ColBrightness, brightCell);

            auto* lvlCell = new SortableSettingItem(SortableSettingItem::Mode::Int, QString::number(r.hierarchyLevel));
            lvlCell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
            lvlCell->setData(Qt::EditRole, r.hierarchyLevel);
            lvlCell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            table_->setItem(i, ColLevels, lvlCell);
        }
    }

    table_->blockSignals(false);
    table_->setSortingEnabled(wasSorting);
    if (wasSorting && sortCol >= 0 && sortCol < ColCount && table_->rowCount() > 0) {
        table_->sortItems(sortCol, sortOrder);
    }
    updating_ = false;
    applyFilter();
}

void ViewSettingsPanel::refreshPresets() {
    const QString prevText = presetCombo_->currentText();
    presetCombo_->blockSignals(true);
    presetCombo_->clear();
    if (store_) {
        QString err;
        const QStringList names = store_->listPresets(&err);
        presetCombo_->addItems(names);
        if (!err.isEmpty()) setStatus(err, true);
    }
    if (!prevText.isEmpty()) presetCombo_->setEditText(prevText);
    presetCombo_->blockSignals(false);
}

std::vector<ViewSettingRow> ViewSettingsPanel::rows(const QString& canvasId) const {
    const QString c = canvasId.isEmpty() ? activeCanvas_ : canvasId;
    if (ViewSettingsTarget* t = target(c)) return t->readRows();
    return {};
}

int ViewSettingsPanel::visibleRowCount() const {
    int count = 0;
    for (int r = 0; r < table_->rowCount(); ++r) {
        if (!table_->isRowHidden(r)) ++count;
    }
    return count;
}

QStringList ViewSettingsPanel::visibleRowIds() const {
    QStringList ids;
    for (int r = 0; r < table_->rowCount(); ++r) {
        if (table_->isRowHidden(r)) continue;
        if (const QTableWidgetItem* it = table_->item(r, ColItem)) {
            ids.append(it->data(Qt::UserRole).toString());
        }
    }
    return ids;
}

QString ViewSettingsPanel::resolveCanvas(const QString& canvasId, QString* error) const {
    const QString c = canvasId.isEmpty() ? activeCanvas_ : canvasId;
    if (!isValidViewSettingCanvas(c)) {
        setErr(error, "unknown canvas '" + c + "'; expected one of: " + canvasList().join(", "));
        return {};
    }
    if (!targets_.count(c)) {
        setErr(error, "no target is registered for canvas '" + c + "'");
        return {};
    }
    return c;
}

int ViewSettingsPanel::findRowIndex(const std::vector<ViewSettingRow>& list, const QString& id,
                                    const QString& kind, QString* error) const {
    return findRowInList(list, id, kind, error);
}

bool ViewSettingsPanel::applyRow(const ViewSettingRow& row, QString* error) {
    QString err;
    if (!row.validate(&err)) {
        setStatus(err, true);
        return setErr(error, err);
    }
    ViewSettingsTarget* t = target(row.canvas);
    if (!t) {
        err = "no target is registered for canvas '" + row.canvas + "'";
        setStatus(err, true);
        return setErr(error, err);
    }
    if (!t->applyRow(row, &err)) {
        if (err.isEmpty()) err = "failed to apply row '" + row.id + "' to canvas '" + row.canvas + "'";
        setStatus(err, true);
        if (row.canvas == activeCanvas_) reload();
        return setErr(error, err);
    }
    if (row.canvas == activeCanvas_) reload();
    emit rowApplied(row);
    setStatus("Updated '" + row.label + "' on " + row.canvas + ".");
    return true;
}

bool ViewSettingsPanel::applyAll(const QString& canvasId, const std::vector<ViewSettingRow>& rows, QString* error) {
    QString err;
    if (!ViewSettingsStore::validateCanvasRows(canvasId, rows, &err)) {
        setStatus(err, true);
        return setErr(error, err);
    }
    ViewSettingsTarget* t = target(canvasId);
    if (!t) {
        err = "no target is registered for canvas '" + canvasId + "'";
        setStatus(err, true);
        return setErr(error, err);
    }
    if (!t->applyAll(rows, &err)) {
        if (err.isEmpty()) err = "failed to apply rows to canvas '" + canvasId + "'";
        setStatus(err, true);
        if (canvasId == activeCanvas_) reload();
        return setErr(error, err);
    }
    if (canvasId == activeCanvas_) reload();
    setStatus(QString("Applied %1 rows to %2.").arg(rows.size()).arg(canvasId));
    return true;
}

bool ViewSettingsPanel::mutateSingleRow(const QString& id, const QString& kind, const QString& canvasId,
                                        const std::function<bool(ViewSettingRow*, QString*)>& edit, QString* error) {
    QString err;
    const QString c = resolveCanvas(canvasId, &err);
    if (c.isEmpty()) {
        setStatus(err, true);
        return setErr(error, err);
    }
    ViewSettingsTarget* t = target(c);
    std::vector<ViewSettingRow> list = t->readRows();
    const int idx = findRowIndex(list, id, kind, &err);
    if (idx < 0) {
        setStatus(err, true);
        return setErr(error, err);
    }
    ViewSettingRow updated = list[static_cast<size_t>(idx)];
    if (!edit(&updated, &err)) {
        setStatus(err, true);
        return setErr(error, err);
    }
    return applyRow(updated, error);
}

bool ViewSettingsPanel::setRowVisible(const QString& id, bool visible, const QString& kind,
                                      const QString& canvasId, QString* error) {
    return mutateSingleRow(id, kind, canvasId, [visible](ViewSettingRow* r, QString*) {
        r->visible = visible;
        return true;
    }, error);
}

bool ViewSettingsPanel::setRowSelectable(const QString& id, bool selectable, const QString& kind,
                                         const QString& canvasId, QString* error) {
    return mutateSingleRow(id, kind, canvasId, [selectable](ViewSettingRow* r, QString*) {
        r->selectable = selectable;
        return true;
    }, error);
}

bool ViewSettingsPanel::setRowColor(const QString& id, const QColor& color, const QString& kind,
                                    const QString& canvasId, QString* error) {
    return mutateSingleRow(id, kind, canvasId, [color](ViewSettingRow* r, QString* err) {
        if (!color.isValid()) return setErr(err, "color must be valid");
        r->color = color;
        return true;
    }, error);
}

bool ViewSettingsPanel::setRowBrightness(const QString& id, int brightness, const QString& kind,
                                         const QString& canvasId, QString* error) {
    return mutateSingleRow(id, kind, canvasId, [brightness](ViewSettingRow* r, QString* err) {
        if (brightness < 0 || brightness > 100) {
            return setErr(err, QString("brightness must be between 0 and 100, got %1").arg(brightness));
        }
        r->brightness = brightness;
        return true;
    }, error);
}

bool ViewSettingsPanel::setRowHierarchyLevel(const QString& id, int level, const QString& kind,
                                             const QString& canvasId, QString* error) {
    return mutateSingleRow(id, kind, canvasId, [level](ViewSettingRow* r, QString* err) {
        if (level < 0) return setErr(err, QString("hierarchy_level must be >= 0, got %1").arg(level));
        r->hierarchyLevel = level;
        return true;
    }, error);
}

bool ViewSettingsPanel::setBulkFlag(bool visibleFlag, bool value, bool filteredOnly,
                                    const QString& canvasId, QString* error) {
    QString err;
    const QString c = resolveCanvas(canvasId, &err);
    if (c.isEmpty()) {
        setStatus(err, true);
        return setErr(error, err);
    }
    std::vector<ViewSettingRow> list = target(c)->readRows();
    const QString needle = filteredOnly ? filter() : QString();
    int touched = 0;
    for (ViewSettingRow& r : list) {
        if (filteredOnly && !rowMatchesSubstring(r, needle)) continue;
        if (visibleFlag) r.visible = value;
        else r.selectable = value;
        ++touched;
    }
    if (touched == 0) {
        setStatus("No matching rows to update.");
        return true;
    }
    return applyAll(c, list, error);
}

bool ViewSettingsPanel::setVisibleAll(bool visible, bool filteredOnly, const QString& canvasId, QString* error) {
    return setBulkFlag(true, visible, filteredOnly, canvasId, error);
}

bool ViewSettingsPanel::setSelectableAll(bool selectable, bool filteredOnly, const QString& canvasId, QString* error) {
    return setBulkFlag(false, selectable, filteredOnly, canvasId, error);
}

bool ViewSettingsPanel::savePreset(const QString& name, const QString& canvasOnly, QString* error) {
    if (!store_) {
        const QString msg = "no preset store is attached";
        setStatus(msg, true);
        return setErr(error, msg);
    }
    ViewSettingsStore::RowMap map;
    if (!canvasOnly.isEmpty()) {
        QString err;
        const QString c = resolveCanvas(canvasOnly, &err);
        if (c.isEmpty()) {
            setStatus(err, true);
            return setErr(error, err);
        }
        map.emplace(c, target(c)->readRows());
    } else {
        for (const auto& [c, t] : targets_) map.emplace(c, t->readRows());
    }
    QString err;
    if (!store_->savePreset(name, map, &err)) {
        setStatus(err, true);
        return setErr(error, err);
    }
    refreshPresets();
    presetCombo_->setEditText(name);
    setStatus("Saved preset '" + name + "'.");
    emit presetChanged("save", name);
    return true;
}

bool ViewSettingsPanel::loadPreset(const QString& name, const QString& canvasOnly,
                                   QStringList* applied, QStringList* skipped, QString* error) {
    if (!store_) {
        const QString msg = "no preset store is attached";
        setStatus(msg, true);
        return setErr(error, msg);
    }
    QString err;
    ViewSettingsStore::RowMap map;
    if (!store_->loadPreset(name, &map, &err)) {
        setStatus(err, true);
        return setErr(error, err);
    }
    QStringList didApply, didSkip;
    if (!canvasOnly.isEmpty()) {
        const QString c = resolveCanvas(canvasOnly, &err);
        if (c.isEmpty()) {
            setStatus(err, true);
            return setErr(error, err);
        }
        const auto it = map.find(c);
        if (it == map.end()) {
            err = "preset '" + name + "' has no settings for canvas '" + c + "'";
            setStatus(err, true);
            return setErr(error, err);
        }
        if (!target(c)->applyAll(it->second, &err)) {
            setStatus(err, true);
            return setErr(error, err);
        }
        didApply.append(c);
    } else {
        for (const auto& [c, rows] : map) {
            ViewSettingsTarget* t = target(c);
            if (!t) {
                didSkip.append(c);
                continue;
            }
            if (!t->applyAll(rows, &err)) {
                setStatus(err, true);
                reload();
                return setErr(error, err);
            }
            didApply.append(c);
        }
        if (didApply.isEmpty()) {
            err = "preset '" + name + "' has no canvases matching any open view";
            setStatus(err, true);
            return setErr(error, err);
        }
    }
    reload();
    if (applied) *applied = didApply;
    if (skipped) *skipped = didSkip;
    QString msg = "Loaded preset '" + name + "' (" + didApply.join(", ") + ").";
    if (!didSkip.isEmpty()) msg += " Skipped unregistered: " + didSkip.join(", ") + ".";
    setStatus(msg);
    emit presetChanged("load", name);
    return true;
}

bool ViewSettingsPanel::deletePreset(const QString& name, QString* error) {
    if (!store_) {
        const QString msg = "no preset store is attached";
        setStatus(msg, true);
        return setErr(error, msg);
    }
    QString err;
    if (!store_->deletePreset(name, &err)) {
        setStatus(err, true);
        return setErr(error, err);
    }
    refreshPresets();
    if (presetCombo_->currentText().trimmed() == name) presetCombo_->setEditText({});
    setStatus("Deleted preset '" + name + "'.");
    emit presetChanged("delete", name);
    return true;
}

bool ViewSettingsPanel::matchesFilter(const ViewSettingRow& row) const {
    return rowMatchesSubstring(row, filterEdit_->text());
}

void ViewSettingsPanel::applyFilter() {
    for (int r = 0; r < table_->rowCount(); ++r) {
        QString kind, id;
        bool show = true;
        if (rowKeyAt(r, &kind, &id)) {
            for (const ViewSettingRow& row : currentRows_) {
                if (row.kind == kind && row.id == id) {
                    show = matchesFilter(row);
                    break;
                }
            }
        }
        table_->setRowHidden(r, !show);
    }
}

void ViewSettingsPanel::updateSwatch(int tableRow, const ViewSettingRow& row) const {
    QTableWidgetItem* colorItem = table_->item(tableRow, ColColor);
    if (!colorItem) return;
    colorItem->setText(formatColor(row.color));
    colorItem->setIcon(colorSwatchIcon(row.color, row.brightness));
}

void ViewSettingsPanel::setStatus(const QString& text, bool isError) {
    status_->setText(text);
    const QColor c = isError ? Theme::current().fail : Theme::current().muted;
    status_->setStyleSheet(QString("color: %1;").arg(c.name()));
    if (isError) emit errorOccurred(text);
}

void ViewSettingsPanel::runButtonCommand(const QString& command, const QJsonObject& args,
                                         const std::function<bool(QString*)>& fallback) {
    if (session_ && session_->registry().find(command)) {
        const cmd::Result res = session_->call(command, args);
        if (!res.ok) setStatus(res.error, true);
        return;
    }
    QString err;
    if (!fallback(&err) && !err.isEmpty()) setStatus(err, true);
}

bool ViewSettingsPanel::rowKeyAt(int tableRow, QString* kind, QString* id) const {
    const QTableWidgetItem* item = table_->item(tableRow, ColItem);
    if (!item) return false;
    if (id) *id = item->data(Qt::UserRole).toString();
    if (kind) *kind = item->data(Qt::UserRole + 1).toString();
    return true;
}

void ViewSettingsPanel::handleItemChanged(int tableRow, int column) {
    if (updating_) return;
    if (column != ColVisible && column != ColSelectable) return;
    QString kind, id;
    if (!rowKeyAt(tableRow, &kind, &id)) return;
    const QTableWidgetItem* item = table_->item(tableRow, column);
    if (!item) return;
    const bool checked = item->checkState() == Qt::Checked;
    QString err;
    if (column == ColVisible) {
        setRowVisible(id, checked, kind, activeCanvas_, &err);
    } else {
        setRowSelectable(id, checked, kind, activeCanvas_, &err);
    }
}

void ViewSettingsPanel::handleCellDoubleClicked(int tableRow, int column) {
    if (column != ColColor) return;
    QString kind, id;
    if (!rowKeyAt(tableRow, &kind, &id)) return;
    QColor current;
    for (const ViewSettingRow& r : currentRows_) {
        if (r.kind == kind && r.id == id) {
            current = r.color;
            break;
        }
    }
    const QColor chosen = QColorDialog::getColor(current, this, "Choose colour for " + id,
                                                 QColorDialog::ShowAlphaChannel);
    if (!chosen.isValid()) return;
    QString err;
    setRowColor(id, chosen, kind, activeCanvas_, &err);
}

void ViewSettingsPanel::handleNumericEdit(int tableRow, int column, int value) {
    if (updating_) return;
    QString kind, id;
    if (!rowKeyAt(tableRow, &kind, &id)) return;
    QString err;
    if (column == ColBrightness) {
        setRowBrightness(id, value, kind, activeCanvas_, &err);
    } else if (column == ColLevels) {
        setRowHierarchyLevel(id, value, kind, activeCanvas_, &err);
    }
}

void addViewSettingsCommands(Session& s, ViewSettingsStore* store, ViewSettingsPanel* panel) {
    if (!store) throw std::invalid_argument("addViewSettingsCommands: store must not be null");

    const QJsonObject kCanvasEnum{
        {"type", "string"},
        {"enum", canvasJsonArray()},
        {"description", "canvas name: layout, schematic, timing, waveform, or graph"}};

    // view_settings_get (readOnly)
    s.addCommand({
        "view_settings_get",
        "Returns the current view settings rows for one canvas or all registered canvases.",
        cmd::object({}, {
            {"canvas", kCanvasEnum},
            {"filter", cmd::param("string", "optional case-insensitive substring filter across item, kind, id, and colour")},
        }),
        [panel](cmd::Context&, const QJsonObject& a) {
            if (!panel) refuse("view settings panel is not attached");
            const QString filter = a.contains("filter") ? a.value("filter").toString() : QString();
            QJsonObject canvasesObj;
            int total = 0;
            if (a.contains("canvas")) {
                const QString c = a.value("canvas").toString();
                if (!panel->target(c)) refuse("no target is registered for canvas '" + c + "'");
                std::vector<ViewSettingRow> matched;
                for (const ViewSettingRow& r : panel->rows(c)) {
                    if (rowMatchesSubstring(r, filter)) matched.push_back(r);
                }
                canvasesObj.insert(c, rowsToJson(matched));
                total = static_cast<int>(matched.size());
                return QJsonValue(QJsonObject{
                    {"canvas", c},
                    {"active_canvas", panel->activeCanvas()},
                    {"canvases", canvasesObj},
                    {"rows", rowsToJson(matched)},
                    {"count", total},
                });
            }
            for (const QString& c : panel->registeredCanvases()) {
                std::vector<ViewSettingRow> matched;
                for (const ViewSettingRow& r : panel->rows(c)) {
                    if (rowMatchesSubstring(r, filter)) matched.push_back(r);
                }
                total += static_cast<int>(matched.size());
                canvasesObj.insert(c, rowsToJson(matched));
            }
            return QJsonValue(QJsonObject{
                {"active_canvas", panel->activeCanvas()},
                {"canvases", canvasesObj},
                {"count", total},
            });
        },
        true});

    // view_settings_set
    s.addCommand({
        "view_settings_set",
        "Updates visibility, selectability, colour, brightness, or hierarchy level for rows on a canvas.",
        cmd::object({{"canvas", kCanvasEnum}}, {
            {"id", cmd::param("string", "row id to update")},
            {"kind", cmd::param("string", "row kind (optional unless id is shared by multiple kinds)")},
            {"label", cmd::param("string", "updated display label")},
            {"visible", cmd::param("boolean", "whether the row is visible")},
            {"selectable", cmd::param("boolean", "whether the row is selectable")},
            {"color", cmd::param("string", "colour as #rrggbb, #aarrggbb, or a Qt colour name")},
            {"brightness", cmd::param("integer", "brightness percentage from 0 to 100")},
            {"hierarchy_level", cmd::param("integer", "hierarchy level >= 0")},
            {"rows", cmd::param("array", "array of row patch objects with id and fields to update")},
            {"all_visible", cmd::param("boolean", "bulk-set visible on all (or filtered) rows")},
            {"all_selectable", cmd::param("boolean", "bulk-set selectable on all (or filtered) rows")},
            {"filter", cmd::param("string", "optional filter restricting all_visible / all_selectable")},
        }),
        [panel](cmd::Context&, const QJsonObject& a) {
            if (!panel) refuse("view settings panel is not attached");
            const QString canvas = a.value("canvas").toString();
            ViewSettingsTarget* t = panel->target(canvas);
            if (!t) refuse("no target is registered for canvas '" + canvas + "'");

            const bool hasRows = a.contains("rows");
            const bool hasId = a.contains("id");
            const bool hasBulk = a.contains("all_visible") || a.contains("all_selectable");
            const bool hasSingleFields = a.contains("kind") || a.contains("label") || a.contains("visible") ||
                                         a.contains("selectable") || a.contains("color") ||
                                         a.contains("brightness") || a.contains("hierarchy_level");
            if ((hasRows ? 1 : 0) + (hasId ? 1 : 0) + (hasBulk ? 1 : 0) != 1) {
                refuse("specify exactly one mode: 'id' (single row), 'rows' (batch), or 'all_visible'/'all_selectable' (bulk)");
            }
            if ((hasRows || hasBulk) && hasSingleFields) {
                refuse("single-row fields cannot be combined with 'rows' or bulk flags");
            }
            if (a.contains("filter") && !hasBulk) {
                refuse("'filter' is only valid with 'all_visible' or 'all_selectable'");
            }

            std::vector<ViewSettingRow> current = t->readRows();
            QString err;

            if (hasBulk) {
                const bool setVis = a.contains("all_visible");
                const bool setSel = a.contains("all_selectable");
                const bool visVal = a.value("all_visible").toBool();
                const bool selVal = a.value("all_selectable").toBool();
                const QString filter = a.contains("filter") ? a.value("filter").toString() : QString();
                int updated = 0;
                for (ViewSettingRow& r : current) {
                    if (!rowMatchesSubstring(r, filter)) continue;
                    if (setVis) r.visible = visVal;
                    if (setSel) r.selectable = selVal;
                    ++updated;
                }
                if (updated > 0 && !panel->applyAll(canvas, current, &err)) refuse(err);
                return QJsonValue(QJsonObject{
                    {"canvas", canvas},
                    {"updated", updated},
                    {"rows", rowsToJson(t->readRows())},
                });
            }

            if (hasId) {
                const QString id = a.value("id").toString();
                const QString kind = a.contains("kind") ? a.value("kind").toString() : QString();
                const int idx = findRowInList(current, id, kind, &err);
                if (idx < 0) refuse(err);
                ViewSettingRow updated = current[static_cast<size_t>(idx)];
                QJsonObject patch;
                for (const char* k : {"label", "visible", "selectable", "color", "brightness", "hierarchy_level"}) {
                    if (a.contains(k)) patch.insert(k, a.value(k));
                }
                if (!applyPatchToRow(patch, &updated, &err, canvas, true)) refuse(err);
                if (!panel->applyRow(updated, &err)) refuse(err);
                return QJsonValue(QJsonObject{
                    {"canvas", canvas},
                    {"updated", 1},
                    {"row", updated.toJson()},
                });
            }

            // hasRows
            const QJsonArray patches = a.value("rows").toArray();
            if (patches.isEmpty()) refuse("'rows' must be a non-empty array");
            QSet<QString> touchedKeys;
            for (int i = 0; i < patches.size(); ++i) {
                if (!patches[i].isObject()) refuse(QString("rows[%1] must be a JSON object").arg(i));
                const QJsonObject p = patches[i].toObject();
                if (!p.contains("id") || !p.value("id").isString() || p.value("id").toString().trimmed().isEmpty()) {
                    refuse(QString("rows[%1].id must be a non-empty string").arg(i));
                }
                const QString id = p.value("id").toString();
                if (p.contains("kind") && !p.value("kind").isString()) {
                    refuse(QString("rows[%1].kind must be a string").arg(i));
                }
                const QString kind = p.contains("kind") ? p.value("kind").toString() : QString();
                const int idx = findRowInList(current, id, kind, &err);
                if (idx < 0) refuse(QString("rows[%1]: %2").arg(i).arg(err));
                ViewSettingRow& targetRow = current[static_cast<size_t>(idx)];
                const QString key = makeRowKey(targetRow.kind, targetRow.id);
                if (touchedKeys.contains(key)) {
                    refuse(QString("rows[%1] duplicates row '%2:%3'").arg(i).arg(targetRow.kind, targetRow.id));
                }
                touchedKeys.insert(key);
                if (!applyPatchToRow(p, &targetRow, &err, canvas, true)) {
                    refuse(QString("rows[%1]: %2").arg(i).arg(err));
                }
            }
            if (!panel->applyAll(canvas, current, &err)) refuse(err);
            return QJsonValue(QJsonObject{
                {"canvas", canvas},
                {"updated", patches.size()},
                {"rows", rowsToJson(t->readRows())},
            });
        },
        false});

    // view_settings_preset_save
    s.addCommand({
        "view_settings_preset_save",
        "Saves the current view settings (or an explicit canvases map) to a named JSON preset beside the workspace.",
        cmd::object({{"name", cmd::param("string", "preset name (letters, digits, '.', '_' or '-', no '..' or '/')")}}, {
            {"canvas", kCanvasEnum},
            {"canvases", cmd::param("object", "explicit map of canvas name to full ViewSettingRow arrays")},
        }),
        [store, panel](cmd::Context&, const QJsonObject& a) {
            const QString name = a.value("name").toString();
            if (a.contains("canvas") && a.contains("canvases")) {
                refuse("specify either 'canvas' or 'canvases', not both");
            }
            QString err;
            ViewSettingsStore::RowMap map;
            if (a.contains("canvases")) {
                const QJsonObject doc{
                    {"schema_version", ViewSettingsStore::kSchemaVersion},
                    {"name", name},
                    {"canvases", a.value("canvases")},
                };
                if (!ViewSettingsStore::validatePreset(doc, name, &map, &err)) refuse(err);
            } else {
                if (!panel) refuse("view settings panel is not attached; pass 'canvases' explicitly to save headlessly");
                if (a.contains("canvas")) {
                    const QString c = a.value("canvas").toString();
                    if (!panel->target(c)) refuse("no target is registered for canvas '" + c + "'");
                    map.emplace(c, panel->rows(c));
                } else {
                    for (const QString& c : panel->registeredCanvases()) map.emplace(c, panel->rows(c));
                }
            }
            if (!store->savePreset(name, map, &err)) refuse(err);
            if (panel) panel->refreshPresets();
            QJsonArray savedCanvases;
            for (const auto& [c, _] : map) savedCanvases.append(c);
            return QJsonValue(QJsonObject{
                {"name", name},
                {"path", store->presetPath(name)},
                {"canvases", savedCanvases},
            });
        },
        false});

    // view_settings_preset_load
    s.addCommand({
        "view_settings_preset_load",
        "Loads a named view settings preset and applies it to registered canvases (or returns it when no panel is attached).",
        cmd::object({{"name", cmd::param("string", "preset name")}}, {
            {"canvas", kCanvasEnum},
        }),
        [store, panel](cmd::Context&, const QJsonObject& a) {
            const QString name = a.value("name").toString();
            const QString canvasOnly = a.contains("canvas") ? a.value("canvas").toString() : QString();
            QString err;
            if (!panel) {
                ViewSettingsStore::RowMap map;
                if (!store->loadPreset(name, &map, &err)) refuse(err);
                QJsonObject outCanvases;
                if (!canvasOnly.isEmpty()) {
                    const auto it = map.find(canvasOnly);
                    if (it == map.end()) refuse("preset '" + name + "' has no settings for canvas '" + canvasOnly + "'");
                    outCanvases.insert(canvasOnly, rowsToJson(it->second));
                } else {
                    for (const auto& [c, rows] : map) outCanvases.insert(c, rowsToJson(rows));
                }
                return QJsonValue(QJsonObject{
                    {"name", name},
                    {"canvases", outCanvases},
                });
            }
            QStringList applied, skipped;
            if (!panel->loadPreset(name, canvasOnly, &applied, &skipped, &err)) refuse(err);
            QJsonArray appliedArr, skippedArr;
            for (const QString& c : applied) appliedArr.append(c);
            for (const QString& c : skipped) skippedArr.append(c);
            return QJsonValue(QJsonObject{
                {"name", name},
                {"applied", appliedArr},
                {"skipped", skippedArr},
            });
        },
        false});

    // view_settings_preset_list (readOnly)
    s.addCommand({
        "view_settings_preset_list",
        "Lists saved view settings presets beside the workspace.",
        cmd::object({}),
        [store](cmd::Context&, const QJsonObject&) {
            QString err;
            const QStringList names = store->listPresets(&err);
            if (!err.isEmpty()) refuse(err);
            QJsonArray arr;
            for (const QString& n : names) arr.append(n);
            return QJsonValue(QJsonObject{
                {"presets", arr},
                {"count", arr.size()},
                {"directory", store->presetsDir()},
            });
        },
        true});

    // view_settings_preset_delete
    s.addCommand({
        "view_settings_preset_delete",
        "Deletes a saved view settings preset beside the workspace.",
        cmd::object({{"name", cmd::param("string", "preset name")}}),
        [store, panel](cmd::Context&, const QJsonObject& a) {
            const QString name = a.value("name").toString();
            QString err;
            if (!store->deletePreset(name, &err)) refuse(err);
            if (panel) panel->refreshPresets();
            return QJsonValue(QJsonObject{{"deleted", name}});
        },
        false});
}

}  // namespace app
