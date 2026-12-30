#pragma once
// Scripting API parity extension registry (P2 gap S3):
// custom menus, toolbar hooks, annotations, and visual-mode callbacks registered from scripts.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QTableWidget;

namespace app {

struct ScriptExtensionItem {
    QString kind;    // "menu" | "toolbar" | "annotation" | "visual_mode"
    QString name;
    QString command;
};

class ScriptParityPanel : public QWidget {
    Q_OBJECT
public:
    explicit ScriptParityPanel(QWidget* parent = nullptr);
    bool registerExtension(const ScriptExtensionItem& item, QString* error = nullptr);
    bool saveRegistryJson(const QString& path) const;
    bool loadRegistryJson(const QString& path, QString* error = nullptr);
    // Compares registered commands against a required-command list file (one command per line); returns missing commands.
    QStringList diffAgainstFile(const QString& referencePath, bool* ok = nullptr) const;
    int countByKind(const QString& kind) const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {640, 300}; }

private:
    QList<ScriptExtensionItem> items_;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
