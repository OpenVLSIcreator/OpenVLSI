#pragma once
// Task / Design Assistant checklist panel (P2 gap F9):
// guided step checklist with status ticks, progress counter, and command launch hook.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QListWidget;

namespace app {

struct AssistantStep {
    QString id;
    QString title;
    QString command;
    QString description;
    bool done = false;
};

class DesignAssistantWidget : public QWidget {
    Q_OBJECT
public:
    explicit DesignAssistantWidget(QWidget* parent = nullptr);
    void setSteps(const QList<AssistantStep>& steps);
    bool saveChecklistJson(const QString& path) const;
    bool loadChecklistJson(const QString& path);
    bool markDone(const QString& id, bool done = true);
    int completedCount() const;
    int totalCount() const { return steps_.size(); }
    void launchStep(const QString& id);
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {460, 420}; }

signals:
    void stepLaunched(const QString& id, const QString& command);

private:
    void refill();
    QList<AssistantStep> steps_;
    QLabel* progress_ = nullptr;
    QListWidget* list_ = nullptr;
};

}  // namespace app
