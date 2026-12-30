#include "app/layout_3d_view.h"

#include "layout/flatten.h"
#include "layout/pcell_ext.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTabWidget>
#include <QTextStream>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace app {

namespace {

constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;

QColor defaultMetalColor(int metalIndex, bool isVia) {
    if (isVia) return QColor("#f5d76e");
    static const std::array<const char*, 7> kCols = {
        "#5b9bd5", "#e07a5f", "#52b788", "#c77dff", "#f4a261", "#4cc9f0", "#f72585"
    };
    if (metalIndex < 0) return QColor("#8f7ae6");
    return QColor(kCols[static_cast<size_t>(metalIndex) % kCols.size()]);
}

QColor heatColor(double t) {
    t = std::clamp(t, 0.0, 1.0);
    // Dark navy -> cyan -> yellow -> bright red
    if (t < 0.33) {
        const double u = t / 0.33;
        return QColor(int(18 + u * 22), int(28 + u * 160), int(56 + u * 175));
    }
    if (t < 0.66) {
        const double u = (t - 0.33) / 0.33;
        return QColor(int(40 + u * 205), int(188 + u * 35), int(231 - u * 170));
    }
    const double u = (t - 0.66) / 0.34;
    return QColor(int(245 + u * 10), int(223 - u * 165), int(61 - u * 25));
}

struct Vec3 { double x, y, z; };

// Project 3D point (centered at origin) onto 2D screen + depth key
std::pair<QPointF, double> projectIso(const Vec3& v, double yawDeg, double pitchDeg, double scale, const QPointF& center) {
    const double cy = std::cos(yawDeg * kDeg2Rad), sy = std::sin(yawDeg * kDeg2Rad);
    const double cp = std::cos(pitchDeg * kDeg2Rad), sp = std::sin(pitchDeg * kDeg2Rad);
    const double xr =  cy * v.x + sy * v.y;
    const double yr = -sy * v.x + cy * v.y;
    const double zr = v.z;
    const double sx = xr;
    const double sy2 = yr * sp - zr * cp;
    const double depth = yr * cp + zr * sp;
    return {QPointF(center.x() + sx * scale, center.y() + sy2 * scale), depth};
}

void drawBox3D(QPainter& p,
               const Box3D& b,
               const Vec3& mid,
               double yawDeg,
               double pitchDeg,
               double scale,
               double zScale,
               double explode,
               const QPointF& center,
               int alpha = 215) {
    const double zOff = explode * (b.metalIndex + 1) * 1.1;
    const double x0 = b.x0 - mid.x, x1 = b.x1 - mid.x;
    const double y0 = b.y0 - mid.y, y1 = b.y1 - mid.y;
    const double z0 = (b.z0 + zOff) * zScale - mid.z;
    const double z1 = (b.z1 + zOff) * zScale - mid.z;

    const std::array<Vec3, 8> c = {{
        {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
        {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}
    }};
    std::array<QPointF, 8> pt;
    for (int i = 0; i < 8; ++i) pt[i] = projectIso(c[i], yawDeg, pitchDeg, scale, center).first;

    auto drawFace = [&](int i0, int i1, int i2, int i3, double shade) {
        QPolygonF poly;
        poly << pt[i0] << pt[i1] << pt[i2] << pt[i3];
        QColor fc = b.color;
        fc = QColor(std::clamp(int(fc.red() * shade), 0, 255),
                    std::clamp(int(fc.green() * shade), 0, 255),
                    std::clamp(int(fc.blue() * shade), 0, 255), alpha);
        p.setBrush(fc);
        p.setPen(QPen(fc.darker(150), 0.8));
        p.drawPolygon(poly);
    };

    // Draw visible side faces and top face
    drawFace(0, 1, 5, 4, 0.72);
    drawFace(1, 2, 6, 5, 0.84);
    drawFace(2, 3, 7, 6, 0.65);
    drawFace(3, 0, 4, 7, 0.78);
    drawFace(4, 5, 6, 7, 1.05);  // top face brightest
}

class Stack3DCanvas : public QWidget {
public:
    Stack3DCanvas(const std::vector<Box3D>& boxes,
                  double& yaw, double& pitch, double& zoom,
                  const double& explode, const double& zScale,
                  const double& cutFrac, const bool& cutAlongX, const bool& showCut,
                  QWidget* parent = nullptr)
        : QWidget(parent), boxes_(boxes), yaw_(yaw), pitch_(pitch), zoom_(zoom),
          explode_(explode), zScale_(zScale), cutFrac_(cutFrac), cutAlongX_(cutAlongX), showCut_(showCut) {
        setMinimumSize(480, 320);
        setMouseTracking(true);
    }

protected:
    void mousePressEvent(QMouseEvent* e) override { lastPos_ = e->position(); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) {
            const QPointF d = e->position() - lastPos_;
            lastPos_ = e->position();
            yaw_ = std::fmod(yaw_ + d.x() * 0.5, 360.0);
            pitch_ = std::clamp(pitch_ + d.y() * 0.4, 8.0, 82.0);
            update();
        }
    }
    void wheelEvent(QWheelEvent* e) override {
        const double factor = e->angleDelta().y() > 0 ? 1.12 : 0.89;
        zoom_ = std::clamp(zoom_ * factor, 0.35, 5.0);
        update();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(6, 6, -6, -6);
        p.fillRect(r, QColor("#101520"));
        p.setPen(QColor("#2c374e"));
        p.drawRoundedRect(r, 8, 8);

        if (boxes_.empty()) return;

        double x0 = boxes_[0].x0, x1 = boxes_[0].x1, y0 = boxes_[0].y0, y1 = boxes_[0].y1, z1 = boxes_[0].z1;
        for (const auto& b : boxes_) {
            x0 = std::min(x0, b.x0); x1 = std::max(x1, b.x1);
            y0 = std::min(y0, b.y0); y1 = std::max(y1, b.y1);
            z1 = std::max(z1, b.z1);
        }
        const double span = std::max({x1 - x0, y1 - y0, z1 * zScale_, 1.0});
        const double scale = (std::min(r.width(), r.height()) * 0.52 / span) * zoom_;
        const Vec3 mid{(x0 + x1) * 0.5, (y0 + y1) * 0.5, z1 * zScale_ * 0.35};
        const QPointF center = r.center() + QPointF(0, 14);

        // Draw silicon substrate base plane (z = 0)
        Box3D sub{"Substrate", "Substrate", -2, false, x0 - span * 0.08, y0 - span * 0.08,
                  x1 + span * 0.08, y1 + span * 0.08, -0.4, 0.0, 0.0, QColor("#253347")};
        drawBox3D(p, sub, mid, yaw_, pitch_, scale, zScale_, 0.0, center, 230);

        // Depth-sort all 3D metal/via boxes (back-to-front + bottom-to-top)
        std::vector<size_t> order(boxes_.size());
        for (size_t i = 0; i < boxes_.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t ia, size_t ib) {
            const auto& a = boxes_[ia];
            const auto& b = boxes_[ib];
            const double za = (a.z0 + a.z1) * 0.5 + explode_ * (a.metalIndex + 1) * 1.1;
            const double zb = (b.z0 + b.z1) * 0.5 + explode_ * (b.metalIndex + 1) * 1.1;
            if (std::abs(za - zb) > 0.05) return za < zb;
            const double da = projectIso({(a.x0 + a.x1) * 0.5 - mid.x, (a.y0 + a.y1) * 0.5 - mid.y, za * zScale_ - mid.z},
                                         yaw_, pitch_, scale, center).second;
            const double db = projectIso({(b.x0 + b.x1) * 0.5 - mid.x, (b.y0 + b.y1) * 0.5 - mid.y, zb * zScale_ - mid.z},
                                         yaw_, pitch_, scale, center).second;
            return da > db;
        });

        for (size_t idx : order)
            drawBox3D(p, boxes_[idx], mid, yaw_, pitch_, scale, zScale_, explode_, center);

        // Optional translucent A-A' cross-section cut plane
        if (showCut_) {
            const double zTop = (z1 + explode_ * 5.0 + 1.0) * zScale_ - mid.z;
            const double zBot = -mid.z;
            std::array<Vec3, 4> plane;
            if (cutAlongX_) {
                const double yc = y0 + cutFrac_ * (y1 - y0) - mid.y;
                plane = {{{x0 - mid.x, yc, zBot}, {x1 - mid.x, yc, zBot}, {x1 - mid.x, yc, zTop}, {x0 - mid.x, yc, zTop}}};
            } else {
                const double xc = x0 + cutFrac_ * (x1 - x0) - mid.x;
                plane = {{{xc, y0 - mid.y, zBot}, {xc, y1 - mid.y, zBot}, {xc, y1 - mid.y, zTop}, {xc, y0 - mid.y, zTop}}};
            }
            QPolygonF poly;
            for (const auto& v : plane) poly << projectIso(v, yaw_, pitch_, scale, center).first;
            p.setBrush(QColor(0, 229, 255, 42));
            p.setPen(QPen(QColor("#00e5ff"), 1.6, Qt::DashLine));
            p.drawPolygon(poly);
        }

        p.setPen(QColor("#cbd8eb"));
        p.drawText(QRectF(r.left() + 12, r.top() + 8, r.width() - 24, 20),
                   QString("2.5D / 3D Layout Stackup (%1 shapes)  |  Drag to orbit, scroll to zoom  |  Yaw=%2 deg Pitch=%3 deg")
                       .arg(boxes_.size()).arg(int(yaw_)).arg(int(pitch_)));
    }

private:
    const std::vector<Box3D>& boxes_;
    double& yaw_;
    double& pitch_;
    double& zoom_;
    const double& explode_;
    const double& zScale_;
    const double& cutFrac_;
    const bool& cutAlongX_;
    const bool& showCut_;
    QPointF lastPos_;
};

