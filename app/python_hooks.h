#pragma once
// Python-first API & automation hook registry (P3 gap C7).
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QTableWidget;

namespace app {

struct AutomationHook {
    QString name;
    QString pythonSnippet;
    QString trigger;  // "manual" | "post_sim" | "post_drc" | "post_route"
};

class PythonHooksPanel : public QWidget {
    Q_OBJECT
public:
    explicit PythonHooksPanel(QWidget* parent = nullptr);
    void setHooks(const QList<AutomationHook>& hooks);
    // Persistent JSON registry for automation hooks.
    bool saveHooksJson(const QString& path) const;
    bool loadHooksJson(const QString& path);
    // Executes a named hook in live python3, passing contextJson on stdin; fails closed on timeout or non-zero exit.
    QJsonObject executeHook(const QString& name, const QJsonObject& contextJson, int timeoutMs = 10000) const;
    QString snippetFor(const QString& name) const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {660, 300}; }

private:
    QList<AutomationHook> hooks_;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
