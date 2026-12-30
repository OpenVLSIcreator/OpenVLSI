#pragma once
// Layout Visual Modes panel (P2 gap L2):
// cell slack, clock tree, scan chain, hierarchy, RP groups, and net connections coloring modes.
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QLabel;

namespace app {

enum class VisualModeKind { None, CellSlack, ClockTree, ScanChain, Hierarchy, RpGroups, NetConnections };

QString visualModeName(VisualModeKind mode);
bool parseVisualMode(const QString& name, VisualModeKind* out);
QStringList visualModeLegend(VisualModeKind mode);

class VisualModesPanel : public QWidget {
    Q_OBJECT
public:
    explicit VisualModesPanel(QWidget* parent = nullptr);
    void setMode(VisualModeKind mode);
    // Persists and reloads active visual mode selection cleanly.
    bool saveModeJson(const QString& path) const;
    bool loadModeJson(const QString& path);
    VisualModeKind mode() const { return mode_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {420, 180}; }

signals:
    void modeChanged(app::VisualModeKind mode);

private:
    VisualModeKind mode_ = VisualModeKind::None;
    QComboBox* combo_ = nullptr;
    QLabel* legend_ = nullptr;
};

}  // namespace app
