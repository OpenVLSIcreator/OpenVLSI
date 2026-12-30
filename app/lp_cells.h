#pragma once
// Low-power cell kit catalog (P2 gap L13):
// level shifters, isolation cells, retention flops, always-on buffers, and power switches (zero hardcoded PDK names).
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QComboBox;
class QTableWidget;

namespace app {

struct LowPowerCellEntry {
    QString name;
    QString role;    // "level_shifter" | "isolation" | "retention" | "always_on" | "power_switch"
    QString domain;
    QString pinList;
};

class LowPowerCellsWidget : public QWidget {
    Q_OBJECT
public:
    explicit LowPowerCellsWidget(QWidget* parent = nullptr);
    void setCells(const QList<LowPowerCellEntry>& cells);
    // Loads Liberty (.lib) cells classifying level_shifter/isolation/retention/always_on/power_switch by Liberty attributes.
    bool loadLibertyFile(const QString& path);
    bool saveCatalogJson(const QString& path) const;
    void setRoleFilter(const QString& role);
    int visibleCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {660, 340}; }

private:
    void refill();
    QList<LowPowerCellEntry> cells_;
    QString roleFilter_;
    QComboBox* roleCombo_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
