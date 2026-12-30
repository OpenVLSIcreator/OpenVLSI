#include "app/object_inspector.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>

namespace app {

QStringList inspectorTabsForKind(InspectObjectKind kind) {
    switch (kind) {
        case InspectObjectKind::Path:     return {QStringLiteral("Summary"), QStringLiteral("Clock"), QStringLiteral("Data"), QStringLiteral("Schematic")};
        case InspectObjectKind::Instance: return {QStringLiteral("Summary"), QStringLiteral("Pins"), QStringLiteral("Params"), QStringLiteral("Power")};
        case InspectObjectKind::Net:      return {QStringLiteral("Summary"), QStringLiteral("Fanout"), QStringLiteral("RC"), QStringLiteral("Constraints")};
    }
    return {QStringLiteral("Summary")};
}

ObjectInspectorWidget::ObjectInspectorWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Object property inspector"));
    auto* root = new QVBoxLayout(this);
    title_ = new QLabel(QStringLiteral("No object selected"), this);
    root->addWidget(title_);
    tabs_ = new QTabWidget(this);
    root->addWidget(tabs_, 1);
    setObject(InspectObjectKind::Instance, {});
}

void ObjectInspectorWidget::setObject(InspectObjectKind kind, const QString& name,
                                      const QMap<QString, QMap<QString, QString>>& tabFields) {
    kind_ = kind;
    name_ = name;
    title_->setText(name.isEmpty() ? QStringLiteral("No object selected") : name);
    while (tabs_->count() > 0) {
        QWidget* w = tabs_->widget(0);
        tabs_->removeTab(0);
        delete w;
    }
    for (const QString& tabName : inspectorTabsForKind(kind)) {
        auto* tbl = new QTableWidget(0, 2, tabs_);
        tbl->setHorizontalHeaderLabels({QStringLiteral("Property"), QStringLiteral("Value")});
        tbl->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        const auto fields = tabFields.value(tabName);
        tbl->setRowCount(fields.size());
        int row = 0;
        for (auto it = fields.constBegin(); it != fields.constEnd(); ++it, ++row) {
            tbl->setItem(row, 0, new QTableWidgetItem(it.key()));
            tbl->setItem(row, 1, new QTableWidgetItem(it.value()));
        }
        tabs_->addTab(tbl, tabName);
    }
}

bool ObjectInspectorWidget::loadObjectJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    const auto o = doc.object();
    const QString ks = o.value(QStringLiteral("kind")).toString().toLower();
    const InspectObjectKind k = (ks == QStringLiteral("path")) ? InspectObjectKind::Path
                              : (ks == QStringLiteral("net"))  ? InspectObjectKind::Net
                                                               : InspectObjectKind::Instance;
    QMap<QString, QMap<QString, QString>> tf;
    const auto fieldsObj = o.value(QStringLiteral("fields")).toObject();
    for (auto it = fieldsObj.begin(); it != fieldsObj.end(); ++it) {
        QMap<QString, QString> kv;
        const auto m = it.value().toObject();
        for (auto jt = m.begin(); jt != m.end(); ++jt) kv.insert(jt.key(), jt.value().toVariant().toString());
        tf.insert(it.key(), kv);
    }
    setObject(k, o.value(QStringLiteral("name")).toString(), tf);
    return true;
}

bool ObjectInspectorWidget::exportObjectJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonObject fieldsObj;
    for (int i = 0; i < tabs_->count(); ++i) {
        auto* tbl = qobject_cast<QTableWidget*>(tabs_->widget(i));
        if (!tbl) continue;
        QJsonObject kv;
        for (int r = 0; r < tbl->rowCount(); ++r) {
            if (tbl->item(r, 0) && tbl->item(r, 1))
                kv.insert(tbl->item(r, 0)->text(), tbl->item(r, 1)->text());
        }
        fieldsObj.insert(tabs_->tabText(i), kv);
    }
    QJsonObject root = stateJson();
    root.insert(QStringLiteral("fields"), fieldsObj);
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

QStringList ObjectInspectorWidget::currentTabs() const {
    QStringList out;
    for (int i = 0; i < tabs_->count(); ++i) out.append(tabs_->tabText(i));
    return out;
}

QJsonObject ObjectInspectorWidget::stateJson() const {
    const QString k = kind_ == InspectObjectKind::Path ? QStringLiteral("path")
                    : kind_ == InspectObjectKind::Net  ? QStringLiteral("net")
                                                       : QStringLiteral("instance");
    return QJsonObject{{"kind", k}, {"name", name_}, {"tabs", QJsonArray::fromStringList(currentTabs())}};
}

}  // namespace app