class FieldSectionCanvas : public QWidget {
public:
    explicit FieldSectionCanvas(const CutSliceResult& cut, QWidget* parent = nullptr)
        : QWidget(parent), cut_(cut) {
        setMinimumSize(460, 270);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(6, 6, -6, -6);
        p.fillRect(r, QColor("#101520"));
        p.setPen(QColor("#2c374e"));
        p.drawRoundedRect(r, 8, 8);

        const QRectF plot = r.adjusted(46, 30, -68, -32);
        if (!cut_.error.isEmpty() || cut_.bars.empty() || cut_.field.nx == 0) {
            p.setPen(QColor("#ff9f5a"));
            p.drawText(plot, Qt::AlignCenter, cut_.error.isEmpty() ? "Move A-A' cut slider to intersect conductors" : cut_.error);
            return;
        }

        const auto& f = cut_.field;
        const double cw = plot.width() / std::max(1, f.nx - 1);
        const double ch = plot.height() / std::max(1, f.nz - 1);
        const double maxE = std::max(1e-6, f.maxEMag);

        // 1. Real 2D MoM |E(x,z)| heatmap
        for (int iz = 0; iz < f.nz - 1; ++iz) {
            for (int ix = 0; ix < f.nx - 1; ++ix) {
                const size_t idx = static_cast<size_t>(iz) * static_cast<size_t>(f.nx) + static_cast<size_t>(ix);
                const double norm = std::sqrt(std::clamp(f.eMag[idx] / maxE, 0.0, 1.0));
                const QRectF cell(plot.left() + ix * cw,
                                  plot.bottom() - (iz + 1) * ch,
                                  cw + 0.8, ch + 0.8);
                p.fillRect(cell, heatColor(norm));
            }
        }

        // 2. E-field direction arrows sampled on coarse grid
        p.setPen(QPen(QColor(255, 255, 255, 130), 1.0));
        for (int iz = 2; iz < f.nz - 2; iz += 4) {
            for (int ix = 2; ix < f.nx - 2; ix += 4) {
                const size_t idx = static_cast<size_t>(iz) * static_cast<size_t>(f.nx) + static_cast<size_t>(ix);
                const double em = f.eMag[idx];
                if (em < maxE * 0.04) continue;
                const double ux = f.ex[idx] / em;
                const double uz = f.ez[idx] / em;
                const double sx = plot.left() + ix * cw;
                const double sy = plot.bottom() - iz * ch;
                p.drawLine(QPointF(sx - ux * 4.5, sy + uz * 4.5), QPointF(sx + ux * 4.5, sy - uz * 4.5));
            }
        }

        // 3. Draw conductor cross-sections with collision-free legible badges
        auto mapPt = [&](double x, double z) -> QPointF {
            const double u = (x - f.xMin) / std::max(1e-6, f.xMax - f.xMin);
            const double v = (z - f.zMin) / std::max(1e-6, f.zMax - f.zMin);
            return QPointF(plot.left() + u * plot.width(), plot.bottom() - v * plot.height());
        };
        QList<QRectF> placedLabels;
        QFont lf = p.font();
        lf.setPointSizeF(std::max(8.0, lf.pointSizeF() - 2.0));
        p.setFont(lf);
        for (size_t i = 0; i < cut_.bars.size(); ++i) {
            const auto& b = cut_.bars[i];
            const QPointF p0 = mapPt(b.left, b.top);
            const QPointF p1 = mapPt(b.right, b.bottom);
            const QRectF br(p0, p1);
            const bool excited = (static_cast<int>(i) == f.excitedBar);
            p.fillRect(br, cut_.barColors[i]);
            p.setPen(QPen(excited ? QColor("#ffffff") : QColor("#0e131c"), excited ? 2.2 : 1.1));
            p.drawRect(br);
            const QString lbl = cut_.barLabels[i].left(14);
            const double lw = std::max(46.0, p.fontMetrics().horizontalAdvance(lbl) + 8.0);
            QRectF lbox(br.center().x() - lw * 0.5, br.top() - 16.0, lw, 14.0);
            if (lbox.top() < plot.top() + 2.0) lbox.moveTop(br.bottom() + 2.0);
            if (lbox.left() < plot.left() + 2.0) lbox.moveLeft(plot.left() + 2.0);
            if (lbox.right() > plot.right() - 2.0) lbox.moveRight(plot.right() - 2.0);
            bool collides = false;
            for (const auto& prev : placedLabels) {
                if (prev.adjusted(-2, -1, 2, 1).intersects(lbox)) { collides = true; break; }
            }
            if (!collides || excited) {
                p.fillRect(lbox, QColor(14, 19, 29, 215));
                p.setPen(excited ? QColor("#ffe066") : QColor("#e6edf8"));
                p.drawText(lbox, Qt::AlignCenter, lbl);
                placedLabels.append(lbox);
            }
        }

        // 4. Vertical |E| Color-Bar Legend on right
        const QRectF cbar(plot.right() + 10, plot.top() + 4, 12, plot.height() - 8);
        for (int py = 0; py < static_cast<int>(cbar.height()); ++py) {
            const double norm = 1.0 - double(py) / std::max(1.0, cbar.height() - 1.0);
            p.fillRect(QRectF(cbar.left(), cbar.top() + py, cbar.width(), 1.5), heatColor(norm));
        }
        p.setPen(QColor("#3c4b68"));
        p.drawRect(cbar);
        p.setPen(QColor("#9aa8bf"));
        p.drawText(QRectF(cbar.right() + 4, cbar.top() - 2, 44, 14), Qt::AlignLeft, QString("%1").arg(f.maxEMag, 0, 'f', 2));
        p.drawText(QRectF(cbar.right() + 4, cbar.center().y() - 7, 44, 14), Qt::AlignLeft, "V/um");
        p.drawText(QRectF(cbar.right() + 4, cbar.bottom() - 12, 44, 14), Qt::AlignLeft, "0.0");

        // Substrate ground plane bar at z = 0
        p.fillRect(QRectF(plot.left(), plot.bottom(), plot.width(), 8), QColor("#475b78"));
        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(r.left() + 12, r.top() + 6, r.width() - 24, 20),
                   QString("Cross-Section A-A' (%1=%2 um)  |  2D MoM |E| Field (Excited=%3 @ 1V, Max |E|=%4 V/um)")
                       .arg(cut_.cutAlongX ? "Y" : "X").arg(cut_.cutCoordUm, 0, 'f', 2)
                       .arg(cut_.barLabels[static_cast<size_t>(f.excitedBar)])
                       .arg(f.maxEMag, 0, 'f', 2));
        p.drawText(QRectF(plot.left(), plot.bottom() + 10, plot.width(), 18), Qt::AlignCenter,
                   QString("Ground Plane (z = 0 um)   |   Width: %1 .. %2 um   |   Height: 0 .. %3 um")
                       .arg(f.xMin, 0, 'f', 1).arg(f.xMax, 0, 'f', 1).arg(f.zMax, 0, 'f', 1));
    }

