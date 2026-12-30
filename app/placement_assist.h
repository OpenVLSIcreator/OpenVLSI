#pragma once
// Placement Assistant forms from the layout window (P2 gap L17):
// Pin Placement, Placement Style, Placer target density, and orientation/spacing options.
#include <QJsonObject>
#include <QString>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;

namespace app {

struct PlacementAssistConfig {
    QString pinEdge = QStringLiteral("auto");
    QString style = QStringLiteral("standard");
    double targetDensity = 0.6;
    bool showOrientation = true;
    double spacingUm = 0.5;
    QJsonObject toJson() const;
};

class PlacementAssistWidget : public QWidget {
    Q_OBJECT
public:
    explicit PlacementAssistWidget(QWidget* parent = nullptr);
    void setConfig(const PlacementAssistConfig& cfg);
    bool saveConfigJson(const QString& path) const;
    bool loadConfigJson(const QString& path);
    bool exportOpenRoadTcl(const QString& path) const;
    PlacementAssistConfig config() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {460, 280}; }

signals:
    void applyRequested(const app::PlacementAssistConfig& cfg);

private:
    QComboBox* pinEdge_ = nullptr;
    QComboBox* style_ = nullptr;
    QDoubleSpinBox* density_ = nullptr;
    QCheckBox* orient_ = nullptr;
    QDoubleSpinBox* spacing_ = nullptr;
};

}  // namespace app
