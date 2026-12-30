#pragma once
// Custom schematic / analog assist panel (P3 gap C8):
// live ERC warning list, net highlight picker, and schematic-to-schematic diff summary.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QListWidget;

namespace app {

class AnalogAssistPanel : public QWidget {
    Q_OBJECT
public:
    explicit AnalogAssistPanel(QWidget* parent = nullptr);
    void setLiveWarnings(const QStringList& warnings);
    void setSchematicDiff(const QStringList& added, const QStringList& removed);
    // Runs real SPICE netlist ERC (floating nodes, shorted supplies, duplicate elements, missing models, zero R/C).
    bool runSpiceErc(const QString& spiceText);
    // Diffs element lines between two SPICE netlists and populates [+SCH]/[-SCH] items.
    void diffNetlists(const QString& oldSpice, const QString& newSpice);
    int warningCount() const;
    int diffCount() const { return diffCount_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {600, 320}; }

private:
    int diffCount_ = 0;
    QListWidget* list_ = nullptr;
};

}  // namespace app