private:
    const CutSliceResult& cut_;
};

class Packaging3DCanvas : public QWidget {
public:
    Packaging3DCanvas(const int& mode, const bool& cutOpen, const double& explode, QWidget* parent = nullptr)
        : QWidget(parent), mode_(mode), cutOpen_(cutOpen), explode_(explode) {
        setMinimumSize(460, 290);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(6, 6, -6, -6);
        p.fillRect(r, QColor("#101520"));
        p.setPen(QColor("#2c374e"));
        p.drawRoundedRect(r, 8, 8);

        std::vector<Box3D> parts;
        const double ex = explode_ * 1.4;
        // Package substrate + solder balls
        parts.push_back({"Package Substrate", "PkgSub", 0, false, -9, -7, 9, 7, 0.0, 1.0, 0.0, QColor("#2d6a4f")});
        for (double bx : {-6.5, -3.5, 0.0, 3.5, 6.5})
            parts.push_back({"C4 Bump", "C4", 1, true, bx - 0.4, -4.0, bx + 0.4, -3.2, 1.0, 1.5, 0.0, QColor("#d9e2ec")});

        if (mode_ == 0) {
            // Flip-Chip BGA
            parts.push_back({"Logic SoC Die", "Die", 2, false, -5.5, -4.5, 5.5, 4.5, 1.6, 2.8, 0.0, QColor("#5b9bd5")});
            parts.push_back({"Heat Spreader", "IHS", 3, false, -8.0, -6.0, 8.0, 6.0, 3.0, 3.8, 0.0, QColor("#8d99ae")});
        } else if (mode_ == 1) {
            // 2.5D Silicon Interposer + Logic SoC + 2x 4-Hi HBM Stacks + TSVs
            parts.push_back({"Silicon Interposer (RDL)", "Interposer", 2, false, -8.0, -6.0, 8.0, 6.0, 1.5, 2.2, 0.0, QColor("#457b9d")});
            parts.push_back({"Logic SoC Die", "SoC", 3, false, -3.2, -4.0, 3.2, 4.0, 2.4, 3.5, 0.0, QColor("#4cc9f0")});
            for (int side : {-1, 1}) {
                const double hx0 = side < 0 ? -7.4 : 4.0;
                const double hx1 = side < 0 ? -4.0 : 7.4;
                parts.push_back({"HBM Base Die", "HBM_Base", 3, false, hx0, -3.6, hx1, 3.6, 2.3, 2.7, 0.0, QColor("#e07a5f")});
                for (int hi = 0; hi < 4; ++hi) {
                    const double z = 2.8 + hi * 0.55;
                    parts.push_back({"HBM DRAM Die", "HBM", 4 + hi, false, hx0, -3.4, hx1, 3.4, z, z + 0.42, 0.0, QColor("#f4a261")});
                }
                // Copper TSV pillars
                for (double ty : {-2.0, 0.0, 2.0})
                    parts.push_back({"TSV Copper", "TSV", 4, true, (hx0 + hx1) * 0.5 - 0.18, ty - 0.18,
                                     (hx0 + hx1) * 0.5 + 0.18, ty + 0.18, 1.5, 4.8, 0.0, QColor("#f5d76e")});
            }
        } else if (mode_ == 2) {
            // 3D HBM 8-Hi TSV Stack
            parts.push_back({"HBM Base Logic Die", "Base", 2, false, -4.5, -4.5, 4.5, 4.5, 1.5, 2.1, 0.0, QColor("#e07a5f")});
            for (int hi = 0; hi < 6; ++hi) {
                const double z = 2.2 + hi * 0.52;
                parts.push_back({"DRAM Tier", "DRAM", 3 + hi, false, -4.2, -4.2, 4.2, 4.2, z, z + 0.38, 0.0, QColor("#f4a261")});
            }
            for (double tx : {-2.4, 0.0, 2.4})
                parts.push_back({"Cu TSV", "TSV", 5, true, tx - 0.22, -0.22, tx + 0.22, 0.22, 1.5, 5.2, 0.0, QColor("#f5d76e")});
        } else {
            // 3D Face-to-Face Cu-Cu Hybrid Bonding (Bottom Compute + Top SRAM/Cache Die)
            parts.push_back({"Bottom Logic Die (CPU/NPU)", "Die0", 2, false, -5.5, -4.5, 5.5, 4.5, 1.5, 2.7, 0.0, QColor("#5b9bd5")});
            for (double bx = -4.0; bx <= 4.0; bx += 1.6)
                parts.push_back({"Cu-Cu Hybrid Bond Pad", "Bond", 3, true, bx - 0.25, -0.25, bx + 0.25, 0.25, 2.75, 3.05, 0.0, QColor("#ffbe0b")});
            parts.push_back({"Top 3D V-Cache / SRAM Die", "Die1", 4, false, -5.0, -4.0, 5.0, 4.0, 3.1, 4.2, 0.0, QColor("#c77dff")});
        }

        const double scale = std::min(r.width(), r.height()) * 0.042;
        const Vec3 mid{0.0, 0.0, 2.5};
        const QPointF center = r.center() + QPointF(0, 22);
        for (auto part : parts) {
            if (cutOpen_ && part.y1 > 0.2 && !part.isVia) part.y1 = 0.2;
            drawBox3D(p, part, mid, 34.0, 26.0, scale, 1.25, ex, center, 215);
        }

        static const std::array<const char*, 4> kTitles = {
            "Flip-Chip BGA Package (Logic SoC + C4 Bumps + IHS)",
            "2.5D CoWoS-Style Silicon Interposer (SoC + Dual 4-Hi HBM + Cu TSVs)",
            "3D HBM High-Bandwidth Memory Stack (Base Die + Stacked DRAM + TSVs)",
            "3D Face-to-Face Cu-Cu Hybrid Bonding (Logic Die + 3D Cache Die)"
        };
        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(r.left() + 12, r.top() + 8, r.width() - 24, 20),
                   QString("%1  |  %2").arg(kTitles[std::clamp(mode_, 0, 3)], cutOpen_ ? "Cut-Open Section" : "Whole Assembly"));
    }

private:
    const int& mode_;
    const bool& cutOpen_;
    const double& explode_;
};

}  // namespace

// ── Pure Geometry, Slicing, and 3D EM Export Implementations ──

