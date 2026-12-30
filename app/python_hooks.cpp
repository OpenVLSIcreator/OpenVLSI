#include "app/python_hooks.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

bool PythonHooksPanel::saveHooksJson(const QString& path) const {
    QJsonArray arr;
    for (const auto& h : hooks_) {
        arr.append(QJsonObject{{"name", h.name}, {"trigger", h.trigger}, {"pythonSnippet", h.pythonSnippet}});
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    return true;
}

bool PythonHooksPanel::loadHooksJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
    QList<AutomationHook> next;
    for (const QJsonValue& v : doc.array()) {
        if (!v.isObject()) continue;
        const QJsonObject o = v.toObject();
        next.push_back({o.value(QStringLiteral("name")).toString(),
                        o.value(QStringLiteral("pythonSnippet")).toString(),
                        o.value(QStringLiteral("trigger")).toString(QStringLiteral("manual"))});
    }
    setHooks(next);
    return true;
}

QJsonObject PythonHooksPanel::executeHook(const QString& name, const QJsonObject& contextJson, int timeoutMs) const {
    const QString snippet = snippetFor(name);
    if (snippet.isEmpty()) return QJsonObject{{"ok", false}, {"error", "Hook not found: " + name}};
    const QString py = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (py.isEmpty()) return QJsonObject{{"ok", false}, {"error", "python3 not found on PATH"}};
    QProcess p;
    p.start(py, {QStringLiteral("-c"), snippet});
    if (!p.waitForStarted(2000)) return QJsonObject{{"ok", false}, {"error", "failed to start python3"}};
    p.write(QJsonDocument(contextJson).toJson(QJsonDocument::Compact));
    p.closeWriteChannel();
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        return QJsonObject{{"ok", false}, {"error", "hook timed out"}};
    }
    const bool ok = (p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0);
    return QJsonObject{
        {"ok", ok},
        {"exitCode", p.exitCode()},
        {"stdout", QString::fromUtf8(p.readAllStandardOutput()).trimmed()},
        {"stderr", QString::fromUtf8(p.readAllStandardError()).trimmed()},
    };
}

PythonHooksPanel::PythonHooksPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Python API and automation hooks"));
    auto* root = new QVBoxLayout(this);
    table_ = new QTableWidget(0, 3, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Hook"), QStringLiteral("Trigger"), QStringLiteral("Python Snippet")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void PythonHooksPanel::setHooks(const QList<AutomationHook>& hooks) {
    hooks_ = hooks;
    table_->setRowCount(hooks_.size());
    for (int i = 0; i < hooks_.size(); ++i) {
        table_->setItem(i, 0, new QTableWidgetItem(hooks_[i].name));
        table_->setItem(i, 1, new QTableWidgetItem(hooks_[i].trigger));
        table_->setItem(i, 2, new QTableWidgetItem(hooks_[i].pythonSnippet));
    }
}

QString PythonHooksPanel::snippetFor(const QString& name) const {
    for (const auto& h : hooks_) if (h.name == name) return h.pythonSnippet;
    return {};
}

QJsonObject PythonHooksPanel::stateJson() const {
    return QJsonObject{{"hooks", hooks_.size()}};
}

}  // namespace app
