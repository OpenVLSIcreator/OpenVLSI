#pragma once
// Manual ECO buffer insertion panel (P2 gap T7):
// picks a buffer cell from library suggestions, validates placement against keep-out zones,
// and emits ECO insertion commands.
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QLineEdit;
class QDoubleSpinBox;
class QLabel;

namespace app {

struct EcoBufferRequest {
    QString cellName;
    QString targetNet;
    QPointF atUm;
    bool legal = true;
    QString reason;
};

EcoBufferRequest checkEcoPlacement(const QString& cellName, const QString& targetNet,
                                   QPointF atUm, const QList<QRectF>& keepouts);

class EcoBufferWidget : public QWidget {
    Q_OBJECT
public:
    explicit EcoBufferWidget(QWidget* parent = nullptr);
    void setLibraryBuffers(const QStringList& cells);
    // Loads buffer cell candidates from a Liberty (.lib) file matching cell_footprint/buf or name prefix.
    bool loadBuffersFromLiberty(const QString& path);
    // Exports neutral OpenROAD insert_buffer ECO Tcl commands for validated placements.
    bool exportEcoTcl(const QString& path, const QString& instName = QStringLiteral("u_eco_buf")) const;
    void setKeepouts(const QList<QRectF>& keepouts);
    EcoBufferRequest validateSelection(const QString& targetNet, QPointF atUm);
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {520, 260}; }

signals:
    void insertRequested(const app::EcoBufferRequest& req);

private:
    QList<QRectF> keepouts_;
    EcoBufferRequest last_;
    QLineEdit* net_ = nullptr;
    QComboBox* cellCombo_ = nullptr;
    QDoubleSpinBox* xSpin_ = nullptr;
    QDoubleSpinBox* ySpin_ = nullptr;
    QLabel* status_ = nullptr;
};

}  // namespace app
