#pragma once
// Verification plan (vPlan) & trend tracking panel (P3 gap V10).
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTreeWidget;

namespace app {

struct VplanSection {
    QString name;
    double gradePct = 0.0;
    int unreachableItems = 0;
};

class VplanWidget : public QWidget {
    Q_OBJECT
public:
    explicit VplanWidget(QWidget* parent = nullptr);
    void setSections(const QList<VplanSection>& sections);
    // Loads real Verilator coverage.dat files via flow::readCoverage and computes hit % + unreachable counts by kind.
    bool loadCoverageFiles(const QStringList& datPaths);
    double averageGradePct() const;
    int totalUnreachable() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {660, 320}; }

private:
    QList<VplanSection> sections_;
    QLabel* summary_ = nullptr;
    QTreeWidget* tree_ = nullptr;
};

}  // namespace app
