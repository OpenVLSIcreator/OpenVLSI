#pragma once
// Interactive 2.5D / 3D Layout Stackup, Cross-Section MoM E-Field/Parasitics,
// 2.5D/3D Packaging (Interposer/HBM/TSV), and Gmsh+Palace Full-Wave EM Bridge.
#include "layout/field.h"
#include "layout/tech.h"
#include "oadb/oadb.h"

#include <QColor>
#include <QJsonObject>
#include <QString>
#include <QWidget>

#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSlider;
class QSpinBox;
class QTableWidget;
class QTabWidget;

namespace app {

struct Box3D {
    QString label;
    QString layerName;
    int metalIndex = 0;       // -1 = substrate/poly/via, 0..N = metal level
    bool isVia = false;
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;  // um
    double z0 = 0.0, z1 = 0.0;                      // um
    double sheetOhm = 0.08;
    QColor color;
};

struct CutSliceResult {
    double cutCoordUm = 0.0;
    bool cutAlongX = true;   // true: Y = cutCoordUm (X-Z section); false: X = cutCoordUm (Y-Z section)
    std::vector<layout::Bar> bars;
    std::vector<QString> barLabels;
    std::vector<double> barSheetOhm;
    std::vector<QColor> barColors;
    layout::CrossSectionField field;
    QString error;
};

// Pure geometry / extraction / EM export helpers (unit-testable without GUI interaction)
std::vector<Box3D> buildPreset3DLayout(int presetIndex);
std::vector<Box3D> extrudeCellView3D(oadb::Workspace& ws,
                                     const std::string& lib,
                                     const std::string& cell,
                                     const std::string& view,
                                     const layout::Tech* tech = nullptr);
CutSliceResult sliceAndSolveCrossSection(const std::vector<Box3D>& boxes,
                                         double cutFrac01,
                                         bool cutAlongX,
                                         double epsR,
                                         int excitedBar = 0);
bool exportLayout3DEmBundle(const std::vector<Box3D>& boxes,
                            const QString& geoPath,
                            const QString& palaceJsonPath,
                            double epsR = 3.9,
                            double fStartGhz = 1.0,
                            double fStopGhz = 40.0);

class Layout3DWidget : public QWidget {
    Q_OBJECT
public:
    explicit Layout3DWidget(QWidget* parent = nullptr);

    void loadPreset(int presetIndex);   // 0=M1-M3 Crossing, 1=Spiral Inductor, 2=MOM Fringe Cap, 3=Diff Microstrip
    void loadBoxes(const std::vector<Box3D>& boxes, const QString& title, double epsR = 3.9);
    bool loadFromWorkspace(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view);

    void setTab(int tabIndex);          // 0=3D Stackup, 1=A-A' E-Field/Parasitics, 2=2.5D/3D HBM Packaging, 3=EM Export
    void setExplode(double frac01);     // 0.0 .. 1.0
    void setCutPosition(double frac01); // 0.0 .. 1.0
    void setExcitedBar(int idx);
    void setPackageMode(int mode);      // 0=Flip-Chip BGA, 1=2.5D HBM Interposer, 2=3D HBM TSV Stack, 3=3D Hybrid Bond

    bool exportEmToDir(const QString& outDir, QString* geoOut = nullptr, QString* jsonOut = nullptr) const;
    bool runPalaceEm(const QString& outDir, QString* outputLog = nullptr, QString* touchstoneOut = nullptr, int timeoutMs = 60000);
    void sendCurrentParasiticsToSi(double wireLengthUm = 1000.0);
    const CutSliceResult& lastCut() const { return cut_; }
    QJsonObject stateJson() const;

signals:
    void stateChanged();
    void requestActiveLayout();
    void sendParasiticsToSi(double capFf, double resOhm, double crosstalkPct, const QString& sourceLabel);
    void touchstoneReady(const QString& s2pPath);

private:
    void recomputeCut();
    void rebuildParasiticTable();

    std::vector<Box3D> boxes_;
    QString sourceTitle_;
    double epsR_ = 3.9;
    double yawDeg_ = 36.0;
    double pitchDeg_ = 28.0;
    double zoom_ = 1.0;
    double explode_ = 0.25;
    double zScale_ = 1.6;
    double cutFrac_ = 0.50;
    bool cutAlongX_ = true;
    bool showCutPlane_ = true;
    int excitedBar_ = 0;
    int presetIndex_ = 0;
    int pkgMode_ = 1;       // default: 2.5D HBM on Silicon Interposer
    bool pkgCutOpen_ = true;
    double pkgExplode_ = 0.25;
    CutSliceResult cut_;

    QTabWidget* tabs_ = nullptr;
    QComboBox* presetBox_ = nullptr;
    QSlider* explodeSlider_ = nullptr;
    QSlider* cutSlider_ = nullptr;
    QSpinBox* excitedSpin_ = nullptr;
    QDoubleSpinBox* epsSpin_ = nullptr;
    QDoubleSpinBox* siLenSpin_ = nullptr;
    QCheckBox* cutPlaneCheck_ = nullptr;
    QLabel* summaryLabel_ = nullptr;

    QWidget* stackCanvas_ = nullptr;
    QWidget* fieldCanvas_ = nullptr;
    QTableWidget* capTable_ = nullptr;
    QWidget* pkgCanvas_ = nullptr;
    QComboBox* pkgModeBox_ = nullptr;
    QSlider* pkgExplodeSlider_ = nullptr;
    QCheckBox* pkgCutCheck_ = nullptr;
    QLabel* emStatusLabel_ = nullptr;
};

}  // namespace app
