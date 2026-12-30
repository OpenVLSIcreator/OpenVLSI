#pragma once
// Power-intent diagram widget (P2 gap U2):
// paints nested domain rectangles, supply ports/nets as wires, color-by-power-domain, and exports SVG.
#include "app/power_intent.h"

#include <QJsonObject>
#include <QString>
#include <QWidget>

namespace app {

class PowerDiagramWidget : public QWidget {
    Q_OBJECT
public:
    explicit PowerDiagramWidget(QWidget* parent = nullptr);
    void setModel(const PowerIntentModel& model);
    bool loadUpfFile(const QString& path);
    bool exportSvg(const QString& path, QString* error = nullptr) const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {720, 380}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void renderToPainter(QPainter& p, const QSize& size) const;
    PowerIntentModel model_;
};

}  // namespace app
