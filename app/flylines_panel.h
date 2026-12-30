#pragma once
// Flylines overlay model and toggle panel (P2 gap L3):
// net connections, path analyzer, data flow, register tracing, and clock trunk planning.
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QString>
#include <QWidget>

class QCheckBox;
class QLabel;

namespace app {

enum class FlylineKind { NetConnection, PathAnalyzer, DataFlow, RegisterTrace, ClockTrunk };

struct FlylineEdge {
    FlylineKind kind = FlylineKind::NetConnection;
    QString source;
    QString target;
    QPointF fromUm;
    QPointF toUm;
    QString label;
};

struct FlylineFilter {
    bool netConnections = true;
    bool pathAnalyzer = false;
    bool dataFlow = false;
    bool registerTrace = false;
    bool clockTrunk = false;
    QString selectedObject;  // empty = show all
};

QList<FlylineEdge> filterFlylines(const QList<FlylineEdge>& edges, const FlylineFilter& filter);

class FlylinesPanel : public QWidget {
    Q_OBJECT
public:
    explicit FlylinesPanel(QWidget* parent = nullptr);

    void setEdges(const QList<FlylineEdge>& edges);
    bool saveEdgesJson(const QString& path) const;
    bool loadEdgesJson(const QString& path);
    void setSelectedObject(const QString& obj);
    void setEnabled(FlylineKind kind, bool on);
    QList<FlylineEdge> visibleEdges() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {460, 260}; }

signals:
    void visibleEdgesChanged(const QList<app::FlylineEdge>& edges);

private:
    void updateSummary();

    QList<FlylineEdge> edges_;
    FlylineFilter filter_;
    QCheckBox* netBox_ = nullptr;
    QCheckBox* pathBox_ = nullptr;
    QCheckBox* flowBox_ = nullptr;
    QCheckBox* regBox_ = nullptr;
    QCheckBox* clkBox_ = nullptr;
    QLabel* summary_ = nullptr;
};

}  // namespace app