std::vector<Box3D> buildPreset3DLayout(int presetIndex) {
    std::vector<Box3D> out;
    if (presetIndex == 1) {
        // Planar spiral inductor (uses real layout::spiralInductorCell PCell!)
        layout::SpiralInductorSpec sp;
        sp.turns = 3;
        sp.innerRadiusDbu = 12000;
        sp.traceWidthDbu = 2500;
        sp.traceSpaceDbu = 2000;
        const auto ind = layout::spiralInductorCell(sp);
        for (size_t i = 0; i < ind.layout.shapes.size(); ++i) {
            const auto& sh = ind.layout.shapes[i];
            if (sh.points.size() < 4) continue;
            int64_t x0 = sh.points[0].x, x1 = x0, y0 = sh.points[0].y, y1 = y0;
            for (const auto& pt : sh.points) {
                x0 = std::min(x0, pt.x); x1 = std::max(x1, pt.x);
                y0 = std::min(y0, pt.y); y1 = std::max(y1, pt.y);
            }
            const bool isTop = (sh.layer == sp.topLayer);
            const bool isUnder = (sh.layer == sp.underpassLayer);
            const double z0 = isTop ? 4.2 : (isUnder ? 2.6 : 3.4);
            const double z1 = isTop ? 5.6 : (isUnder ? 3.4 : 4.2);
            const int mIdx = isTop ? 4 : (isUnder ? 2 : 3);
            out.push_back({QString("IND_%1").arg(i), isTop ? "TopMetal" : (isUnder ? "Underpass" : "Via"),
                           mIdx, !isTop && !isUnder,
                           x0 * 1e-3, y0 * 1e-3, x1 * 1e-3, y1 * 1e-3, z0, z1, isTop ? 0.015 : 0.05,
                           defaultMetalColor(mIdx, !isTop && !isUnder)});
        }
        return out;
    }
    if (presetIndex == 2) {
        // Interdigitated MOM fringe capacitor (uses real layout::momFringeCapCell PCell!)
        layout::MomCapSpec mc;
        mc.fingers = 8;
        mc.fingerWidthDbu = 400;
        mc.fingerSpaceDbu = 400;
        mc.fingerLenDbu = 8000;
        const auto cap = layout::momFringeCapCell(mc);
        for (size_t i = 0; i < cap.layout.shapes.size(); ++i) {
            const auto& sh = cap.layout.shapes[i];
            if (sh.points.size() < 4) continue;
            int64_t x0 = sh.points[0].x, x1 = x0, y0 = sh.points[0].y, y1 = y0;
            for (const auto& pt : sh.points) {
                x0 = std::min(x0, pt.x); x1 = std::max(x1, pt.x);
                y0 = std::min(y0, pt.y); y1 = std::max(y1, pt.y);
            }
            const int netParity = static_cast<int>(i % 2);
            out.push_back({QString("MOM_%1").arg(i), netParity ? "M3_N" : "M3_P", 2, false,
                           x0 * 1e-3, y0 * 1e-3, x1 * 1e-3, y1 * 1e-3, 2.2, 3.0, 0.06,
                           netParity ? QColor("#e07a5f") : QColor("#4cc9f0")});
        }
        return out;
    }
    if (presetIndex == 3) {
        // Coupled Differential Microstrip Pair over Ground Shield (Signal Integrity / EM)
        out.push_back({"Shield_M1", "M1", 0, false, 0.0, 0.0, 12.0, 14.0, 0.8, 1.15, 0.09, QColor("#5b9bd5")});
        out.push_back({"Diff_P", "M4", 3, false, 3.2, 0.0, 4.8, 14.0, 3.4, 4.25, 0.03, QColor("#4cc9f0")});
        out.push_back({"Diff_N", "M4", 3, false, 6.2, 0.0, 7.8, 14.0, 3.4, 4.25, 0.03, QColor("#ff7b6b")});
        out.push_back({"Guard_L", "M4", 3, false, 0.8, 0.0, 1.8, 14.0, 3.4, 4.25, 0.03, QColor("#52b788")});
        out.push_back({"Guard_R", "M4", 3, false, 9.2, 0.0, 10.2, 14.0, 3.4, 4.25, 0.03, QColor("#52b788")});
        return out;
    }

    // Default Preset 0: Multi-layer M1-M3 Crossing Interconnect Bus + Vias (SKY130/SG13G2-like Z-stack)
    out.push_back({"M1_GND",  "M1", 0, false, 0.0, 0.0, 10.0, 1.2, 0.90, 1.26, 0.12, defaultMetalColor(0, false)});
    out.push_back({"M1_SIGA", "M1", 0, false, 0.0, 2.2, 10.0, 3.4, 0.90, 1.26, 0.12, defaultMetalColor(0, false)});
    out.push_back({"M1_VDD",  "M1", 0, false, 0.0, 4.6, 10.0, 5.8, 0.90, 1.26, 0.12, defaultMetalColor(0, false)});
    out.push_back({"VIA1_A",  "V1", 0, true,  4.4, 2.5, 5.0,  3.1, 1.26, 1.95, 2.50, defaultMetalColor(0, true)});
    out.push_back({"M2_CLK",  "M2", 1, false, 1.6, 0.0, 2.8,  6.2, 1.95, 2.35, 0.09, defaultMetalColor(1, false)});
    out.push_back({"M2_SIGA", "M2", 1, false, 4.1, 0.0, 5.3,  6.2, 1.95, 2.35, 0.09, defaultMetalColor(1, false)});
    out.push_back({"M2_BUS",  "M2", 1, false, 6.8, 0.0, 8.0,  6.2, 1.95, 2.35, 0.09, defaultMetalColor(1, false)});
    out.push_back({"VIA2_A",  "V2", 1, true,  4.4, 4.8, 5.0,  5.4, 2.35, 3.05, 1.80, defaultMetalColor(1, true)});
    out.push_back({"M3_PWR",  "M3", 2, false, 0.0, 4.2, 10.0, 6.0, 3.05, 3.90, 0.04, defaultMetalColor(2, false)});
    return out;
}

