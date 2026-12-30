#pragma once
// Scan/DFT visualization panel (P2 gap V5):
// full-scan chains (scan_in -> flops -> scan_out), cell model list, and compression ratio summary.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct ScanChainSpec {
    QString name;
    QString scanIn;
    QString scanOut;
    QStringList flops;
    int externalChannels = 1;
};

class ScanDftViewWidget : public QWidget {
    Q_OBJECT
public:
    explicit ScanDftViewWidget(QWidget* parent = nullptr);
    void setChains(const QList<ScanChainSpec>& chains);
    // Parses an IEEE/OpenROAD DEF SCANCHAINS section (+ START, + FLOATING/ORDERED, + STOP).
    bool loadScanDefFile(const QString& defPath);
    int totalFlops() const;
    double compressionRatio() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {700, 340}; }

private:
    QList<ScanChainSpec> chains_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
