#pragma once
// Schematic DRC violation / fault overlay panel (P2 gap L8):
// Show-named / Show-block filtering, hide-buffers toggle, and net expansion cone helpers.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QCheckBox;
class QLineEdit;
class QListWidget;

namespace app {

struct SchematicFault {
    QString name;
    QString block;
    QString net;
    QString kind;  // "drc" | "fault" | "buffer"
    QString message;
};

QList<SchematicFault> filterSchematicFaults(const QList<SchematicFault>& faults,
                                              const QString& namedFilter,
                                              const QString& blockFilter,
                                              bool hideBuffers,
                                              const QStringList& expandNets);

class FaultOverlayPanel : public QWidget {
    Q_OBJECT
public:
    explicit FaultOverlayPanel(QWidget* parent = nullptr);

    void setFaults(const QList<SchematicFault>& faults);
    bool loadFaultsFile(const QString& path);
    bool exportCsv(const QString& path) const;
    void setNamedFilter(const QString& name);
    void setBlockFilter(const QString& block);
    void setHideBuffers(bool hide);
    void expandFromNets(const QStringList& nets);
    QList<SchematicFault> visibleFaults() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {580, 380}; }

private:
    void refill();

    QList<SchematicFault> faults_;
    QStringList expandedNets_;
    QLineEdit* nameEdit_ = nullptr;
    QLineEdit* blockEdit_ = nullptr;
    QCheckBox* hideBufBox_ = nullptr;
    QListWidget* list_ = nullptr;
};

}  // namespace app
