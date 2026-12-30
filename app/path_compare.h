#pragma once
// Recalculated vs normal path comparison (P2 gap T6):
// side-by-side stage-by-stage comparison of GBA (normal) vs PBA (recalculated) timing paths,
// delta slack computation, worst-delta stage highlighting, and compact table widget.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct CompareStage {
    QString pin;
    double normalDelayNs = 0.0;
    double recalcDelayNs = 0.0;
    double deltaNs() const { return recalcDelayNs - normalDelayNs; }
};

class PathCompareWidget : public QWidget {
    Q_OBJECT
public:
    explicit PathCompareWidget(QWidget* parent = nullptr);

    void setComparison(const QString& pathName, double normalSlackNs, double recalcSlackNs,
                       const QList<CompareStage>& stages);
    // Loads CSV (pin,normalDelayNs,recalcDelayNs) or JSON {path,normalSlackNs,recalcSlackNs,stages:[...]}.
    bool loadComparisonFile(const QString& path);
    bool exportCsv(const QString& path) const;
    double slackDeltaNs() const { return recalcSlack_ - normalSlack_; }
    int worstDeltaRow() const { return worstRow_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {760, 420}; }

private:
    QString pathName_;
    double normalSlack_ = 0.0;
    double recalcSlack_ = 0.0;
    int worstRow_ = -1;
    QList<CompareStage> stages_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