std::vector<Box3D> extrudeCellView3D(oadb::Workspace& ws,
                                     const std::string& lib,
                                     const std::string& cell,
                                     const std::string& view,
                                     const layout::Tech* tech) {
    std::vector<Box3D> out;
    layout::Hierarchy hier(ws, lib, cell, view);
    const layout::Flat flat = hier.flatten();
    const double umPerDbu = tech ? (tech->metersPerDbu * 1e6) : (hier.metersPerDbu() * 1e6);

    // Map layerKey -> (z0, z1, metalIndex, isVia, ohms, name, color)
    struct LayerZ { double z0, z1; int mIdx; bool isVia; double ohms; QString name; QColor col; };
    std::map<layout::LayerKey, LayerZ> zmap;
    if (tech) {
        for (size_t i = 0; i < tech->metals.size(); ++i) {
            const auto& m = tech->metals[i];
            const double z0 = m.height > 0.0 ? m.height : (0.9 + double(i) * 1.0);
            const double th = m.thickness > 0.0 ? m.thickness : 0.4;
            zmap[m.layer] = {z0, z0 + th, static_cast<int>(i), false, m.ohms > 0.0 ? m.ohms : 0.08,
                             QString::fromStdString(m.name), defaultMetalColor(static_cast<int>(i), false)};
        }
        for (const auto& v : tech->vias) {
            double z0 = 1.3, z1 = 1.9;
            if (v.lower >= 0 && v.lower < static_cast<int>(tech->metals.size()) &&
                v.upper >= 0 && v.upper < static_cast<int>(tech->metals.size())) {
                const auto& ml = tech->metals[static_cast<size_t>(v.lower)];
                const auto& mu = tech->metals[static_cast<size_t>(v.upper)];
                const double lo0 = ml.height > 0.0 ? ml.height : (0.9 + double(v.lower) * 1.0);
                const double loTh = ml.thickness > 0.0 ? ml.thickness : 0.4;
                const double up0 = mu.height > 0.0 ? mu.height : (0.9 + double(v.upper) * 1.0);
                z0 = lo0 + loTh;
                z1 = std::max(z0 + 0.15, up0);
            }
            zmap[v.cutLayer] = {z0, z1, std::max(0, v.lower), true, v.ohms > 0.0 ? v.ohms : 2.0,
                                QString::fromStdString(v.name), defaultMetalColor(v.lower, true)};
        }
    }

    int autoLayerOrd = 0;
    std::map<layout::LayerKey, LayerZ> resolved;
    for (const auto& fl : flat.layers) {
        auto it = zmap.find(fl.key);
        if (it == zmap.end()) {
            for (const auto& [k, v] : zmap) {
                if (k.first == fl.key.first) { it = zmap.find(k); break; }
            }
        }
        if (it != zmap.end()) resolved[fl.key] = it->second;
        else {
            QString lname = QString("L%1/%2").arg(fl.key.first).arg(fl.key.second);
            if (tech) {
                for (const auto& lyr : tech->layers) {
                    if ((lyr.layer == fl.key.first && lyr.datatype == fl.key.second) || lyr.layer == fl.key.first) {
                        lname = QString::fromStdString(lyr.name);
                        break;
                    }
                }
            }
            const double z0 = 0.5 + autoLayerOrd * 0.65;
            resolved[fl.key] = {z0, z0 + 0.35, autoLayerOrd, false, 0.08,
                                lname,
                                defaultMetalColor(autoLayerOrd, false)};
            ++autoLayerOrd;
        }
    }
    for (size_t si = 0; si < flat.shapes.size() && out.size() < 4000; ++si) {
        const auto& sh = flat.shapes[si];
        if (sh.layer >= flat.layers.size()) continue;
        if (flat.layers[sh.layer].key.first == 189) continue;  // skip prBoundary outline sheet
        const auto& lz = resolved[flat.layers[sh.layer].key];
        const double x0 = (flat.originX + sh.x0) * umPerDbu;
        const double y0 = (flat.originY + sh.y0) * umPerDbu;
        const double x1 = (flat.originX + sh.x1) * umPerDbu;
        const double y1 = (flat.originY + sh.y1) * umPerDbu;
        if (x1 <= x0 || y1 <= y0) continue;
        out.push_back({QString("%1_%2").arg(lz.name).arg(si), lz.name, lz.mIdx, lz.isVia,
                       x0, y0, x1, y1, lz.z0, lz.z1, lz.ohms, lz.col});
    }
    return out;
}

CutSliceResult sliceAndSolveCrossSection(const std::vector<Box3D>& boxes,
                                         double cutFrac01,
                                         bool cutAlongX,
                                         double epsR,
                                         int excitedBar) {
    CutSliceResult res;
    res.cutAlongX = cutAlongX;
    if (boxes.empty()) {
        res.error = "No 3D shapes loaded";
        return res;
    }
    double lo = cutAlongX ? boxes[0].y0 : boxes[0].x0;
    double hi = cutAlongX ? boxes[0].y1 : boxes[0].x1;
    for (const auto& b : boxes) {
        lo = std::min(lo, cutAlongX ? b.y0 : b.x0);
        hi = std::max(hi, cutAlongX ? b.y1 : b.x1);
    }
    res.cutCoordUm = lo + std::clamp(cutFrac01, 0.0, 1.0) * (hi - lo);

    for (const auto& b : boxes) {
        if (b.isVia || b.z0 <= 0.0 || b.z1 <= b.z0) continue;
        const double a0 = cutAlongX ? b.y0 : b.x0;
        const double a1 = cutAlongX ? b.y1 : b.x1;
        if (res.cutCoordUm < a0 || res.cutCoordUm > a1) continue;
        const double left = cutAlongX ? b.x0 : b.y0;
        const double right = cutAlongX ? b.x1 : b.y1;
        if (right <= left) continue;
        // Skip overlapping bar duplicates to keep MoM nonsingular
        bool overlaps = false;
        for (const auto& ex : res.bars) {
            if (!(right <= ex.left + 1e-4 || left >= ex.right - 1e-4 || b.z1 <= ex.bottom + 1e-4 || b.z0 >= ex.top - 1e-4)) {
                overlaps = true;
                break;
            }
        }
        if (overlaps) continue;
        res.bars.push_back({left, right, b.z0, b.z1});
        res.barLabels.push_back(b.label);
        res.barSheetOhm.push_back(b.sheetOhm);
        res.barColors.push_back(b.color);
        if (res.bars.size() >= 12) break;  // keep interactive MoM solve < 5 ms
    }
    if (res.bars.empty()) {
        res.error = "Cut plane intersects 0 metal conductors; move A-A' slider";
        return res;
    }
    try {
        res.field = layout::solveCrossSectionField(res.bars, epsR, excitedBar, 48, 32);
    } catch (const std::exception& e) {
        res.error = QString::fromUtf8(e.what());
    }
    return res;
}

