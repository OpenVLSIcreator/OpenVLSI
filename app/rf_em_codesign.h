#pragma once
// RF / high-speed / EM co-design setup & Touchstone/S-parameter budget panel (P3 gap C4).
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <QWidget>
#include <complex>

class QDoubleSpinBox;
class QLabel;
class QLineEdit;

namespace app {

struct TouchstoneSummary {
    bool valid = false;
    int ports = 0;
    double refOhm = 50.0;
    QString freqUnit;
    QString paramType;   // S, Y, Z, H, G
    QString format;      // DB, MA, RI
    QVector<double> freqsGhz;
    QVector<QVector<std::complex<double>>> sMatrixFirst;  // first frequency sample
    QString error;
};

// Lightweight Touchstone v1 (.sNp) header + matrix parser.
TouchstoneSummary parseTouchstoneFile(const QString& path);

class RfEmCodesignWidget : public QWidget {
    Q_OBJECT
public:
    explicit RfEmCodesignWidget(QWidget* parent = nullptr);
    void setParams(const QString& netlist, double fStartGhz, double fStopGhz, int ports);
    bool loadTouchstone(const QString& path);
    // Exports an AWS Palace FEM driven-frequency configuration JSON for full-wave EM simulation.
    bool exportPalaceConfigJson(const QString& path, const QString& meshFile, int order = 2) const;
    // Runs `palace` if installed on PATH; fails closed with diagnostic message otherwise.
    bool runPalace(const QString& configPath, QString* output = nullptr, int timeoutMs = 60000);
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {520, 260}; }

private:
    QLineEdit* touchstone_ = nullptr;
    QDoubleSpinBox* fStart_ = nullptr;
    QDoubleSpinBox* fStop_ = nullptr;
    QDoubleSpinBox* ports_ = nullptr;
    QLabel* summary_ = nullptr;
    TouchstoneSummary loaded_;
};

}  // namespace app
