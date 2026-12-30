#pragma once
// Hierarchical schematic bus alias expander (P2 gap C12):
// expands named signal bundles like "axi_bus = clk, rst_n, data[3:0]" deterministically.
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QWidget>

class QTableWidget;

namespace app {

QStringList expandBusMember(const QString& expr);
QStringList expandBusAlias(const QString& aliasName, const QMap<QString, QString>& aliases, QString* error = nullptr);

class BusAliasPanel : public QWidget {
    Q_OBJECT
public:
    explicit BusAliasPanel(QWidget* parent = nullptr);
    void setAliases(const QMap<QString, QString>& aliases);
    bool saveAliasesJson(const QString& path) const;
    bool loadAliasesJson(const QString& path);
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {640, 320}; }

private:
    QMap<QString, QString> aliases_;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
