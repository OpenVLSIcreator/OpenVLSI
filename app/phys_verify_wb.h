#pragma once
// Physical verification workbench summary (P2 gap C1):
// aggregates DRC, LVS, connectivity/device extraction, multi-patterning, and antenna runs with fail-closed gates.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct PhysVerifyCheck {
    QString kind;      // "drc" | "lvs" | "extraction" | "mpt" | "antenna"
    QString status;    // "clean" | "violations" | "pending"
    int count = 0;
    QString reportPath;
};

class PhysVerifyWorkbench : public QWidget {
    Q_OBJECT
public:
    explicit PhysVerifyWorkbench(QWidget* parent = nullptr);
    void setChecks(const QList<PhysVerifyCheck>& checks);
    bool loadReports(const QString& drcPath, const QString& lvsPath);
    bool allClean() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {700, 320}; }

private:
    QList<PhysVerifyCheck> checks_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
