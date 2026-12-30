#pragma once
// Verification management cockpit (P3 gap V9):
// regression sessions table, pass/fail summary, and triage status.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct RegressionSession {
    QString name;
    int passed = 0;
    int failed = 0;
    QString status;
};

class VerifManagerWidget : public QWidget {
    Q_OBJECT
public:
    explicit VerifManagerWidget(QWidget* parent = nullptr);
    void setSessions(const QList<RegressionSession>& sessions);
    bool savePlanJson(const QString& path) const;
    bool loadPlanJson(const QString& path);
    // Runs a command (e.g. ctest or shell script) and appends/updates a RegressionSession parsed from stdout.
    bool runSession(const QString& name, const QString& program, const QStringList& args,
                    const QString& workDir = {}, int timeoutMs = 15000);
    double overallPassPct() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {700, 320}; }

private:
    QList<RegressionSession> sessions_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