bool exportLayout3DEmBundle(const std::vector<Box3D>& boxes,
                            const QString& geoPath,
                            const QString& palaceJsonPath,
                            double epsR,
                            double fStartGhz,
                            double fStopGhz) {
    if (boxes.empty() || !(fStopGhz > fStartGhz)) return false;
    double x0 = boxes[0].x0, x1 = boxes[0].x1, y0 = boxes[0].y0, y1 = boxes[0].y1, z1 = boxes[0].z1;
    for (const auto& b : boxes) {
        x0 = std::min(x0, b.x0); x1 = std::max(x1, b.x1);
        y0 = std::min(y0, b.y0); y1 = std::max(y1, b.y1);
        z1 = std::max(z1, b.z1);
    }
    const double pad = std::max(2.0, std::max(x1 - x0, y1 - y0) * 0.25);

    QFile gf(geoPath);
    if (!gf.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QTextStream gs(&gf);
    gs << "// Generated by OpenVLSI 2.5D/3D Layout & EM Visualizer (units: um)\n"
       << "SetFactory(\"OpenCASCADE\");\n"
       << QString("Box(1) = {%1, %2, 0.0, %3, %4, %5}; // Dielectric domain (eps_r=%6)\n")
              .arg(x0 - pad).arg(y0 - pad).arg((x1 - x0) + 2 * pad).arg((y1 - y0) + 2 * pad).arg(z1 + pad).arg(epsR);
    int vid = 2;
    for (const auto& b : boxes) {
        gs << QString("Box(%1) = {%2, %3, %4, %5, %6, %7}; // %8 (%9)\n")
                  .arg(vid++).arg(b.x0).arg(b.y0).arg(b.z0)
                  .arg(b.x1 - b.x0).arg(b.y1 - b.y0).arg(b.z1 - b.z0)
                  .arg(b.label, b.layerName);
    }
    gs << "Physical Volume(\"Dielectric\", 1) = {1};\n"
       << "Mesh.CharacteristicLengthMax = " << std::max(0.5, (x1 - x0) * 0.15) << ";\n";
    gf.close();

    const QJsonObject cfg{
        {"Problem", QJsonObject{
            {"Type", "Driven"}, {"Verbose", 2}, {"Output", "palace_layout_em"},
            {"OutputFormats", QJsonObject{{"Paraview", true}}}
        }},
        {"Model", QJsonObject{{"Mesh", QFileInfo(geoPath).completeBaseName() + ".msh"}, {"L0", 1e-6}}},
        {"Domains", QJsonObject{
            {"Materials", QJsonArray{
                QJsonObject{{"Attributes", QJsonArray{1}}, {"Permeability", 1.0}, {"Permittivity", epsR}}
            }}
        }},
        {"Boundaries", QJsonObject{
            {"PEC", QJsonObject{{"Attributes", QJsonArray{2}}}},
            {"LumpedPort", QJsonArray{
                QJsonObject{{"Index", 1}, {"Attributes", QJsonArray{3}}, {"R", 50.0}, {"Direction", "+Z"}, {"Excitation", 1}},
                QJsonObject{{"Index", 2}, {"Attributes", QJsonArray{4}}, {"R", 50.0}, {"Direction", "+Z"}, {"Excitation", 2}}
            }}
        }},
        {"Solver", QJsonObject{
            {"Order", 2}, {"Device", "CPU"},
            {"Driven", QJsonObject{{"MinFreq", fStartGhz}, {"MaxFreq", fStopGhz}, {"FreqStep", (fStopGhz - fStartGhz) / 10.0}, {"SaveStep", 1}}},
            {"Linear", QJsonObject{{"Type", "Default"}, {"KSPType", "GMRES"}, {"Tol", 1e-8}, {"MaxIts", 100}}}
        }}
    };
    QFile pf(palaceJsonPath);
    if (!pf.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    pf.write(QJsonDocument(cfg).toJson(QJsonDocument::Indented));
    return true;
}

// ── Main Interactive 2.5D / 3D Layout Widget ──

Layout3DWidget::Layout3DWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("2.5D and 3D Layout, Parasitics, and EM Visualizer"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    // Top control bar
    auto* top = new QHBoxLayout;
    presetBox_ = new QComboBox(this);
    presetBox_->addItems({
        "M1-M3 Crossing Bus + Vias",
        "Planar Spiral Inductor PCell (RF EM)",
        "Interdigitated MOM Fringe Capacitor",
        "Coupled Differential Microstrip + Guard"
    });
    explodeSlider_ = new QSlider(Qt::Horizontal, this);
    explodeSlider_->setRange(0, 100);
    explodeSlider_->setValue(int(explode_ * 100));
    cutSlider_ = new QSlider(Qt::Horizontal, this);
    cutSlider_->setRange(0, 100);
    cutSlider_->setValue(int(cutFrac_ * 100));
    epsSpin_ = new QDoubleSpinBox(this);
    epsSpin_->setRange(1.0, 25.0);
    epsSpin_->setSingleStep(0.1);
    epsSpin_->setValue(epsR_);
    excitedSpin_ = new QSpinBox(this);
    excitedSpin_->setRange(0, 11);
    excitedSpin_->setValue(0);
    cutPlaneCheck_ = new QCheckBox("Show A-A'", this);
    cutPlaneCheck_->setChecked(true);

    auto* activeBtn = new QPushButton("Load Active Layout", this);
    activeBtn->setProperty("api", "ui_layout_3d");
    connect(activeBtn, &QPushButton::clicked, this, [this] { emit requestActiveLayout(); });

    top->addWidget(new QLabel("Structure:"));
    top->addWidget(presetBox_);
    top->addWidget(activeBtn);
    top->addWidget(new QLabel("Explode:"));
    top->addWidget(explodeSlider_, 1);
    top->addWidget(new QLabel("Cut A-A':"));
    top->addWidget(cutSlider_, 1);
    top->addWidget(new QLabel("eps_r:"));
    top->addWidget(epsSpin_);
    top->addWidget(new QLabel("Drive#:"));
    top->addWidget(excitedSpin_);
    top->addWidget(cutPlaneCheck_);
    root->addLayout(top);

    summaryLabel_ = new QLabel(this);
    summaryLabel_->setWordWrap(true);
    root->addWidget(summaryLabel_);

    tabs_ = new QTabWidget(this);

    // Tab 0: 3D Stackup
    stackCanvas_ = new Stack3DCanvas(boxes_, yawDeg_, pitchDeg_, zoom_, explode_, zScale_, cutFrac_, cutAlongX_, showCutPlane_, tabs_);
    tabs_->addTab(stackCanvas_, "2.5D / 3D Metal Stackup");

    // Tab 1: Cross-Section A-A' E-Field & Parasitic Matrix
    auto* fieldWrap = new QWidget(tabs_);
    auto* fieldWrapLay = new QVBoxLayout(fieldWrap);
    fieldWrapLay->setContentsMargins(0, 0, 0, 0);
    fieldWrapLay->setSpacing(6);
    auto* fieldTab = new QSplitter(Qt::Vertical, fieldWrap);
    fieldCanvas_ = new FieldSectionCanvas(cut_, fieldTab);
    capTable_ = new QTableWidget(0, 5, fieldTab);
    capTable_->setHorizontalHeaderLabels({"Conductor", "C_gnd (fF/um)", "C_coup_tot (fF/um)", "R_sheet (ohm/sq)", "Elmore RC (ps/mm^2)"});
    capTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    fieldTab->addWidget(fieldCanvas_);
    fieldTab->addWidget(capTable_);
    fieldTab->setStretchFactor(0, 3);
    fieldTab->setStretchFactor(1, 2);
    fieldWrapLay->addWidget(fieldTab, 1);
    auto* siBridgeRow = new QHBoxLayout;
    siLenSpin_ = new QDoubleSpinBox(fieldWrap);
    siLenSpin_->setRange(10.0, 20000.0);
    siLenSpin_->setSingleStep(100.0);
    siLenSpin_->setValue(1000.0);
    siLenSpin_->setSuffix(" um");
    auto* sendSiBtn = new QPushButton("Send MoM R/C to SI Eye / PEX Analyzer →", fieldWrap);
    sendSiBtn->setProperty("api", "ui_si_eye_analyzer");
    connect(sendSiBtn, &QPushButton::clicked, this, [this] { sendCurrentParasiticsToSi(siLenSpin_->value()); });
    siBridgeRow->addWidget(new QLabel("Interconnect Length:"));
    siBridgeRow->addWidget(siLenSpin_);
    siBridgeRow->addWidget(sendSiBtn);
    siBridgeRow->addStretch(1);
    fieldWrapLay->addLayout(siBridgeRow);
    tabs_->addTab(fieldWrap, "A-A' E-Field && MoM Parasitics");

    // Tab 2: 2.5D / 3D Packaging & HBM Interposer
    auto* pkgTab = new QWidget(tabs_);
    auto* pkgLay = new QVBoxLayout(pkgTab);
    auto* pkgBar = new QHBoxLayout;
    pkgModeBox_ = new QComboBox(pkgTab);
    pkgModeBox_->addItems({"Flip-Chip BGA", "2.5D HBM on Silicon Interposer", "3D HBM TSV Stack", "3D Cu-Cu Hybrid Bonding"});
    pkgModeBox_->setCurrentIndex(pkgMode_);
    pkgExplodeSlider_ = new QSlider(Qt::Horizontal, pkgTab);
    pkgExplodeSlider_->setRange(0, 100);
    pkgExplodeSlider_->setValue(int(pkgExplode_ * 100));
    pkgCutCheck_ = new QCheckBox("Cut Open", pkgTab);
    pkgCutCheck_->setChecked(pkgCutOpen_);
    pkgBar->addWidget(new QLabel("3D-IC Mode:"));
    pkgBar->addWidget(pkgModeBox_);
    pkgBar->addWidget(new QLabel("Take Apart:"));
    pkgBar->addWidget(pkgExplodeSlider_, 1);
    pkgBar->addWidget(pkgCutCheck_);
    pkgLay->addLayout(pkgBar);
    pkgCanvas_ = new Packaging3DCanvas(pkgMode_, pkgCutOpen_, pkgExplode_, pkgTab);
    pkgLay->addWidget(pkgCanvas_, 1);
    tabs_->addTab(pkgTab, "2.5D / 3D HBM && Interposer");

    // Tab 3: Full-Wave 3D EM Export (Gmsh + AWS Palace)
    auto* emTab = new QWidget(tabs_);
    auto* emLay = new QVBoxLayout(emTab);
    auto* emIntro = new QLabel(
        "<b>3D Full-Wave EM Co-Design Bridge (Gmsh + AWS Palace 0.20.0)</b><br>"
        "Exports the active 3D extruded layout stackup into an OpenCASCADE Gmsh <code>.geo</code> geometry script "
        "plus a valid Palace <code>Driven</code> JSON deck for 3D finite-element S-parameter and E/H field extraction.", emTab);
    emIntro->setWordWrap(true);
    emLay->addWidget(emIntro);
    auto* emBtnRow = new QHBoxLayout;
    auto* exportBtn = new QPushButton("Export Gmsh .geo + Palace Driven JSON…", emTab);
    exportBtn->setProperty("api", "ui_layout_3d");
    connect(exportBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "Select Export Directory");
        if (dir.isEmpty()) return;
        QString gp, jp;
        if (exportEmToDir(dir, &gp, &jp))
            emStatusLabel_->setText(QString("Exported:\n• %1\n• %2\nRun: gmsh -3 %1 && palace %2").arg(gp, jp));
        else
            emStatusLabel_->setText("Export failed.");
    });
    auto* runPalaceBtn = new QPushButton("Run Palace Full-Wave EM…", emTab);
    runPalaceBtn->setProperty("api", "ui_layout_3d");
    connect(runPalaceBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "Select Palace EM Working Directory");
        if (dir.isEmpty()) return;
        QString log, s2p;
        const bool ok = runPalaceEm(dir, &log, &s2p);
        emStatusLabel_->setText(log);
        if (ok && !s2p.isEmpty()) emit touchstoneReady(s2p);
    });
    emBtnRow->addWidget(exportBtn);
    emBtnRow->addWidget(runPalaceBtn);
    emBtnRow->addStretch(1);
    emLay->addLayout(emBtnRow);
    emStatusLabel_ = new QLabel("Ready to export 3D layout geometry for Palace full-wave EM.", emTab);
    emStatusLabel_->setWordWrap(true);
    emLay->addWidget(emStatusLabel_);
    emLay->addStretch(1);
    tabs_->addTab(emTab, "3D Full-Wave EM (Palace)");

    root->addWidget(tabs_, 1);

    // Signals
    connect(presetBox_, &QComboBox::currentIndexChanged, this, [this](int idx) { loadPreset(idx); });
    connect(explodeSlider_, &QSlider::valueChanged, this, [this](int v) {
        explode_ = v / 100.0;
        stackCanvas_->update();
        emit stateChanged();
    });
    connect(cutSlider_, &QSlider::valueChanged, this, [this](int v) {
        cutFrac_ = v / 100.0;
        recomputeCut();
    });
    connect(epsSpin_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        epsR_ = v;
        recomputeCut();
    });
    connect(excitedSpin_, &QSpinBox::valueChanged, this, [this](int v) {
        excitedBar_ = v;
        recomputeCut();
    });
    connect(cutPlaneCheck_, &QCheckBox::toggled, this, [this](bool on) {
        showCutPlane_ = on;
        stackCanvas_->update();
    });
    connect(pkgModeBox_, &QComboBox::currentIndexChanged, this, [this](int m) {
        pkgMode_ = m;
        pkgCanvas_->update();
        emit stateChanged();
    });
    connect(pkgExplodeSlider_, &QSlider::valueChanged, this, [this](int v) {
        pkgExplode_ = v / 100.0;
        pkgCanvas_->update();
        emit stateChanged();
    });
    connect(pkgCutCheck_, &QCheckBox::toggled, this, [this](bool on) {
        pkgCutOpen_ = on;
        pkgCanvas_->update();
        emit stateChanged();
    });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) { emit stateChanged(); });

    loadPreset(0);
}

