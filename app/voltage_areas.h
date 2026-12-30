#pragma once
// Voltage areas / power domains in layout (P2 gap L12):
// rectilinear area bounds merging, stacking order table, and overlap detection.
#include <QJsonObject>
#include <QList>
#include <QRectF>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct VoltageArea {
    QString domainName;
    QList<QRectF> rects;
    int stackOrder = 0;
};

QRectF mergedVoltageBounds(const VoltageArea& area);
int countVoltageAreaOverlaps(const QList<VoltageArea>& areas);

class VoltageAreasWidget : public QWidget {
    Q_OBJECT
public:
    explicit VoltageAreasWidget(QWidget* parent = nullptr);
    void setAreas(const QList<VoltageArea>& areas);
    bool saveAreasJson(const QString& path) const;
    bool loadAreasJson(const QString& path);
    // Exports neutral OpenROAD create_voltage_area Tcl commands.
    bool exportOpenRoadTcl(const QString& path) const;
    int overlapCount() const { return overlaps_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {680, 340}; }

private:
    QList<VoltageArea> areas_;
    int overlaps_ = 0;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
