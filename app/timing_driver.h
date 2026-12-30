#pragma once
// Timing Analysis Driver path table window (P2 gap T10):
// Slack, Startpoint, Endpoint, Path Group, End Stage, Clock Skew columns with group filter & worst-N limit.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QComboBox;
class QSpinBox;
class QTableWidget;

namespace app {

struct TimingDriverPath {
    double slackNs = 0.0;
    QString startpoint;
    QString endpoint;
    QString pathGroup;
    QString endStage;
    double clockSkewNs = 0.0;
};

class TimingDriverWidget : public QWidget {
    Q_OBJECT
public:
    explicit TimingDriverWidget(QWidget* parent = nullptr);

    void setPaths(const QList<TimingDriverPath>& paths);
    // Loads CSV (slackNs,startpoint,endpoint,pathGroup,endStage,clockSkewNs) or OpenSTA text report paths.
    bool loadPathsFile(const QString& path);
    bool exportCsv(const QString& path) const;
    void setGroupFilter(const QString& group);
    void setMaxPaths(int maxPaths);
    int visibleRowCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {880, 440}; }

signals:
    void pathSelected(const QString& startpoint, const QString& endpoint);

private:
    void refill();
    QList<TimingDriverPath> paths_;
    QString groupFilter_;
    int maxPaths_ = 50;
    QComboBox* groupCombo_ = nullptr;
    QSpinBox* maxSpin_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