void Layout3DWidget::loadPreset(int presetIndex) {
    presetIndex_ = std::clamp(presetIndex, 0, 3);
    if (presetBox_->currentIndex() != presetIndex_) {
        QSignalBlocker b(presetBox_);
        presetBox_->setCurrentIndex(presetIndex_);
    }
    loadBoxes(buildPreset3DLayout(presetIndex_), presetBox_->itemText(presetIndex_), epsR_);
}

void Layout3DWidget::loadBoxes(const std::vector<Box3D>& boxes, const QString& title, double epsR) {
    boxes_ = boxes;
    sourceTitle_ = title;
    epsR_ = epsR;
    recomputeCut();
}

bool Layout3DWidget::loadFromWorkspace(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view) {
    const layout::Tech* techPtr = nullptr;
    try {
        if (const auto prop = ws.library(lib).libraryProp("tech")) {
            const QJsonArray arr = QJsonDocument::fromJson(QByteArray::fromStdString("[" + *prop + "]")).array();
            if (!arr.isEmpty()) {
                const std::string tname = arr.first().toString().toStdString();
                if (!tname.empty()) techPtr = &layout::needTechNamed(tname);
            }
        }
    } catch (...) {}
    const auto b = extrudeCellView3D(ws, lib, cell, view, techPtr);
    if (b.empty()) return false;
    const QString title = QString::fromStdString(lib + "/" + cell + "/" + view);
    {
        QSignalBlocker sb(presetBox_);
        const QString liveItem = QStringLiteral("Live Layout: %1").arg(title);
        if (presetBox_->count() > 4) presetBox_->setItemText(4, liveItem);
        else presetBox_->addItem(liveItem);
        presetBox_->setCurrentIndex(4);
    }
    loadBoxes(b, title, epsR_);
    return true;
}

void Layout3DWidget::setTab(int tabIndex) {
    tabs_->setCurrentIndex(std::clamp(tabIndex, 0, tabs_->count() - 1));
}

void Layout3DWidget::setExplode(double frac01) {
    explodeSlider_->setValue(int(std::clamp(frac01, 0.0, 1.0) * 100.0));
}

void Layout3DWidget::setCutPosition(double frac01) {
    cutSlider_->setValue(int(std::clamp(frac01, 0.0, 1.0) * 100.0));
}

void Layout3DWidget::setExcitedBar(int idx) {
    excitedSpin_->setValue(std::max(0, idx));
}

void Layout3DWidget::setPackageMode(int mode) {
    pkgModeBox_->setCurrentIndex(std::clamp(mode, 0, 3));
}

bool Layout3DWidget::exportEmToDir(const QString& outDir, QString* geoOut, QString* jsonOut) const {
    QDir d(outDir);
    if (!d.exists()) d.mkpath(".");
    const QString gp = d.filePath("layout_3d_em.geo");
    const QString jp = d.filePath("palace_driven.json");
    const bool ok = exportLayout3DEmBundle(boxes_, gp, jp, epsR_, 1.0, 40.0);
    if (ok) {
        if (geoOut) *geoOut = gp;
        if (jsonOut) *jsonOut = jp;
    }
    return ok;
}

