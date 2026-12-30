#pragma once
// Script editor + command search panel (P3 gap F11).
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLineEdit;
class QListWidget;
class QPlainTextEdit;

namespace app {

class ScriptSearchWidget : public QWidget {
    Q_OBJECT
public:
    explicit ScriptSearchWidget(QWidget* parent = nullptr);
    void setCommands(const QStringList& commands);
    void setSearch(const QString& text);
    // Loads command names/signatures from a JSON manifest or line-delimited text file.
    bool loadCommandsFile(const QString& path);
    // Searches disk files under rootDir matching pattern (case-insensitive substring or regex) across extensions.
    QStringList searchFiles(const QString& rootDir, const QString& pattern, bool regex = false,
                            const QStringList& extensions = {QStringLiteral("tcl"), QStringLiteral("py"),
                                                             QStringLiteral("cir"), QStringLiteral("sp"),
                                                             QStringLiteral("v"), QStringLiteral("sv")});
    bool loadScriptFile(const QString& path);
    bool saveScriptFile(const QString& path) const;
    int matchCount() const;
    void setScript(const QString& script);
    QString script() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {700, 400}; }

private:
    void refill();
    QStringList commands_;
    QLineEdit* search_ = nullptr;
    QListWidget* list_ = nullptr;
    QPlainTextEdit* editor_ = nullptr;
};

}  // namespace app
