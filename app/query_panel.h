#pragma once
// Query panel + Attribute Group Manager (P2 gap F8):
// structured attribute predicates (eq/contains/lt/gt/glob) combined with AND/OR, saved named attribute groups,
// live match evaluation over generic object records, and strict JSON round-trip.
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;

namespace app {

struct QueryPredicate {
    QString attribute;
    QString op;     // "eq" | "contains" | "glob" | "lt" | "gt"
    QString value;

    bool matches(const QMap<QString, QString>& attrs) const;
};

struct AttributeGroup {
    QString name;
    QStringList attributes;
};

QList<int> runAttributeQuery(const QList<QMap<QString, QString>>& objects,
                             const QList<QueryPredicate>& predicates,
                             bool matchAll = true);

class QueryPanelWidget : public QWidget {
    Q_OBJECT
public:
    explicit QueryPanelWidget(QWidget* parent = nullptr);

    void setObjects(const QList<QMap<QString, QString>>& objects);
    bool loadObjectsJson(const QString& path);
    bool exportMatchesCsv(const QString& path) const;
    void setAttributeGroup(const AttributeGroup& group);
    int runQuery(const QString& attr, const QString& op, const QString& value);
    int matchCount() const;
    QJsonObject stateJson() const;

    QSize sizeHint() const override { return {800, 440}; }

private:
    QList<QMap<QString, QString>> objects_;
    QList<AttributeGroup> groups_;
    QLineEdit* attrEdit_ = nullptr;
    QComboBox* opCombo_ = nullptr;
    QLineEdit* valEdit_ = nullptr;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
