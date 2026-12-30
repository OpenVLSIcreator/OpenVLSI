#pragma once
// A chip's pads, set by hand: which pad each pin gets (from its schematic), and which side of the die each stands on (in its layout).
#include "app/session.h"

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>

class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QTableWidget;

namespace app {

// The pads of a schematic's pins: a row a pin, its pad chosen from what the process has
class PadsForPins : public QDialog {
    Q_OBJECT
public:
    PadsForPins(const QJsonObject& plan, QWidget* parent = nullptr);  // schematic_pads_add's, with plan true
    QJsonObject kinds() const;  // pin -> pad cell, those changed from the plan's

private:
    QTableWidget* table_;
    std::vector<std::pair<QString, QString>> planned_;  // pin, cell
};

// The ring: four lists around the die, each pad dragged where it goes
class PadRingDialog : public QDialog {
    Q_OBJECT
public:
    PadRingDialog(const QJsonObject& plan, QWidget* parent = nullptr);  // layout_pads_plan's, or a kit's example
    QJsonObject ring() const;  // die, south, east, north, west: as layout_pad_ring takes them
    void setRun(std::function<QString(const QJsonObject&)> run) { run_ = std::move(run); }

private:
    void look();  // what fits, said
    double padUm_, edgeUm_;
    QDoubleSpinBox *width_, *height_;
    QListWidget* side_[4];  // south, east, north, west
    QLabel *room_, *problem_;
    std::function<QString(const QJsonObject&)> run_;
};

}  // namespace app
