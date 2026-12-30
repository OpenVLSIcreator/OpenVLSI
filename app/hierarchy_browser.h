#pragma once
// Hierarchy Browser + name-based browser & topological pin constraints (P2 gap L5).
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLineEdit;
class QTableWidget;
class QTreeWidget;

namespace app {

struct HierNode {
    QString path;
    QString moduleName;
    int cellCount = 0;
};

struct PinConstraintRow {
    QString pinName;
    QString side;   // "north" | "south" | "east" | "west"
    QString layer;
    int order = 0;
};

class HierarchyBrowserWidget : public QWidget {
    Q_OBJECT
public:
    explicit HierarchyBrowserWidget(QWidget* parent = nullptr);
    void setData(const QList<HierNode>& nodes, const QList<PinConstraintRow>& pins = {});
    // Builds hierarchy directly from Verilog module/instance declarations in a file.
    bool loadVerilogFile(const QString& path);
    // Saves/loads pin constraints as JSON array.
    bool exportPinsCsv(const QString& path) const;
    void setNameFilter(const QString& text);
    int visibleNodeCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {760, 440}; }

signals:
    void objectSelected(const QString& path);

private:
    void refill();
    QList<HierNode> nodes_;
    QList<PinConstraintRow> pins_;
    QLineEdit* filter_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QTableWidget* pinTable_ = nullptr;
};

}  // namespace app
