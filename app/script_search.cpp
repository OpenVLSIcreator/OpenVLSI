#include "app/script_search.h"

#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSplitter>
#include <QVBoxLayout>

namespace app {

ScriptSearchWidget::ScriptSearchWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Script editor and command search"));
    auto* root = new QVBoxLayout(this);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(QStringLiteral("Search API commands..."));
    search_->setProperty("api", "ui_script_search");
    root->addWidget(search_);

    auto* split = new QSplitter(Qt::Horizontal, this);
    list_ = new QListWidget(split);
    editor_ = new QPlainTextEdit(split);
    root->addWidget(split, 1);

    connect(search_, &QLineEdit::textChanged, this, [this] { refill(); });
}

void ScriptSearchWidget::setCommands(const QStringList& commands) { commands_ = commands; refill(); }
void ScriptSearchWidget::setSearch(const QString& text) { search_->setText(text); }

bool ScriptSearchWidget::loadCommandsFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QByteArray raw = f.readAll();
    QStringList cmds;
    if (path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError) return false;
        const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value(QStringLiteral("commands")).toArray();
        for (const auto& v : arr) {
            const QString s = v.isObject() ? v.toObject().value(QStringLiteral("name")).toString() : v.toString();
            if (!s.trimmed().isEmpty()) cmds.append(s.trimmed());
        }
    } else {
        for (const QString& ln : QString::fromUtf8(raw).split(QLatin1Char('\n'))) {
            const QString t = ln.trimmed();
            if (!t.isEmpty() && !t.startsWith(QLatin1Char('#'))) cmds.append(t);
        }
    }
    if (cmds.isEmpty()) return false;
    setCommands(cmds);
    return true;
}

QStringList ScriptSearchWidget::searchFiles(const QString& rootDir, const QString& pattern, bool regex,
                                            const QStringList& extensions) {
    QStringList hits;
    if (rootDir.trimmed().isEmpty() || pattern.isEmpty()) return hits;
    QRegularExpression re;
    if (regex) {
        re = QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption);
        if (!re.isValid()) return hits;
    }
    QDirIterator it(rootDir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext() && hits.size() < 500) {
        const QString fp = it.next();
        if (!extensions.isEmpty()) {
            const QString ext = it.fileInfo().suffix().toLower();
            if (!extensions.contains(ext)) continue;
        }
        QFile f(fp);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
        int lineNo = 0;
        while (!f.atEnd() && hits.size() < 500) {
            ++lineNo;
            const QString line = QString::fromUtf8(f.readLine()).trimmed();
            const bool matched = regex ? re.match(line).hasMatch() : line.contains(pattern, Qt::CaseInsensitive);
            if (matched) hits.append(QStringLiteral("%1:%2: %3").arg(fp).arg(lineNo).arg(line.left(160)));
        }
    }
    return hits;
}

bool ScriptSearchWidget::loadScriptFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    setScript(QString::fromUtf8(f.readAll()));
    return true;
}

bool ScriptSearchWidget::saveScriptFile(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(script().toUtf8());
    return true;
}

int ScriptSearchWidget::matchCount() const { return list_->count(); }
void ScriptSearchWidget::setScript(const QString& script) { editor_->setPlainText(script); }
QString ScriptSearchWidget::script() const { return editor_->toPlainText(); }

void ScriptSearchWidget::refill() {
    const QString q = search_->text().trimmed();
    list_->clear();
    for (const QString& c : commands_) {
        if (q.isEmpty() || c.contains(q, Qt::CaseInsensitive)) list_->addItem(c);
    }
}

QJsonObject ScriptSearchWidget::stateJson() const {
    return QJsonObject{{"totalCommands", commands_.size()}, {"matches", matchCount()}, {"scriptLength", script().size()}};
}

}  // namespace app
