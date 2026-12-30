#pragma once
// Cross-view Selection List / Work List bus: keeps objects gathered from several views in deterministic insertion
// order across tab switches, deduplicated by (viewKey, kind, id), and emits jump/reselect signals.
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>

#include <tuple>

namespace app {

struct WorkItem {
    QString viewKey;   // e.g. "lib/cell/view" or run identifier
    QString kind;      // e.g. "instance", "wire", "label", "pin", "shape", "text", "net"
    QString id;        // stable identifier within (viewKey, kind)
    QString label;     // plain-word display name (falls back to id when empty)
    QJsonObject meta;  // optional extra detail (cell, net, layer, bounds, ...)

    std::tuple<QString, QString, QString> key() const { return {viewKey, kind, id}; }
    bool sameKey(const WorkItem& other) const { return viewKey == other.viewKey && kind == other.kind && id == other.id; }
    bool operator==(const WorkItem& other) const {
        return viewKey == other.viewKey && kind == other.kind && id == other.id && label == other.label && meta == other.meta;
    }
    bool operator!=(const WorkItem& other) const { return !(*this == other); }

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, WorkItem* out, QString* error = nullptr);
};

class SelectionBus : public QObject {
    Q_OBJECT
public:
    using Key = std::tuple<QString, QString, QString>;
    explicit SelectionBus(QObject* parent = nullptr);

    const QList<WorkItem>& items() const { return items_; }
    bool isEmpty() const { return items_.isEmpty(); }
    int count() const { return (int)items_.size(); }

    // Deduplicated insert by (viewKey, kind, id); returns true if inserted, false if already present or invalid.
    // On invalid input, `error` (if non-null) receives a plain-word reason; on duplicate, `*error` is cleared.
    bool add(const WorkItem& item, QString* error = nullptr);
    // Validates all items first (atomic: refuses all if any is invalid), then adds non-duplicates in order.
    bool addMany(const QList<WorkItem>& items, int* added = nullptr, QString* error = nullptr);
    bool remove(const Key& key);
    bool remove(const QString& viewKey, const QString& kind, const QString& id);
    int removeAt(const QList<int>& rows);
    void clear();
    // Replaces all items atomically after validating and deduplicating (first occurrence wins).
    bool replaceAll(const QList<WorkItem>& items, QString* error = nullptr);

    int indexOf(const QString& viewKey, const QString& kind, const QString& id) const;
    const WorkItem* find(const QString& viewKey, const QString& kind, const QString& id) const;

    void requestFocus(const WorkItem& item);
    void requestReselect(const QString& viewKey, const QList<WorkItem>& items);
    // Groups `items` by viewKey in first-seen order and emits reselectRequested once per viewKey.
    QStringList requestReselectGrouped(const QList<WorkItem>& items);

    QJsonObject toJson() const;
    // Parses {"version": 1, "items": [...]}. Fails closed without mutating the bus on any malformed entry.
    bool fromJson(const QJsonObject& obj, QString* error = nullptr);

signals:
    void changed();
    void focusRequested(const WorkItem& item);
    void reselectRequested(const QString& viewKey, const QList<WorkItem>& items);

private:
    static bool validateItem(const WorkItem& item, QString* error);
    QList<WorkItem> items_;
};

}  // namespace app
