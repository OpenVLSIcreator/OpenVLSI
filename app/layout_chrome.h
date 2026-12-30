#pragma once
// Layout canvas chrome bar & read-only tool strip (P2 gap L15):
// live status banner (X/Y, selection count, dX/dY, Dist, command name, step counter),
// prompt line, L/M/R mouse action legend, and edit-icon hiding in read-only mode.
#include <QJsonObject>
#include <QPointF>
#include <QString>
#include <QWidget>

class QLabel;
class QToolBar;

namespace app {

struct LayoutChromeState {
    double cursorX = 0.0;
    double cursorY = 0.0;
    double originX = 0.0;
    double originY = 0.0;
    int selectionCount = 0;
    QString commandName = QStringLiteral("select");
    int step = 0;
    QString prompt = QStringLiteral("Click to select");
    QString leftAction = QStringLiteral("Select");
    QString midAction = QStringLiteral("Pan");
    QString rightAction = QStringLiteral("Menu");
    bool readOnly = false;
};

class LayoutChromeWidget : public QWidget {
    Q_OBJECT
public:
    explicit LayoutChromeWidget(QWidget* parent = nullptr);

    void updateState(const LayoutChromeState& state);
    void setReadOnly(bool ro);
    bool isReadOnly() const { return state_.readOnly; }
    int visibleEditButtonCount() const;
    QString bannerText() const;
    QString legendText() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {760, 120}; }

private:
    void apply();

    LayoutChromeState state_;
    QToolBar* editStrip_ = nullptr;
    QList<QAction*> editActions_;
    QLabel* banner_ = nullptr;
    QLabel* prompt_ = nullptr;
    QLabel* legend_ = nullptr;
};

}  // namespace app
