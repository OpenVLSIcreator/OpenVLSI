#pragma once
// Signal-integrity and waveform-aware delay calculation view (P3 gap T14).
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QCheckBox;
class QTableWidget;

namespace app {

struct SiDelayRow {
    QString netName;
    double nldmDelayPs = 0.0;
    double ccsDelayPs = 0.0;
    double crosstalkDeltaPs = 0.0;
};

class SiDelayPanel : public QWidget {
    Q_OBJECT
public:
    explicit SiDelayPanel(QWidget* parent = nullptr);
    void setRows(const QList<SiDelayRow>& rows);
    bool loadSpef(const QString& spefPath, double driverOhm = 500.0);
    void setEwmEnabled(bool on);
    bool ewmEnabled() const;
    double worstEffectiveDelayPs() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {680, 320}; }

private:
    void refill();
    QList<SiDelayRow> rows_;
    QCheckBox* ewmBox_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
