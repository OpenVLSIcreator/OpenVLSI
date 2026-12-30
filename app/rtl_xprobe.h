#pragma once
// RTL cross-probing hub (P2 gap L6):
// links hierarchy, schematic, layout, source window, and CLI symbols to canonical {file, line, symbol}.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;

namespace app {

struct RtlSourceLink {
    QString symbol;
    QString file;
    int line = 1;
    QString domain;  // "hierarchy" | "schematic" | "layout" | "source" | "cli"
};

class RtlCrossProbeHub : public QWidget {
    Q_OBJECT
public:
    explicit RtlCrossProbeHub(QWidget* parent = nullptr);
    void registerLink(const RtlSourceLink& link);
    // Indexes Verilog/SystemVerilog modules, wires, regs, and instances under rootDir into cross-probe links.
    int indexVerilogDir(const QString& rootDir);
    bool saveLinksJson(const QString& path) const;
    bool loadLinksJson(const QString& path);
    bool probe(const QString& symbol, RtlSourceLink* out = nullptr);
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {560, 320}; }

signals:
    void jumped(const QString& symbol, const QString& file, int line);

private:
    QList<RtlSourceLink> links_;
    QString lastSymbol_;
    QLineEdit* input_ = nullptr;
    QLabel* status_ = nullptr;
    QListWidget* list_ = nullptr;
};

}  // namespace app
