#include "app/script_parity.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

ScriptParityPanel::ScriptParityPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Scripting API parity registry"));
    auto* root = new QVBoxLayout(this);
    table_ = new QTableWidget(0, 3, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Kind"), QStringLiteral("Name"), QStringLiteral("Command")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

bool ScriptParityPanel::registerExtension(const ScriptExtensionItem& item, QString* error) {
    static const QStringList kKinds = {QStringLiteral("menu"), QStringLiteral("toolbar"), QStringLiteral("annotation"), QStringLiteral("visual_mode")};
    if (!kKinds.contains(item.kind) || item.name.trimmed().isEmpty() || item.command.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("Extension requires valid kind (menu/toolbar/annotation/visual_mode), name, and command.");
        return false;
    }
    items_.append(item);
    const int r = table_->rowCount();
    table_->insertRow(r);
    table_->setItem(r, 0, new QTableWidgetItem(item.kind));
    table_->setItem(r, 1, new QTableWidgetItem(item.name));
    table_->setItem(r, 2, new QTableWidgetItem(item.command));
    return true;
}

bool ScriptParityPanel::saveRegistryJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonArray arr;
    for (const auto& it : items_)
        arr.append(QJsonObject{{"kind", it.kind}, {"name", it.name}, {"command", it.command}});
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    return true;
}

bool ScriptParityPanel::loadRegistryJson(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = QStringLiteral("Cannot open %1").arg(path);
        return false;
    }
    QJsonParseError perr{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isArray()) {
        if (error) *error = QStringLiteral("Invalid JSON array in %1").arg(path);
        return false;
    }
    items_.clear();
    table_->setRowCount(0);
    for (const auto& v : doc.array()) {
        const auto o = v.toObject();
        ScriptExtensionItem it{o.value(QStringLiteral("kind")).toString(),
                               o.value(QStringLiteral("name")).toString(),
                               o.value(QStringLiteral("command")).toString()};
        if (!registerExtension(it, error)) return false;
    }
    return true;
}

QStringList ScriptParityPanel::diffAgainstFile(const QString& referencePath, bool* ok) const {
    QFile f(referencePath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (ok) *ok = false;
        return {};
    }
    QSet<QString> have;
    for (const auto& it : items_) {
        have.insert(it.command.trimmed());
        have.insert(it.name.trimmed());
    }
    QStringList missing;
    for (const QString& raw : QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'))) {
        const QString cmd = raw.trimmed();
        if (cmd.isEmpty() || cmd.startsWith(QLatin1Char('#'))) continue;
        if (!have.contains(cmd)) missing.append(cmd);
    }
    if (ok) *ok = true;
    return missing;
}

int ScriptParityPanel::countByKind(const QString& kind) const {
    int n = 0;
    for (const auto& it : items_) if (it.kind == kind) ++n;
    return n;
}

QJsonObject ScriptParityPanel::stateJson() const {
    return QJsonObject{{"total", items_.size()}, {"menus", countByKind("menu")}, {"toolbars", countByKind("toolbar")},
                       {"annotations", countByKind("annotation")}, {"visualModes", countByKind("visual_mode")}};
}

}  // namespace app