bool Layout3DWidget::runPalaceEm(const QString& outDir, QString* outputLog, QString* touchstoneOut, int timeoutMs) {
    QString gp, jp;
    if (!exportEmToDir(outDir, &gp, &jp)) {
        if (outputLog) *outputLog = QStringLiteral("Failed to export Gmsh/Palace EM bundle to %1").arg(outDir);
        return false;
    }
    const QString gmshBin = QStandardPaths::findExecutable(QStringLiteral("gmsh"));
    const QString palaceBin = QStandardPaths::findExecutable(QStringLiteral("palace"));
    if (palaceBin.isEmpty()) {
        if (outputLog) {
            *outputLog = QStringLiteral("Exported %1 and %2.\n`palace` executable not found on PATH — install AWS Palace and run:\n  gmsh -3 %1 -o layout_3d_em.msh && palace %2")
                             .arg(gp, jp);
        }
        return false;
    }
    QDir d(outDir);
    if (!gmshBin.isEmpty()) {
        QProcess gpProc;
        gpProc.setWorkingDirectory(outDir);
        gpProc.start(gmshBin, {QStringLiteral("-3"), gp, QStringLiteral("-o"), d.filePath(QStringLiteral("layout_3d_em.msh"))});
        if (!gpProc.waitForFinished(timeoutMs) || gpProc.exitCode() != 0) {
            if (outputLog) *outputLog = QStringLiteral("gmsh meshing failed: %1").arg(QString::fromUtf8(gpProc.readAllStandardError()));
            return false;
        }
    }
    QProcess pProc;
    pProc.setWorkingDirectory(outDir);
    pProc.start(palaceBin, {jp});
    if (!pProc.waitForFinished(timeoutMs) || pProc.exitCode() != 0) {
        if (outputLog) *outputLog = QStringLiteral("palace failed: %1").arg(QString::fromUtf8(pProc.readAllStandardError()));
        return false;
    }
    const QStringList s2ps = d.entryList({QStringLiteral("*.s2p")}, QDir::Files);
    if (!s2ps.isEmpty() && touchstoneOut) *touchstoneOut = d.filePath(s2ps.first());
    if (outputLog) *outputLog = QStringLiteral("Palace EM completed cleanly in %1").arg(outDir);
    return true;
}

void Layout3DWidget::sendCurrentParasiticsToSi(double wireLengthUm) {
    if (cut_.bars.empty() || cut_.field.capFfPerUm.empty()) return;
    const size_t e = static_cast<size_t>(std::clamp(cut_.field.excitedBar, 0, static_cast<int>(cut_.bars.size()) - 1));
    const double cGndPerUm = cut_.field.capFfPerUm[e][e];
    double cCoupPerUm = 0.0;
    for (size_t j = 0; j < cut_.field.capFfPerUm[e].size(); ++j)
        if (j != e) cCoupPerUm += std::max(0.0, cut_.field.capFfPerUm[e][j]);
    const double wUm = std::max(1e-3, cut_.bars[e].right - cut_.bars[e].left);
    const double rPerUm = cut_.barSheetOhm[e] / wUm;
    const double len = std::max(1.0, wireLengthUm);
    const double capFf = (cGndPerUm + cCoupPerUm) * len;
    const double resOhm = rPerUm * len;
    const double xtalkPct = (cGndPerUm + cCoupPerUm) > 1e-9 ? (100.0 * cCoupPerUm / (cGndPerUm + cCoupPerUm)) : 0.0;
    const QString label = QStringLiteral("MoM %1 (%2, L=%3 um)")
                              .arg(sourceTitle_, cut_.barLabels[e]).arg(len, 0, 'f', 0);
    emit sendParasiticsToSi(capFf, resOhm, std::clamp(xtalkPct, 0.0, 35.0), label);
}

void Layout3DWidget::recomputeCut() {
    cut_ = sliceAndSolveCrossSection(boxes_, cutFrac_, cutAlongX_, epsR_, excitedBar_);
    if (!cut_.bars.empty()) {
        QSignalBlocker b(excitedSpin_);
        excitedSpin_->setMaximum(static_cast<int>(cut_.bars.size()) - 1);
    }
    rebuildParasiticTable();
    stackCanvas_->update();
    fieldCanvas_->update();
    double cSelf = 0.0, cCoup = 0.0;
    if (!cut_.field.capFfPerUm.empty()) {
        const size_t e = static_cast<size_t>(cut_.field.excitedBar);
        cSelf = cut_.field.capFfPerUm[e][e];
        for (size_t j = 0; j < cut_.field.capFfPerUm.size(); ++j)
            if (j != e) cCoup += std::max(0.0, cut_.field.capFfPerUm[e][j]);
    }
    summaryLabel_->setText(
        QString("<b>Source:</b> %1  |  <b>3D Shapes:</b> %2  |  <b>Cut A-A' Conductors:</b> %3  |  "
                "<b>C_gnd:</b> %4 fF/um  |  <b>C_coupling:</b> %5 fF/um  |  <b>Max |E|:</b> %6 V/um")
            .arg(sourceTitle_).arg(boxes_.size()).arg(cut_.bars.size())
            .arg(cSelf, 0, 'f', 4).arg(cCoup, 0, 'f', 4).arg(cut_.field.maxEMag, 0, 'f', 2));
    emit stateChanged();
}

void Layout3DWidget::rebuildParasiticTable() {
    const size_t n = cut_.bars.size();
    capTable_->setRowCount(static_cast<int>(n));
    for (size_t i = 0; i < n; ++i) {
        const double cg = i < cut_.field.capFfPerUm.size() ? cut_.field.capFfPerUm[i][i] : 0.0;
        double cc = 0.0;
        if (i < cut_.field.capFfPerUm.size()) {
            for (size_t j = 0; j < cut_.field.capFfPerUm[i].size(); ++j)
                if (j != i) cc += std::max(0.0, cut_.field.capFfPerUm[i][j]);
        }
        const double wUm = std::max(1e-3, cut_.bars[i].right - cut_.bars[i].left);
        const double rPerUm = cut_.barSheetOhm[i] / wUm;  // ohm/um
        // Distributed Elmore RC delay for 1 mm (1000 um): 0.5 * (rPerUm*1000) * ((cg+cc)*1e-15*1000) [s] -> ps
        const double elmorePs = 0.5 * (rPerUm * 1000.0) * ((cg + cc) * 1000.0 * 1e-3);
        capTable_->setItem(static_cast<int>(i), 0, new QTableWidgetItem(cut_.barLabels[i]));
        capTable_->setItem(static_cast<int>(i), 1, new QTableWidgetItem(QString::number(cg, 'f', 4)));
        capTable_->setItem(static_cast<int>(i), 2, new QTableWidgetItem(QString::number(cc, 'f', 4)));
        capTable_->setItem(static_cast<int>(i), 3, new QTableWidgetItem(QString::number(cut_.barSheetOhm[i], 'f', 3)));
        capTable_->setItem(static_cast<int>(i), 4, new QTableWidgetItem(QString::number(elmorePs, 'f', 2)));
    }
}

QJsonObject Layout3DWidget::stateJson() const {
    double cSelf = 0.0, cCoup = 0.0;
    if (!cut_.field.capFfPerUm.empty()) {
        const size_t e = static_cast<size_t>(cut_.field.excitedBar);
        cSelf = cut_.field.capFfPerUm[e][e];
        for (size_t j = 0; j < cut_.field.capFfPerUm.size(); ++j)
            if (j != e) cCoup += std::max(0.0, cut_.field.capFfPerUm[e][j]);
    }
    return QJsonObject{
        {"source", sourceTitle_},
        {"preset", presetIndex_},
        {"tab", tabs_ ? tabs_->currentIndex() : 0},
        {"shapes3D", static_cast<int>(boxes_.size())},
        {"cutConductors", static_cast<int>(cut_.bars.size())},
        {"cutCoordUm", cut_.cutCoordUm},
        {"explode", explode_},
        {"epsR", epsR_},
        {"cGndFfPerUm", cSelf},
        {"cCouplingFfPerUm", cCoup},
        {"maxEMagVPerUm", cut_.field.maxEMag},
        {"pkgMode", pkgMode_}
    };
}

}  // namespace app
