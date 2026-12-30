#include "app/bus_alias_panel.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

QStringList expandBusMember(const QString& expr) {
    const QString s = expr.trimmed();
    if (s.isEmpty()) return {};
    static const QRegularExpression kRange(QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)\\[(\\d+):(\\d+)\\]$"));
    const auto m = kRange.match(s);
    if (!m.hasMatch()) return {s};
    const QString base = m.captured(1);
    const int a = m.captured(2).toInt();
    const int b = m.captured(3).toInt();
    const int step = (a <= b) ? 1 : -1;
    QStringList out;
    for (int i = a; step > 0 ? i <= b : i >= b; i += step) {
        out.append(QStringLiteral("%1[%2]").arg(base).arg(i));
    }
    return out;
}

namespace {
bool expandRec(const QString& name, const QMap<QString, QString>& aliases, QSet<QString>& visiting,
               QStringList& out, QString* error) {
    if (visiting.contains(name)) {
        if (error) *error = QStringLiteral("Cyclic bus alias '%1'.").arg(name);
        return false;
    }
    if (!aliases.contains(name)) {
        if (error) *error = QStringLiteral("Unknown bus alias '%1'.").arg(name);
        return false;
    }
    visiting.insert(name);
    for (const QString& raw : aliases.value(name).split(',', Qt::SkipEmptyParts)) {
        const QString tok = raw.trimmed();
        if (aliases.contains(tok)) {
            if (!expandRec(tok, aliases, visiting, out, error)) return false;
        } else {
            out.append(expandBusMember(tok));
        }
    }
    visiting.remove(name);
    return true;
}
}  // namespace

QStringList expandBusAlias(const QString& aliasName, const QMap<QString, QString>& aliases, QString* error) {
    QSet<QString> visiting;
    QStringList out;
    if (!expandRec(aliasName.trimmed(), aliases, visiting, out, error)) return {};
    return out;
}

BusAliasPanel::BusAliasPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Hierarchical bus alias manager"));
    auto* root = new QVBoxLayout(this);
    table_ = new QTableWidget(0, 3, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Alias"), QStringLiteral("Definition"), QStringLiteral("Expanded")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void BusAliasPanel::setAliases(const QMap<QString, QString>& aliases) {
    aliases_ = aliases;
    table_->setRowCount(aliases_.size());
    int r = 0;
    for (auto it = aliases_.constBegin(); it != aliases_.constEnd(); ++it, ++r) {
        QString err;
        const QStringList exp = expandBusAlias(it.key(), aliases_, &err);
        table_->setItem(r, 0, new QTableWidgetItem(it.key()));
        table_->setItem(r, 1, new QTableWidgetItem(it.value()));
        table_->setItem(r, 2, new QTableWidgetItem(err.isEmpty() ? exp.join(QStringLiteral(", ")) : err));
    }
}

bool BusAliasPanel::saveAliasesJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonObject o;
    for (auto it = aliases_.constBegin(); it != aliases_.constEnd(); ++it) o.insert(it.key(), it.value());
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    return true;
}

bool BusAliasPanel::loadAliasesJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    QMap<QString, QString> out;
    const auto o = doc.object();
    for (auto it = o.begin(); it != o.end(); ++it) out.insert(it.key(), it.value().toString());
    if (out.isEmpty()) return false;
    setAliases(out);
    return true;
}

QJsonObject BusAliasPanel::stateJson() const {
    return QJsonObject{{"aliasCount", aliases_.size()}};
}

}  // namespace app
