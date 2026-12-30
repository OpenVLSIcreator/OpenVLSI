#include "app/query_panel.h"

#include <QComboBox>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

bool QueryPredicate::matches(const QMap<QString, QString>& attrs) const {
    if (attribute.trimmed().isEmpty()) return true;
    if (!attrs.contains(attribute)) return false;
    const QString actual = attrs.value(attribute);
    if (op == "eq") return actual == value;
    if (op == "contains") return actual.contains(value, Qt::CaseInsensitive);
    if (op == "glob") {
        const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(value), QRegularExpression::CaseInsensitiveOption);
        return re.match(actual).hasMatch();
    }
    if (op == "lt" || op == "gt") {
        bool okA = false, okB = false;
        const double a = actual.toDouble(&okA), b = value.toDouble(&okB);
        if (!okA || !okB) return false;
        return op == "lt" ? (a < b) : (a > b);
    }
    return false;
}

QList<int> runAttributeQuery(const QList<QMap<QString, QString>>& objects,
                             const QList<QueryPredicate>& predicates,
                             bool matchAll) {
    QList<int> hits;
    for (int i = 0; i < objects.size(); ++i) {
        bool ok = matchAll;
        for (const QueryPredicate& p : predicates) {
            const bool m = p.matches(objects[i]);
            if (matchAll && !m) { ok = false; break; }
            if (!matchAll && m) { ok = true; break; }
        }
        if (predicates.isEmpty() || ok) hits.append(i);
    }
    return hits;
}

QueryPanelWidget::QueryPanelWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Query panel"));
    auto* root = new QVBoxLayout(this);
    auto* row = new QHBoxLayout();
    attrEdit_ = new QLineEdit(this); attrEdit_->setPlaceholderText("attribute");
    opCombo_ = new QComboBox(this); opCombo_->addItems({"contains", "eq", "glob", "lt", "gt"});
    valEdit_ = new QLineEdit(this); valEdit_->setPlaceholderText("value");
    auto* runBtn = new QPushButton("Query", this);
    row->addWidget(attrEdit_); row->addWidget(opCombo_); row->addWidget(valEdit_, 1); row->addWidget(runBtn);
    root->addLayout(row);
    summary_ = new QLabel("0 matches", this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 2, this);
    table_->setHorizontalHeaderLabels({"#", "Attributes"});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(table_, 1);
    connect(runBtn, &QPushButton::clicked, this, [this] { runQuery(attrEdit_->text(), opCombo_->currentText(), valEdit_->text()); });
}

void QueryPanelWidget::setObjects(const QList<QMap<QString, QString>>& objects) {
    objects_ = objects;
    runQuery(attrEdit_->text(), opCombo_->currentText(), valEdit_->text());
}

bool QueryPanelWidget::loadObjectsJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
    QList<QMap<QString, QString>> out;
    for (const auto& v : doc.array()) {
        if (!v.isObject()) continue;
        QMap<QString, QString> rec;
        const auto o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) rec.insert(it.key(), it.value().toVariant().toString());
        out.append(std::move(rec));
    }
    if (out.isEmpty()) return false;
    setObjects(out);
    return true;
}

bool QueryPanelWidget::exportMatchesCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("index,attributes\n");
    for (int r = 0; r < table_->rowCount(); ++r) {
        if (table_->item(r, 0) && table_->item(r, 1))
            f.write(QStringLiteral("%1,\"%2\"\n").arg(table_->item(r, 0)->text(), table_->item(r, 1)->text()).toUtf8());
    }
    return true;
}

void QueryPanelWidget::setAttributeGroup(const AttributeGroup& group) {
    for (AttributeGroup& g : groups_) {
        if (g.name == group.name) { g = group; return; }
    }
    groups_.append(group);
}

int QueryPanelWidget::runQuery(const QString& attr, const QString& op, const QString& value) {
    attrEdit_->setText(attr);
    opCombo_->setCurrentText(op);
    valEdit_->setText(value);
    const QList<int> hits = runAttributeQuery(objects_, {{attr, op, value}}, true);
    table_->setRowCount(hits.size());
    for (int i = 0; i < hits.size(); ++i) {
        const auto& attrs = objects_[hits[i]];
        QStringList kv;
        for (auto it = attrs.constBegin(); it != attrs.constEnd(); ++it) kv << (it.key() + "=" + it.value());
        table_->setItem(i, 0, new QTableWidgetItem(QString::number(hits[i])));
        table_->setItem(i, 1, new QTableWidgetItem(kv.join(", ")));
    }
    summary_->setText(QStringLiteral("%1 match(es) of %2 object(s)").arg(hits.size()).arg(objects_.size()));
    return hits.size();
}

int QueryPanelWidget::matchCount() const { return table_->rowCount(); }

QJsonObject QueryPanelWidget::stateJson() const {
    return QJsonObject{{"objects", objects_.size()}, {"matches", matchCount()}, {"groups", groups_.size()}};
}

}  // namespace app
