#pragma once
// RTL debug cockpit (P2 gap V6):
// dockable-layout hierarchy tree, source pane, message pane, and browse mode selector.
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QListWidget;
class QPlainTextEdit;
class QTreeWidget;

namespace app {

class RtlDebugCockpitWidget : public QWidget {
    Q_OBJECT
public:
    explicit RtlDebugCockpitWidget(QWidget* parent = nullptr);
    void setHierarchy(const QStringList& instances);
    // Loads Verilog/SV source, extracts modules/instances, and runs live verilator/iverilog lint diagnostics.
    bool loadVerilogFile(const QString& path);
    // Loads VCD signal hierarchy via flow/vcd.h.
    bool loadVcdFile(const QString& vcdPath);
    void setSource(const QString& code);
    void addMessage(const QString& msg);
    void setSchemaMode(const QString& mode);
    QString schemaMode() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {900, 520}; }

private:
    QComboBox* modeCombo_ = nullptr;
    QTreeWidget* hier_ = nullptr;
    QPlainTextEdit* source_ = nullptr;
    QListWidget* messages_ = nullptr;
};

}  // namespace app
