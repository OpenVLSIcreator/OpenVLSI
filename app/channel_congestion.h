#pragma once
// What-if channel congestion and hierarchy push/pop explorer (P2 gap L4):
// computes immediate HPWL wirelength and per-channel congestion density deltas as blocks move,
// plus hierarchy stack navigation (push into block / pop back to parent).
#include <QJsonObject>
#include <QList>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct FloorplanBlock {
    QString name;
    QRectF rect;  // um
};

struct BlockNet {
    QString name;
    QStringList blocks;
};

struct CongestionSummary {
    double hpwlUm = 0.0;
    double maxChannelUtil = 0.0;
    int congestedChannels = 0;

    QJsonObject toJson() const;
};

CongestionSummary estimateChannelCongestion(const QList<FloorplanBlock>& blocks, const QList<BlockNet>& nets,
                                            double channelCapacity = 2.0);

class ChannelCongestionWidget : public QWidget {
    Q_OBJECT
public:
    explicit ChannelCongestionWidget(QWidget* parent = nullptr);

    void setScene(const QList<FloorplanBlock>& blocks, const QList<BlockNet>& nets, double channelCapacity = 2.0);
    bool saveSceneJson(const QString& path) const;
    bool loadSceneJson(const QString& path);
    bool moveBlock(const QString& name, double dx, double dy);
    void pushHierarchy(const QString& blockName);
    bool popHierarchy();
    QString currentScope() const;
    CongestionSummary summary() const { return summary_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {700, 380}; }

private:
    void refresh();

    QList<FloorplanBlock> blocks_;
    QList<BlockNet> nets_;
    double capacity_ = 2.0;
    QStringList hierStack_{QStringLiteral("top")};
    CongestionSummary summary_;
    QLabel* scopeLabel_ = nullptr;
    QLabel* metricLabel_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
