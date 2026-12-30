#pragma once
// Path delay profile widget (P2 gap T9):
// breaks a timing path into cell vs net delay fractions and renders a stacked bar profile.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

namespace app {

struct DelayStage {
    QString label;
    double cellDelayNs = 0.0;
    double netDelayNs = 0.0;
};

struct DelayProfileStats {
    double totalCellNs = 0.0;
    double totalNetNs = 0.0;
    double totalNs = 0.0;
    double netSharePct = 0.0;
};

DelayProfileStats summarizeDelayProfile(const QList<DelayStage>& stages);

class PathDelayProfileWidget : public QWidget {
    Q_OBJECT
public:
    explicit PathDelayProfileWidget(QWidget* parent = nullptr);
    void setStages(const QList<DelayStage>& stages);
    // Loads CSV (label,cellDelayNs,netDelayNs) or JSON array of DelayStage.
    bool loadProfileFile(const QString& path);
    bool exportCsv(const QString& path) const;
    DelayProfileStats stats() const { return stats_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {640, 260}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QList<DelayStage> stages_;
    DelayProfileStats stats_;
};

}  // namespace app
