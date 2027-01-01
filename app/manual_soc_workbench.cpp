#include "app/manual_soc_workbench.h"
#include "app/session.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

namespace app {

// ── Interactive Full-Custom VLSI Die Floorplan & Hand-Routing Canvas ──

class ManualSocCanvas : public QWidget {
    Q_OBJECT
public:
    ManualSocCanvas(ManualSocDesignState& ds, int& selectedBlockIdx, int& activeLayerIdx, ManualCadTool& tool, QWidget* parent = nullptr)
        : QWidget(parent), ds_(ds), selIdx_(selectedBlockIdx), activeLayerIdx_(activeLayerIdx), tool_(tool) {
        setMinimumSize(540, 380);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        fitView();
    }

    bool showRatsnest = true;
    bool showPowerMesh = true;
    bool showClockTree = true;
    bool showLiveDrc = true;
    bool showCongestion = false;
    int busBits = 1;
    double wireWidthUm = 5.0;
    bool wireShielded = false;

    void fitView() {
        zoom_ = 1.0;
        panPx_ = QPointF(0, 0);
        focusBox_ = QRectF();
        update();
    }

    void zoomToBox(const QRectF& umBox) {
        focusBox_ = umBox;
        update();
    }

signals:
    void selectionChanged(int blockIdx);
    void designEdited(const QString& note);
    void layerShortcut(int layerIdx);

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor("#0b0f16"));

        const QTransform xf = worldToScreen();
        const auto mapPt = [&](const QPointF& um) { return xf.map(um); };
        const auto mapRect = [&](const QRectF& um) {
            const QPointF p0 = xf.map(QPointF(um.left(), um.bottom()));
            const QPointF p1 = xf.map(QPointF(um.right(), um.top()));
            return QRectF(p0, p1).normalized();
        };

        auto layerVis = [&](const QString& name) -> bool {
            for (const auto& l : ds_.layers) if (l.name == name) return l.visible;
            return true;
        };
        auto layerCol = [&](const QString& name) -> QColor {
            for (const auto& l : ds_.layers) if (l.name == name) return l.color;
            return QColor("#60a5fa");
        };

        // 1. Subtle Die Grid (50 um minor, 200 um major)
        const QRectF dieScreen = mapRect(QRectF(0, 0, ds_.dieWidthUm, ds_.dieHeightUm));
        p.fillRect(dieScreen, QColor("#111722"));
        p.setPen(QPen(QColor("#1c2636"), 1.0));
        for (double x = 50.0; x < ds_.dieWidthUm; x += 50.0)
            p.drawLine(mapPt({x, 0}), mapPt({x, ds_.dieHeightUm}));
        for (double y = 50.0; y < ds_.dieHeightUm; y += 50.0)
            p.drawLine(mapPt({0, y}), mapPt({ds_.dieWidthUm, y}));

        // 2. Congestion / Channel Density Map Overlay (when enabled)
        if (showCongestion) {
            const int gx = 16, gy = 12;
            const double cw = ds_.dieWidthUm / gx, ch = ds_.dieHeightUm / gy;
            for (int ix = 0; ix < gx; ++ix) {
                for (int iy = 0; iy < gy; ++iy) {
                    const QRectF cell(ix * cw, iy * ch, cw, ch);
                    int load = 0;
                    for (const auto& r : ds_.ratsnest) {
                        if (!r.routed && QRectF(r.p0Um, r.p1Um).normalized().intersects(cell)) ++load;
                    }
                    for (const auto& w : ds_.wires) {
                        for (size_t k = 0; k + 1 < w.pointsUm.size(); ++k) {
                            if (QRectF(w.pointsUm[k], w.pointsUm[k + 1]).normalized().intersects(cell)) ++load;
                        }
                    }
                    if (load > 0) {
                        const double f = std::min(1.0, load / 5.0);
                        QColor hc = QColor::fromHsvF((1.0 - f) * 0.35, 0.85, 0.9, 0.22 + 0.25 * f);
                        p.fillRect(mapRect(cell), hc);
                    }
                }
            }
        }

        // 3. Die Boundary & Core Boundary
        p.setPen(QPen(QColor("#64748b"), 2.0));
        p.drawRect(dieScreen);
        const QRectF coreUm(ds_.coreMarginUm, ds_.coreMarginUm,
                            ds_.dieWidthUm - 2.0 * ds_.coreMarginUm,
                            ds_.dieHeightUm - 2.0 * ds_.coreMarginUm);
        p.setPen(QPen(QColor("#38bdf8"), 1.3, Qt::DashLine));
        p.drawRect(mapRect(coreUm));

        // 4. Power Mesh Overlay (TM1 Ring + Straps)
        if (showPowerMesh && layerVis("TM1")) {
            QColor pgCol = layerCol("TM1");
            pgCol.setAlpha(90);
            p.setPen(QPen(pgCol, 3.0));
            const double pr = ds_.coreMarginUm * 0.55;
            p.drawRect(mapRect(QRectF(pr, pr, ds_.dieWidthUm - 2.0 * pr, ds_.dieHeightUm - 2.0 * pr)));
            pgCol.setAlpha(55);
            p.setPen(QPen(pgCol, 1.5, Qt::DotLine));
            for (double x = ds_.coreMarginUm + ds_.pgPitchUm * 0.5; x < ds_.dieWidthUm - ds_.coreMarginUm; x += ds_.pgPitchUm)
                p.drawLine(mapPt({x, pr}), mapPt({x, ds_.dieHeightUm - pr}));
            for (double y = ds_.coreMarginUm + ds_.pgPitchUm * 0.5; y < ds_.dieHeightUm - ds_.coreMarginUm; y += ds_.pgPitchUm)
                p.drawLine(mapPt({pr, y}), mapPt({ds_.dieWidthUm - pr, y}));
        }

        // 5. Hand-Placed Macro Blocks, Keepout Halos, Guard Rings & Origin Orientation Marks
        for (size_t i = 0; i < ds_.blocks.size(); ++i) {
            const auto& b = ds_.blocks[i];
            const QRectF rUm = blockFootprint(b);
            const QRectF rPx = mapRect(rUm);
            const bool selected = (static_cast<int>(i) == selIdx_);

            // Routing Halo outline
            const QRectF haloPx = mapRect(rUm.adjusted(-b.haloUm, -b.haloUm, b.haloUm, b.haloUm));
            p.setPen(QPen(QColor(148, 163, 184, 75), 1.0, Qt::DotLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(haloPx);

            // Analog Substrate Guard Ring (P+/N-Well double ring)
            if (b.hasGuardRing && layerVis("GUARD")) {
                const QRectF grPx = mapRect(rUm.adjusted(-b.haloUm * 0.65, -b.haloUm * 0.65, b.haloUm * 0.65, b.haloUm * 0.65));
                QColor grCol = layerCol("GUARD");
                p.setPen(QPen(grCol, 2.4));
                p.setBrush(Qt::NoBrush);
                p.drawRect(grPx);
            }

            // Macro fill & border
            QColor fill = b.color;
            fill.setAlpha(selected ? 115 : 72);
            p.fillRect(rPx, fill);
            p.setPen(QPen(selected ? QColor("#ffffff") : QColor(b.color).lighter(135), selected ? 2.4 : 1.4));
            p.drawRect(rPx);

            // Orientation triangle at lower-left corner (R0/R90/R180/R270 visual cue like Virtuoso)
            const double tri = std::min(12.0, std::min(rPx.width(), rPx.height()) * 0.16);
            QPolygonF origTri;
            if (b.rotDeg == 0) origTri << rPx.bottomLeft() << rPx.bottomLeft() + QPointF(tri, 0) << rPx.bottomLeft() + QPointF(0, -tri);
            else if (b.rotDeg == 90) origTri << rPx.bottomRight() << rPx.bottomRight() + QPointF(-tri, 0) << rPx.bottomRight() + QPointF(0, -tri);
            else if (b.rotDeg == 180) origTri << rPx.topRight() << rPx.topRight() + QPointF(-tri, 0) << rPx.topRight() + QPointF(0, tri);
            else origTri << rPx.topLeft() << rPx.topLeft() + QPointF(tri, 0) << rPx.topLeft() + QPointF(0, tri);
            p.setBrush(QColor("#f8fafc"));
            p.setPen(Qt::NoPen);
            p.drawPolygon(origTri);

            // Block name, domain, size & rotation label (scale-adaptive, never clips!)
            p.setPen(QColor("#f1f5f9"));
            QFont bf = font();
            bf.setBold(true);
            const double ptSz = std::clamp(rPx.width() / 13.5, 7.0, 10.5);
            bf.setPointSizeF(ptSz);
            p.setFont(bf);
            QString txt;
            if (rPx.width() < 78.0 || rPx.height() < 48.0) {
                txt = b.name;
            } else {
                txt = QString("%1\n%2 | R%3\n%4x%5 um%6")
                          .arg(b.name, b.powerDomain)
                          .arg(b.rotDeg)
                          .arg(rUm.width(), 0, 'f', 0).arg(rUm.height(), 0, 'f', 0)
                          .arg(b.hasGuardRing ? " [GR]" : "");
            }
            p.drawText(rPx.adjusted(4, 3, -4, -3), Qt::AlignCenter | Qt::TextWordWrap, txt);
        }

        // 6. Symmetric Clock H-Tree Overlay (PLL -> Digital/SRAM leaf centers)
        if (showClockTree && layerVis("M5")) {
            const ManualMacroBlock* pll = nullptr;
            for (const auto& b : ds_.blocks) if (b.name.contains("pll", Qt::CaseInsensitive)) { pll = &b; break; }
            if (pll) {
                const QPointF root = blockFootprint(*pll).center();
                const QPointF spine(ds_.dieWidthUm * 0.5, ds_.dieHeightUm * 0.5);
                p.setPen(QPen(QColor(34, 211, 238, 175), 2.0, Qt::DashDotLine));
                p.drawLine(mapPt(root), mapPt({spine.x(), root.y()}));
                p.drawLine(mapPt({spine.x(), root.y()}), mapPt(spine));
                for (const auto& b : ds_.blocks) {
                    if (&b == pll || b.domain == "Analog") continue;
                    const QPointF bc = blockFootprint(b).center();
                    p.drawLine(mapPt(spine), mapPt({spine.x(), bc.y()}));
                    p.drawLine(mapPt({spine.x(), bc.y()}), mapPt(bc));
                    p.setBrush(QColor("#22d3ee"));
                    p.drawEllipse(mapPt(bc), 3.0, 3.0);
                }
            }
        }

        // 7. Hand-Routed Wires, Multi-Bit Buses, Shields & Auto-Vias
        for (const auto& w : ds_.wires) {
            if (!layerVis(w.layerName) || w.pointsUm.size() < 2) continue;
            const QColor wc = layerCol(w.layerName);
            const double pxW = std::max(1.8, w.widthUm * pxPerUm());
            const int bits = std::clamp(w.busBits, 1, 8);
            const double pitchUm = w.widthUm * 1.8;
            for (int bit = 0; bit < bits; ++bit) {
                const double off = (bit - 0.5 * (bits - 1)) * pitchUm;
                p.setPen(QPen(wc, pxW, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
                for (size_t k = 0; k + 1 < w.pointsUm.size(); ++k) {
                    p.drawLine(mapPt(w.pointsUm[k] + QPointF(off, off)),
                               mapPt(w.pointsUm[k + 1] + QPointF(off, off)));
                }
            }
            if (w.shielded) {
                const double sOff = 0.5 * bits * pitchUm + w.widthUm;
                p.setPen(QPen(QColor("#94a3b8"), std::max(1.0, pxW * 0.5), Qt::DashLine));
                for (double sgn : {-1.0, 1.0}) {
                    for (size_t k = 0; k + 1 < w.pointsUm.size(); ++k) {
                        p.drawLine(mapPt(w.pointsUm[k] + QPointF(sgn * sOff, sgn * sOff)),
                                   mapPt(w.pointsUm[k + 1] + QPointF(sgn * sOff, sgn * sOff)));
                    }
                }
            }
            // Draw via stack squares
            for (const auto& vp : w.viaPointsUm) {
                const QPointF sp = mapPt(vp);
                p.setBrush(QColor("#f8fafc"));
                p.setPen(QPen(wc.darker(140), 1.2));
                p.drawRect(QRectF(sp.x() - 3.5, sp.y() - 3.5, 7.0, 7.0));
                p.drawLine(sp + QPointF(-3, -3), sp + QPointF(3, 3));
                p.drawLine(sp + QPointF(3, -3), sp + QPointF(-3, 3));
            }
        }

        // 8. Live Interactive Wire Rubber-Band while drawing
        if (tool_ == ManualCadTool::DrawWire && !draftWire_.empty()) {
            const QColor wc = (activeLayerIdx_ >= 0 && activeLayerIdx_ < static_cast<int>(ds_.layers.size()))
                                  ? ds_.layers[static_cast<size_t>(activeLayerIdx_)].color
                                  : QColor("#38bdf8");
            p.setPen(QPen(wc, std::max(2.0, wireWidthUm * pxPerUm()), Qt::DashLine));
            for (size_t k = 0; k + 1 < draftWire_.size(); ++k)
                p.drawLine(mapPt(draftWire_[k]), mapPt(draftWire_[k + 1]));
            // Orthogonal L-preview to cursor
            const QPointF last = draftWire_.back();
            const QPointF elbow(cursorUm_.x(), last.y());
            p.drawLine(mapPt(last), mapPt(elbow));
            p.drawLine(mapPt(elbow), mapPt(cursorUm_));
        }

        // 9. Ratsnest / Flylines (Unrouted Nets)
        if (showRatsnest) {
            for (const auto& r : ds_.ratsnest) {
                if (r.routed) continue;
                p.setPen(QPen(QColor(250, 204, 21, 185), 1.3, Qt::DotLine));
                p.drawLine(mapPt(r.p0Um), mapPt(r.p1Um));
            }
        }

        // 10. Hand-Placed I/O Pins
        if (layerVis("PAD")) {
            for (const auto& pin : ds_.pins) {
                const QPointF sp = mapPt(pin.atUm);
                p.setBrush(layerCol(pin.layerName));
                p.setPen(QPen(QColor("#ffffff"), 1.0));
                p.drawRect(QRectF(sp.x() - 5, sp.y() - 5, 10, 10));
                p.setPen(QColor("#e2e8f0"));
                QFont pf = font();
                pf.setPointSizeF(std::max(7.5, pf.pointSizeF() - 2.0));
                p.setFont(pf);
                p.drawText(QRectF(sp.x() - 32, sp.y() - 18, 64, 14), Qt::AlignCenter, pin.name);
            }
        }

        // 11. Real-Time DRC Violation Markers & Focus Highlight
        if (showLiveDrc) {
            for (const auto& hit : ds_.drcIssues) {
                const QRectF hPx = mapRect(hit.boxUm).adjusted(-3, -3, 3, 3);
                const bool isErr = (hit.severity == "ERROR");
                p.setPen(QPen(isErr ? QColor("#ff3b5c") : QColor("#fbbf24"), isErr ? 2.2 : 1.6));
                p.setBrush(isErr ? QColor(255, 59, 92, 48) : QColor(251, 191, 36, 30));
                p.drawRect(hPx);
                // X cross for immediate visual recognition like Calibre RVE
                p.drawLine(hPx.topLeft(), hPx.bottomRight());
                p.drawLine(hPx.topRight(), hPx.bottomLeft());
            }
        }
        if (!focusBox_.isEmpty()) {
            const QRectF fPx = mapRect(focusBox_).adjusted(-6, -6, 6, 6);
            p.setPen(QPen(QColor("#00e5ff"), 2.5, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(fPx);
        }

        // 12. Interactive CAD Ruler
        if (hasRuler_) {
            const QPointF p0 = mapPt(rulerStartUm_), p1 = mapPt(rulerEndUm_);
            p.setPen(QPen(QColor("#fde047"), 1.8));
            p.drawLine(p0, p1);
            p.drawEllipse(p0, 3.5, 3.5);
            p.drawEllipse(p1, 3.5, 3.5);
            const double dx = std::abs(rulerEndUm_.x() - rulerStartUm_.x());
            const double dy = std::abs(rulerEndUm_.y() - rulerStartUm_.y());
            const double manh = dx + dy;
            // First-order Elmore RC delay for M3 (~0.09 ohm/sq, 0.2 fF/um)
            const double elmorePs = 0.5 * (0.45 * manh) * (0.20 * manh) * 1e-3;
            const QString rTxt = QString("dX=%1 um  dY=%2 um  L_manh=%3 um  (~%4 ps)")
                                     .arg(dx, 0, 'f', 1).arg(dy, 0, 'f', 1).arg(manh, 0, 'f', 1).arg(elmorePs, 0, 'f', 1);
            const QPointF mid = 0.5 * (p0 + p1);
            p.fillRect(QRectF(mid.x() - 125, mid.y() - 22, 250, 18), QColor(15, 23, 42, 220));
            p.setPen(QColor("#fde047"));
            p.drawText(QRectF(mid.x() - 125, mid.y() - 22, 250, 18), Qt::AlignCenter, rTxt);
        }

        // 13. Top-Left Tool Mode Pill & Bottom CAD Coordinate HUD
        const char* toolNames[] = {"SELECT / MOVE (M)", "WIRE / BUS ROUTE (W)", "STAMP GUARD RING (G)", "PLACE PIN / PAD (P)", "CAD RULER (K)"};
        const QString actLayer = (activeLayerIdx_ >= 0 && activeLayerIdx_ < static_cast<int>(ds_.layers.size()))
                                     ? ds_.layers[static_cast<size_t>(activeLayerIdx_)].name
                                     : QStringLiteral("M1");
        p.fillRect(QRectF(10, 10, 340, 22), QColor(15, 23, 42, 215));
        p.setPen(QColor("#38bdf8"));
        QFont hudF = font();
        hudF.setBold(true);
        hudF.setPointSizeF(std::max(8.0, hudF.pointSizeF() - 1.5));
        p.setFont(hudF);
        p.drawText(QRectF(16, 10, 328, 22), Qt::AlignVCenter | Qt::AlignLeft,
                   QString("Tool: %1  |  Layer: %2  |  Grid: %3 um")
                       .arg(toolNames[static_cast<int>(tool_)], actLayer).arg(ds_.snapUm, 0, 'f', 0));

        p.fillRect(QRectF(0, height() - 22, width(), 22), QColor(15, 23, 42, 230));
        p.setPen(QColor("#cbd5e1"));
        p.drawText(QRectF(8, height() - 22, width() - 16, 22), Qt::AlignVCenter | Qt::AlignLeft,
                   QString("(%1, %2) um | Die %3x%4 | HPWL %5mm | Nets %6/%7 | DRC %8 | Zoom %9% | R:Rot F:Fit")
                       .arg(cursorUm_.x(), 0, 'f', 0).arg(cursorUm_.y(), 0, 'f', 0)
                       .arg(ds_.dieWidthUm, 0, 'f', 0).arg(ds_.dieHeightUm, 0, 'f', 0)
                       .arg(ds_.totalHpwlMm, 0, 'f', 2)
                       .arg(ds_.routedNets).arg(ds_.ratsnest.size())
                       .arg(ds_.drcIssues.size())
                       .arg(int(std::round(zoom_ * 100.0))));
    }

    void mousePressEvent(QMouseEvent* e) override {
        setFocus();
        const QPointF um = snap(screenToWorld(e->position()));
        cursorUm_ = um;

        if (e->button() == Qt::MiddleButton || (e->button() == Qt::RightButton && draftWire_.empty())) {
            panning_ = true;
            panLast_ = e->position();
            return;
        }
        if (e->button() == Qt::RightButton && tool_ == ManualCadTool::DrawWire && !draftWire_.empty()) {
            commitDraftWire();
            return;
        }
        if (e->button() != Qt::LeftButton) return;

        if (tool_ == ManualCadTool::SelectMove) {
            int hit = hitBlock(um);
            if (hit >= 0) {
                selIdx_ = hit;
                draggingBlock_ = true;
                dragOffsetUm_ = um - QPointF(ds_.blocks[static_cast<size_t>(hit)].xUm, ds_.blocks[static_cast<size_t>(hit)].yUm);
                emit selectionChanged(hit);
                update();
            }
        } else if (tool_ == ManualCadTool::DrawWire) {
            if (draftWire_.empty()) {
                draftWire_.push_back(um);
                draftVias_.clear();
            } else {
                const QPointF prev = draftWire_.back();
                const QPointF elbow(um.x(), prev.y());
                if (std::hypot(elbow.x() - prev.x(), elbow.y() - prev.y()) > 1.0)
                    draftWire_.push_back(elbow);
                draftWire_.push_back(um);
            }
            update();
        } else if (tool_ == ManualCadTool::GuardRing) {
            int hit = hitBlock(um);
            if (hit >= 0) {
                ds_.blocks[static_cast<size_t>(hit)].hasGuardRing = !ds_.blocks[static_cast<size_t>(hit)].hasGuardRing;
                selIdx_ = hit;
                recomputeManualSocMetricsAndDrc(ds_);
                emit selectionChanged(hit);
                emit designEdited(QStringLiteral("Toggled P+/N-Well substrate guard ring on %1").arg(ds_.blocks[static_cast<size_t>(hit)].name));
                update();
            }
        } else if (tool_ == ManualCadTool::PlacePin) {
            const auto& lay = ds_.layers[static_cast<size_t>(std::clamp(activeLayerIdx_, 0, static_cast<int>(ds_.layers.size()) - 1))];
            ds_.pins.push_back({QStringLiteral("PIN_%1").arg(ds_.pins.size() + 1), lay.name, lay.gdsLayer, um});
            emit designEdited(QStringLiteral("Placed manual pin PIN_%1 on %2 at (%3, %4) um")
                                  .arg(ds_.pins.size()).arg(lay.name).arg(um.x(), 0, 'f', 0).arg(um.y(), 0, 'f', 0));
            update();
        } else if (tool_ == ManualCadTool::Ruler) {
            rulerStartUm_ = um;
            rulerEndUm_ = um;
            hasRuler_ = true;
            draggingRuler_ = true;
            update();
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (panning_) {
            panPx_ += (e->position() - panLast_);
            panLast_ = e->position();
            update();
            return;
        }
        const QPointF um = snap(screenToWorld(e->position()));
        cursorUm_ = um;
        if (draggingBlock_ && selIdx_ >= 0 && selIdx_ < static_cast<int>(ds_.blocks.size())) {
            auto& b = ds_.blocks[static_cast<size_t>(selIdx_)];
            b.xUm = std::clamp(snapVal(um.x() - dragOffsetUm_.x()), 0.0, ds_.dieWidthUm - 40.0);
            b.yUm = std::clamp(snapVal(um.y() - dragOffsetUm_.y()), 0.0, ds_.dieHeightUm - 40.0);
            recomputeManualSocMetricsAndDrc(ds_);
            emit designEdited({});
        } else if (draggingRuler_) {
            rulerEndUm_ = um;
        }
        update();
    }

    void mouseReleaseEvent(QMouseEvent*) override {
        panning_ = false;
        if (draggingBlock_) {
            draggingBlock_ = false;
            emit designEdited(QStringLiteral("Moved macro %1").arg(ds_.blocks[static_cast<size_t>(selIdx_)].name));
        }
        draggingRuler_ = false;
    }

    void mouseDoubleClickEvent(QMouseEvent*) override {
        if (tool_ == ManualCadTool::DrawWire && draftWire_.size() >= 2) commitDraftWire();
    }

    void wheelEvent(QWheelEvent* e) override {
        const double dy = e->angleDelta().y();
        if (std::abs(dy) < 1e-3) return;
        const double factor = std::pow(1.0018, dy);
        zoom_ = std::clamp(zoom_ * factor, 0.5, 8.0);
        update();
    }

    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_F) { fitView(); return; }
        if (e->key() == Qt::Key_R && selIdx_ >= 0 && selIdx_ < static_cast<int>(ds_.blocks.size())) {
            auto& b = ds_.blocks[static_cast<size_t>(selIdx_)];
            b.rotDeg = (b.rotDeg + 90) % 360;
            recomputeManualSocMetricsAndDrc(ds_);
            emit designEdited(QStringLiteral("Rotated %1 to R%2").arg(b.name).arg(b.rotDeg));
            update();
            return;
        }
        if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && tool_ == ManualCadTool::DrawWire && draftWire_.size() >= 2) {
            commitDraftWire();
            return;
        }
        if (e->key() == Qt::Key_Escape) {
            draftWire_.clear();
            draftVias_.clear();
            hasRuler_ = false;
            update();
            return;
        }
        // Quick metal layer keys 1..5 (drops auto-via if mid-wire!)
        if (e->key() >= Qt::Key_1 && e->key() <= Qt::Key_5) {
            const int mIdx = 3 + (e->key() - Qt::Key_1) * 2;  // M1=3, M2=5, M3=7, M4=9, M5=11
            if (tool_ == ManualCadTool::DrawWire && !draftWire_.empty()) draftVias_.push_back(draftWire_.back());
            emit layerShortcut(mIdx);
            return;
        }
        QWidget::keyPressEvent(e);
    }

private:
    double pxPerUm() const {
        const double pad = 28.0;
        const double topHud = 34.0;
        const double botHud = 26.0;
        const double sx = std::max(10.0, width() - 2.0 * pad) / std::max(1.0, ds_.dieWidthUm);
        const double sy = std::max(10.0, height() - topHud - botHud - pad) / std::max(1.0, ds_.dieHeightUm);
        return std::min(sx, sy) * zoom_;
    }

    QTransform worldToScreen() const {
        const double s = pxPerUm();
        const double ox = 0.5 * (width() - ds_.dieWidthUm * s) + panPx_.x();
        const double oy = 0.5 * (height() + 8.0 + ds_.dieHeightUm * s) + panPx_.y();
        QTransform xf;
        xf.translate(ox, oy);
        xf.scale(s, -s);  // Y-up standard VLSI coordinate system
        return xf;
    }

    QPointF screenToWorld(const QPointF& px) const {
        bool ok = false;
        const QTransform inv = worldToScreen().inverted(&ok);
        return ok ? inv.map(px) : QPointF();
    }

    double snapVal(double v) const {
        const double g = std::max(0.5, ds_.snapUm);
        return std::round(v / g) * g;
    }
    QPointF snap(const QPointF& p) const { return {snapVal(p.x()), snapVal(p.y())}; }

    int hitBlock(const QPointF& um) const {
        for (int i = static_cast<int>(ds_.blocks.size()) - 1; i >= 0; --i) {
            if (blockFootprint(ds_.blocks[static_cast<size_t>(i)]).contains(um)) return i;
        }
        return -1;
    }

    void commitDraftWire() {
        if (draftWire_.size() < 2) { draftWire_.clear(); return; }
        const auto& lay = ds_.layers[static_cast<size_t>(std::clamp(activeLayerIdx_, 0, static_cast<int>(ds_.layers.size()) - 1))];
        ManualWireRoute w;
        w.net = QStringLiteral("net_hand_%1").arg(ds_.wires.size() + 1);
        w.layerName = lay.name;
        w.gdsLayer = lay.gdsLayer;
        w.widthUm = wireWidthUm;
        w.busBits = busBits;
        w.shielded = wireShielded;
        w.pointsUm = draftWire_;
        w.viaPointsUm = draftVias_;
        ds_.wires.push_back(w);
        draftWire_.clear();
        draftVias_.clear();
        recomputeManualSocMetricsAndDrc(ds_);
        emit designEdited(QStringLiteral("Routed %1 (%2-bit%3) on %4")
                              .arg(w.net).arg(w.busBits).arg(w.shielded ? ", shielded" : "", w.layerName));
        update();
    }

    ManualSocDesignState& ds_;
    int& selIdx_;
    int& activeLayerIdx_;
    ManualCadTool& tool_;

    double zoom_ = 1.0;
    QPointF panPx_;
    QPointF cursorUm_;
    QRectF focusBox_;

    bool panning_ = false;
    QPointF panLast_;
    bool draggingBlock_ = false;
    QPointF dragOffsetUm_;

    std::vector<QPointF> draftWire_;
    std::vector<QPointF> draftVias_;

    bool hasRuler_ = false;
    bool draggingRuler_ = false;
    QPointF rulerStartUm_, rulerEndUm_;
};

// ── Main Heavy-UI Manual Full-Custom SoC Workbench ──

ManualSocWorkbenchWidget::ManualSocWorkbenchWidget(Session* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setAccessibleName(QStringLiteral("Manual Full-Custom SoC Builder and Verification-Only Cockpit"));
    cfg_.stages = defaultManualSocStages();
    design_ = buildDefaultManualSocFloorplan();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    // 1. Top CAD Toolbar Row 1: Policy, Library, Scaffold & Commit-to-OADB
    auto* topBar = new QHBoxLayout;
    policyBox_ = new QComboBox(this);
    policyBox_->addItems({
        QStringLiteral("100% Manual Build + Verification Only (Auto-PnR Locked)"),
        QStringLiteral("Hybrid Per-Stage (Manual + Selective Automation)")
    });
    libEdit_ = new QLineEdit(cfg_.library, this);
    libEdit_->setMaximumWidth(140);
    auto* scaffoldBtn = new QPushButton("Scaffold SoC Hierarchy", this);
    scaffoldBtn->setProperty("api", "ui_manual_soc_workbench");
    auto* addBlockBtn = new QPushButton("+ Add Block…", this);
    addBlockBtn->setProperty("api", "ui_manual_soc_workbench");
    auto* commitBtn   = new QPushButton("Commit Canvas → OADB Layout", this);
    commitBtn->setProperty("api", "ui_manual_soc_workbench");
    commitBtn->setStyleSheet("QPushButton { font-weight: bold; }");

    topBar->addWidget(new QLabel("Flow Mode:"));
    topBar->addWidget(policyBox_, 1);
    topBar->addWidget(new QLabel("Lib:"));
    topBar->addWidget(libEdit_);
    topBar->addWidget(scaffoldBtn);
    topBar->addWidget(addBlockBtn);
    topBar->addWidget(commitBtn);
    root->addLayout(topBar);

    // 2. Top CAD Toolbar Row 2: Direct-Manipulation Tools, Bus/Shield Controls, Grid & Visual Overlays
    auto* cadBar = new QHBoxLayout;
    cadBar->setSpacing(4);
    toolSelectBtn_ = new QPushButton("Select/Move (M)", this);
    toolWireBtn_   = new QPushButton("Wire/Bus (W)", this);
    toolGuardBtn_  = new QPushButton("Guard Ring (G)", this);
    toolPinBtn_    = new QPushButton("Pin/Pad (P)", this);
    toolRulerBtn_  = new QPushButton("Ruler (K)", this);
    for (QPushButton* b : {toolSelectBtn_, toolWireBtn_, toolGuardBtn_, toolPinBtn_, toolRulerBtn_}) {
        b->setCheckable(true);
        b->setProperty("api", "ui_manual_soc_workbench");
        cadBar->addWidget(b);
    }
    toolSelectBtn_->setChecked(true);

    cadBar->addSpacing(6);
    wireWidthSpin_ = new QDoubleSpinBox(this); wireWidthSpin_->setRange(1.0, 40.0); wireWidthSpin_->setValue(5.0); wireWidthSpin_->setSuffix(" um"); wireWidthSpin_->setMaximumWidth(86);
    busBitsSpin_   = new QSpinBox(this); busBitsSpin_->setRange(1, 8); busBitsSpin_->setValue(1); busBitsSpin_->setSuffix("b"); busBitsSpin_->setMaximumWidth(58);
    shieldCheck_   = new QCheckBox("Shield", this);
    snapBox_       = new QComboBox(this); snapBox_->addItems({"1 um", "5 um", "10 um", "25 um"}); snapBox_->setCurrentIndex(2);
    auto* fitBtn   = new QPushButton("Fit (F)", this);
    fitBtn->setProperty("api", "ui_manual_soc_workbench");

    cadBar->addWidget(new QLabel("W:")); cadBar->addWidget(wireWidthSpin_);
    cadBar->addWidget(new QLabel("Bus:")); cadBar->addWidget(busBitsSpin_);
    cadBar->addWidget(shieldCheck_);
    cadBar->addWidget(new QLabel("Grid:")); cadBar->addWidget(snapBox_);
    cadBar->addWidget(fitBtn);

    cadBar->addSpacing(6);
    ovRatsnest_   = new QCheckBox("Ratsnest", this);   ovRatsnest_->setChecked(true);
    ovPowerMesh_  = new QCheckBox("PG Mesh", this);    ovPowerMesh_->setChecked(true);
    ovClockTree_  = new QCheckBox("Clk H-Tree", this); ovClockTree_->setChecked(true);
    ovLiveDrc_    = new QCheckBox("Live DRC", this);   ovLiveDrc_->setChecked(true);
    ovCongestion_ = new QCheckBox("Congestion", this); ovCongestion_->setChecked(false);
    for (QCheckBox* c : {ovRatsnest_, ovPowerMesh_, ovClockTree_, ovLiveDrc_, ovCongestion_}) cadBar->addWidget(c);
    cadBar->addStretch(1);
    root->addLayout(cadBar);

    // 3. Main Vertical Splitter: 3-Pane CAD Cockpit (Top) + Compact RVE/Stages/Log Strip (Bottom)
    auto* vSplit = new QSplitter(Qt::Vertical, this);
    auto* hSplit = new QSplitter(Qt::Horizontal, vSplit);

    // ── LEFT DOCK: LSW Layer Selection Window + SoC Hierarchy Tree ──
    auto* leftSplit = new QSplitter(Qt::Vertical, hSplit);
    leftSplit->setMinimumWidth(220);
    leftSplit->setMaximumWidth(265);
    auto* lswWrap = new QWidget(leftSplit);
    auto* lswLay = new QVBoxLayout(lswWrap);
    lswLay->setContentsMargins(0, 0, 0, 0);
    lswLay->setSpacing(4);
    auto* lswHdr = new QHBoxLayout;
    lswHdr->setSpacing(3);
    lswHdr->addWidget(new QLabel("<b>LSW</b>"));
    auto makeLswBtn = [&](const char* txt, const char* tip) {
        auto* b = new QToolButton(lswWrap);
        b->setText(txt);
        b->setToolTip(tip);
        b->setStyleSheet("QToolButton { padding: 1px 5px; font-size: 10px; font-weight: bold; }");
        return b;
    };
    auto* avBtn = makeLswBtn("AV", "All Visible");
    auto* nvBtn = makeLswBtn("NV", "None Visible");
    auto* asBtn = makeLswBtn("AS", "All Selectable");
    auto* nsBtn = makeLswBtn("NS", "None Selectable");
    lswHdr->addStretch(1);
    lswHdr->addWidget(avBtn); lswHdr->addWidget(nvBtn); lswHdr->addWidget(asBtn); lswHdr->addWidget(nsBtn);
    lswLay->addLayout(lswHdr);

    lswTable_ = new QTableWidget(0, 4, lswWrap);
    lswTable_->setHorizontalHeaderLabels({"Layer", "Dir", "V", "S"});
    lswTable_->verticalHeader()->setVisible(false);
    lswTable_->verticalHeader()->setDefaultSectionSize(22);
    lswTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    lswTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    lswTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c) lswTable_->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    lswLay->addWidget(lswTable_, 1);

    auto* treeWrap = new QWidget(leftSplit);
    auto* treeLay = new QVBoxLayout(treeWrap);
    treeLay->setContentsMargins(0, 4, 0, 0);
    treeLay->setSpacing(4);
    treeLay->addWidget(new QLabel("<b>SoC Block Hierarchy</b>"));
    blockTree_ = new QTreeWidget(treeWrap);
    blockTree_->setHeaderLabels({"Block", "Dom", "W×H"});
    blockTree_->setRootIsDecorated(false);
    blockTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    blockTree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    blockTree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    treeLay->addWidget(blockTree_, 1);
    leftSplit->addWidget(lswWrap);
    leftSplit->addWidget(treeWrap);
    leftSplit->setStretchFactor(0, 3);
    leftSplit->setStretchFactor(1, 2);

    // ── CENTER PRIMARY VIEWPORT: Interactive Manual VLSI Canvas ──
    canvas_ = new ManualSocCanvas(design_, selectedBlockIdx_, activeLayerIdx_, activeTool_, hSplit);

    // ── RIGHT DOCK: Block Inspector + Live Electrical HUD + Verification-Only Signoff Cockpit ──
    auto* rightPane = new QWidget;
    auto* rLay = new QVBoxLayout(rightPane);
    rLay->setContentsMargins(4, 0, 0, 0);
    rLay->setSpacing(6);

    policyBanner_ = new QLabel(rightPane);
    policyBanner_->setWordWrap(true);
    rLay->addWidget(policyBanner_);

    auto* hudBox = new QGroupBox("Live Physical && Electrical HUD", rightPane);
    auto* hudLay = new QVBoxLayout(hudBox);
    hudMetricsLabel_ = new QLabel(hudBox);
    hudMetricsLabel_->setWordWrap(true);
    hudLay->addWidget(hudMetricsLabel_);
    rLay->addWidget(hudBox);

    auto* inspBox = new QGroupBox("Selected Macro Inspector", rightPane);
    auto* inspForm = new QFormLayout(inspBox);
    inspForm->setSpacing(4);
    selBlockTitle_ = new QLabel("<b>cpu_cluster</b>", inspBox);
    blkXSpin_ = new QDoubleSpinBox(inspBox); blkXSpin_->setDecimals(0); blkXSpin_->setRange(0, 4000); blkXSpin_->setSingleStep(10);
    blkYSpin_ = new QDoubleSpinBox(inspBox); blkYSpin_->setDecimals(0); blkYSpin_->setRange(0, 4000); blkYSpin_->setSingleStep(10);
    blkWSpin_ = new QDoubleSpinBox(inspBox); blkWSpin_->setDecimals(0); blkWSpin_->setRange(40, 2000); blkWSpin_->setSingleStep(10);
    blkHSpin_ = new QDoubleSpinBox(inspBox); blkHSpin_->setDecimals(0); blkHSpin_->setRange(40, 2000); blkHSpin_->setSingleStep(10);
    blkHaloSpin_ = new QDoubleSpinBox(inspBox); blkHaloSpin_->setDecimals(0); blkHaloSpin_->setRange(0, 100); blkHaloSpin_->setSingleStep(5);
    blkDomainBox_ = new QComboBox(inspBox); blkDomainBox_->addItems({"VDD_CORE", "VDD_SRAM", "AVDD", "VDD_IO"});
    blkGuardCheck_ = new QCheckBox("P+/N-Well Guard Ring", inspBox);
    auto* rotBtn = new QPushButton("Rotate 90° (R)", inspBox);
    rotBtn->setProperty("api", "ui_manual_soc_workbench");
    inspForm->addRow("Block:", selBlockTitle_);
    inspForm->addRow("X / Y (µm):", [&] {
        auto* w = new QWidget(inspBox); auto* h = new QHBoxLayout(w); h->setContentsMargins(0,0,0,0); h->setSpacing(4);
        h->addWidget(blkXSpin_); h->addWidget(blkYSpin_); return w;
    }());
    inspForm->addRow("W / H (µm):", [&] {
        auto* w = new QWidget(inspBox); auto* h = new QHBoxLayout(w); h->setContentsMargins(0,0,0,0); h->setSpacing(4);
        h->addWidget(blkWSpin_); h->addWidget(blkHSpin_); return w;
    }());
    inspForm->addRow("Halo / Pwr:", [&] {
        auto* w = new QWidget(inspBox); auto* h = new QHBoxLayout(w); h->setContentsMargins(0,0,0,0); h->setSpacing(4);
        h->addWidget(blkHaloSpin_); h->addWidget(blkDomainBox_); return w;
    }());
    inspForm->addRow(blkGuardCheck_, rotBtn);
    rLay->addWidget(inspBox);

    // Verification-Only Signoff Cockpit (always active)
    auto* verBox = new QGroupBox("Verification-Only Signoff Cockpit", rightPane);
    auto* verGrid = new QGridLayout(verBox);
    verGrid->setSpacing(4);
    auto* openSchBtn = new QPushButton("Edit Schematic", verBox); openSchBtn->setProperty("api", "editor_open");
    auto* openLayBtn = new QPushButton("Open LayoutViewer", verBox); openLayBtn->setProperty("api", "editor_open");
    auto* ercBtn     = new QPushButton("ERC Check", verBox); ercBtn->setProperty("api", "schematic_check");
    auto* connBtn    = new QPushButton("Ratsnest Check", verBox); connBtn->setProperty("api", "layout_connectivity");
    auto* drcBtn     = new QPushButton("Run DRC", verBox); drcBtn->setProperty("api", "verify_drc");
    auto* lvsBtn     = new QPushButton("Run LVS", verBox); lvsBtn->setProperty("api", "verify_lvs");
    auto* pexBtn     = new QPushButton("Extract PEX", verBox); pexBtn->setProperty("api", "verify_extract");
    auto* view3dBtn  = new QPushButton("3D Stackup && MoM", verBox); view3dBtn->setProperty("api", "ui_layout_3d");
    auto* siBtn      = new QPushButton("SI Eye / PEX", verBox); siBtn->setProperty("api", "ui_si_eye_analyzer");
    auto* shipBtn    = new QPushButton("Ship It / GDS", verBox); shipBtn->setProperty("api", "ship_view");
    verGrid->addWidget(openSchBtn, 0, 0); verGrid->addWidget(openLayBtn, 0, 1);
    verGrid->addWidget(ercBtn,     1, 0); verGrid->addWidget(connBtn,    1, 1);
    verGrid->addWidget(drcBtn,     2, 0); verGrid->addWidget(lvsBtn,     2, 1);
    verGrid->addWidget(pexBtn,     3, 0); verGrid->addWidget(view3dBtn,  3, 1);
    verGrid->addWidget(siBtn,      4, 0); verGrid->addWidget(shipBtn,    4, 1);
    rLay->addWidget(verBox);

    // Guarded Automation Strip (Locked OFF in ManualOnly mode)
    auto* autoBox = new QGroupBox("Optional Automation (Guarded)", rightPane);
    auto* autoLay = new QVBoxLayout(autoBox);
    autoLay->setSpacing(4);
    autoPlaceBtn_ = new QPushButton(autoBox); autoPlaceBtn_->setProperty("api", "layout_place_blocks");
    autoRouteBtn_ = new QPushButton(autoBox); autoRouteBtn_->setProperty("api", "layout_route");
    autoFlowBtn_  = new QPushButton(autoBox); autoFlowBtn_->setProperty("api", "ui_stage");
    autoLay->addWidget(autoPlaceBtn_);
    autoLay->addWidget(autoRouteBtn_);
    autoLay->addWidget(autoFlowBtn_);
    rLay->addWidget(autoBox);
    rLay->addStretch(1);

    hSplit->addWidget(leftSplit);
    hSplit->addWidget(canvas_);
    auto* rightScroll = new QScrollArea(hSplit);  // on a low screen it scrolls: its last buttons are not cut off
    rightScroll->setFrameShape(QFrame::NoFrame);
    rightScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rightScroll->setWidgetResizable(true);
    rightScroll->setWidget(rightPane);
    rightScroll->setFixedWidth(std::max(335, rightPane->minimumSizeHint().width()) + style()->pixelMetric(QStyle::PM_ScrollBarExtent) + 4);
    hSplit->addWidget(rightScroll);
    hSplit->setStretchFactor(0, 0);
    hSplit->setStretchFactor(1, 1);
    hSplit->setStretchFactor(2, 0);
    hSplit->setSizes({245, 675, 350});

    // ── BOTTOM DOCK: RVE DRC/Ratsnest Browser | Manual vs Auto Stages | Signoff Log ──
    bottomTabs_ = new QTabWidget(vSplit);
    rveTable_ = new QTableWidget(0, 4, bottomTabs_);
    rveTable_->setHorizontalHeaderLabels({"Type / Rule", "Severity", "Target / Net", "Diagnostic (Click row to highlight on canvas)"});
    rveTable_->verticalHeader()->setVisible(false);
    rveTable_->verticalHeader()->setDefaultSectionSize(24);
    rveTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (int c = 0; c < 3; ++c) rveTable_->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    rveTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    bottomTabs_->addTab(rveTable_, "Live DRC && Ratsnest Navigator (RVE)");

    stageTable_ = new QTableWidget(0, 4, bottomTabs_);
    stageTable_->setHorizontalHeaderLabels({"SoC Build / Signoff Stage", "Category", "Execution Mode", "Hand-Build & Verification Workflow"});
    stageTable_->verticalHeader()->setVisible(false);
    stageTable_->verticalHeader()->setDefaultSectionSize(30);
    for (int c = 0; c < 3; ++c) stageTable_->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    stageTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    bottomTabs_->addTab(stageTable_, "Manual vs. Auto Stages");

    logBox_ = new QPlainTextEdit(bottomTabs_);
    logBox_->setReadOnly(true);
    logBox_->setPlaceholderText("Manual Full-Custom SoC command & signoff verification log...");
    bottomTabs_->addTab(logBox_, "Verification && Signoff Log");

    vSplit->addWidget(hSplit);
    vSplit->addWidget(bottomTabs_);
    vSplit->setStretchFactor(0, 1);  // what room there is goes to the drawing
    vSplit->setStretchFactor(1, 0);
    vSplit->setSizes({600, 110});
    root->addWidget(vSplit, 1);

    // ── Signal Connections ──
    connect(policyBox_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        setPolicy(idx == 0 ? SocFlowPolicy::ManualOnly : SocFlowPolicy::HybridPerStage);
    });
    connect(libEdit_, &QLineEdit::editingFinished, this, [this] { setLibrary(libEdit_->text().trimmed()); });
    connect(scaffoldBtn, &QPushButton::clicked, this, [this] { scaffoldStarterSoc(libEdit_->text().trimmed()); });
    connect(addBlockBtn, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString nm = QInputDialog::getText(this, "Add Custom SoC Macro", "Block name:", QLineEdit::Normal, "serdes_phy", &ok).trimmed();
        if (!ok || nm.isEmpty()) return;
        design_.blocks.push_back({nm, "Custom Hand Block", "Digital", "VDD_CORE", 160, 160, 180, 140, 0, 15, false, "#0284c7", true, true});
        selectedBlockIdx_ = static_cast<int>(design_.blocks.size()) - 1;
        recomputeManualSocMetricsAndDrc(design_);
        rebuildBlockTree();
        rebuildInspectorFromSelection();
        rebuildRveTable();
        updateHudAndPolicy();
        canvas_->update();
        appendLog(QStringLiteral("Added custom block '%1' to manual die floorplan.").arg(nm));
    });
    connect(commitBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        if (commitToWorkspace(&msg)) appendLog(QStringLiteral("[COMMIT] ") + msg);
    });

    connect(toolSelectBtn_, &QPushButton::clicked, this, [this] { setTool(ManualCadTool::SelectMove); });
    connect(toolWireBtn_,   &QPushButton::clicked, this, [this] { setTool(ManualCadTool::DrawWire); });
    connect(toolGuardBtn_,  &QPushButton::clicked, this, [this] { setTool(ManualCadTool::GuardRing); });
    connect(toolPinBtn_,    &QPushButton::clicked, this, [this] { setTool(ManualCadTool::PlacePin); });
    connect(toolRulerBtn_,  &QPushButton::clicked, this, [this] { setTool(ManualCadTool::Ruler); });
    connect(wireWidthSpin_, &QDoubleSpinBox::valueChanged, this, [this](double v) { canvas_->wireWidthUm = v; });
    connect(busBitsSpin_,   &QSpinBox::valueChanged, this, [this](int v) { canvas_->busBits = v; });
    connect(shieldCheck_,   &QCheckBox::toggled, this, [this](bool on) { canvas_->wireShielded = on; });
    connect(snapBox_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        const double vals[] = {1.0, 5.0, 10.0, 25.0};
        design_.snapUm = vals[std::clamp(idx, 0, 3)];
        canvas_->update();
    });
    connect(fitBtn, &QPushButton::clicked, canvas_, &ManualSocCanvas::fitView);

    connect(ovRatsnest_,   &QCheckBox::toggled, this, [this](bool on) { canvas_->showRatsnest = on; canvas_->update(); });
    connect(ovPowerMesh_,  &QCheckBox::toggled, this, [this](bool on) { canvas_->showPowerMesh = on; canvas_->update(); });
    connect(ovClockTree_,  &QCheckBox::toggled, this, [this](bool on) { canvas_->showClockTree = on; canvas_->update(); });
    connect(ovLiveDrc_,    &QCheckBox::toggled, this, [this](bool on) { canvas_->showLiveDrc = on; canvas_->update(); });
    connect(ovCongestion_, &QCheckBox::toggled, this, [this](bool on) { canvas_->showCongestion = on; canvas_->update(); });

    // LSW AV/NV/AS/NS quick buttons
    auto setAllLayers = [this](bool isVis, bool val) {
        for (auto& l : design_.layers) {
            if (isVis) l.visible = val;
            else l.selectable = val;
        }
        rebuildLswTable();
        canvas_->update();
    };
    connect(avBtn, &QToolButton::clicked, this, [=] { setAllLayers(true, true); });
    connect(nvBtn, &QToolButton::clicked, this, [=] { setAllLayers(true, false); });
    connect(asBtn, &QToolButton::clicked, this, [=] { setAllLayers(false, true); });
    connect(nsBtn, &QToolButton::clicked, this, [=] { setAllLayers(false, false); });
    connect(lswTable_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0 && row < static_cast<int>(design_.layers.size())) setActiveLayer(row);
    });

    // Bi-directional cross-probe: Tree <-> Canvas <-> Inspector
    connect(blockTree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (!item) return;
        const int idx = blockTree_->indexOfTopLevelItem(item);
        if (idx >= 0 && idx < static_cast<int>(design_.blocks.size())) {
            selectedBlockIdx_ = idx;
            rebuildInspectorFromSelection();
            canvas_->update();
        }
    });
    connect(canvas_, &ManualSocCanvas::selectionChanged, this, [this](int idx) {
        selectedBlockIdx_ = idx;
        if (idx >= 0 && idx < blockTree_->topLevelItemCount()) blockTree_->setCurrentItem(blockTree_->topLevelItem(idx));
        rebuildInspectorFromSelection();
    });
    connect(canvas_, &ManualSocCanvas::layerShortcut, this, [this](int idx) { setActiveLayer(idx); });
    connect(canvas_, &ManualSocCanvas::designEdited, this, [this](const QString& note) {
        if (!note.isEmpty()) appendLog(note);
        rebuildInspectorFromSelection();
        rebuildBlockTree();
        rebuildRveTable();
        updateHudAndPolicy();
        emit stateChanged();
    });

    // Inspector edits -> live canvas update
    auto applyInspector = [this] {
        if (syncingInspector_ || selectedBlockIdx_ < 0 || selectedBlockIdx_ >= static_cast<int>(design_.blocks.size())) return;
        auto& b = design_.blocks[static_cast<size_t>(selectedBlockIdx_)];
        b.xUm = blkXSpin_->value();
        b.yUm = blkYSpin_->value();
        b.wUm = blkWSpin_->value();
        b.hUm = blkHSpin_->value();
        b.haloUm = blkHaloSpin_->value();
        b.powerDomain = blkDomainBox_->currentText();
        b.hasGuardRing = blkGuardCheck_->isChecked();
        recomputeManualSocMetricsAndDrc(design_);
        rebuildBlockTree();
        rebuildRveTable();
        updateHudAndPolicy();
        canvas_->update();
        emit stateChanged();
    };
    for (QDoubleSpinBox* sp : {blkXSpin_, blkYSpin_, blkWSpin_, blkHSpin_, blkHaloSpin_})
        connect(sp, &QDoubleSpinBox::valueChanged, this, applyInspector);
    connect(blkDomainBox_, &QComboBox::currentIndexChanged, this, applyInspector);
    connect(blkGuardCheck_, &QCheckBox::toggled, this, applyInspector);
    connect(rotBtn, &QPushButton::clicked, this, [this] {
        if (selectedBlockIdx_ < 0 || selectedBlockIdx_ >= static_cast<int>(design_.blocks.size())) return;
        auto& b = design_.blocks[static_cast<size_t>(selectedBlockIdx_)];
        b.rotDeg = (b.rotDeg + 90) % 360;
        recomputeManualSocMetricsAndDrc(design_);
        rebuildRveTable();
        updateHudAndPolicy();
        canvas_->update();
    });

    // Click-to-highlight RVE row on canvas
    connect(rveTable_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row < 0) return;
        if (row < static_cast<int>(design_.drcIssues.size())) {
            canvas_->zoomToBox(design_.drcIssues[static_cast<size_t>(row)].boxUm);
        } else {
            const int rIdx = row - static_cast<int>(design_.drcIssues.size());
            int cur = 0;
            for (const auto& r : design_.ratsnest) {
                if (r.routed) continue;
                if (cur == rIdx) {
                    canvas_->zoomToBox(QRectF(r.p0Um, r.p1Um).normalized());
                    break;
                }
                ++cur;
            }
        }
    });

    // Always-active Verification & Signoff cockpit actions
    connect(openSchBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("editor_open", {{"library", cfg_.library}, {"cell", selectedBlockName()}, {"view", "schematic"}}, "Edit Schematic");
    });
    connect(openLayBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        commitToWorkspace(&msg);
        runSessionCmd("editor_open", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Open LayoutViewer");
    });
    connect(ercBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("schematic_check", {{"library", cfg_.library}, {"cell", selectedBlockName()}, {"view", "schematic"}}, "ERC Check");
    });
    connect(connBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("layout_connectivity", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Ratsnest / Connectivity");
    });
    connect(drcBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        commitToWorkspace(&msg);
        runSessionCmd("verify_drc", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "DRC Verification");
    });
    connect(lvsBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("verify_lvs", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "LVS Verification");
    });
    connect(pexBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("verify_extract", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "RCX / PEX Extraction");
    });
    connect(view3dBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        commitToWorkspace(&msg);
        runSessionCmd("ui_layout_3d", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}, {"tab", 0}}, "2.5D/3D Layout & MoM");
    });
    connect(siBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("ui_si_eye_analyzer", {{"tab", 0}}, "SI Eye / PEX Analyzer");
    });
    connect(shipBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        commitToWorkspace(&msg);
        runSessionCmd("ship_view", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Ship It / GDS");
    });

    // Guarded Automation actions
    connect(autoPlaceBtn_, &QPushButton::clicked, this, [this] {
        if (!automationAllowed("floorplan")) { appendLog("BLOCKED: Auto-placement is locked in Manual-Only mode."); return; }
        runSessionCmd("layout_place_blocks", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Auto-Place Blocks");
    });
    connect(autoRouteBtn_, &QPushButton::clicked, this, [this] {
        if (!automationAllowed("layout")) { appendLog("BLOCKED: Auto-routing is locked in Manual-Only mode."); return; }
        runSessionCmd("layout_route", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Auto-Route Nets");
    });
    connect(autoFlowBtn_, &QPushButton::clicked, this, [this] {
        if (!automationAllowed("layout")) { appendLog("BLOCKED: OpenROAD RTL->GDS is locked in Manual-Only mode."); return; }
        runSessionCmd("ui_stage", {{"stage", "implement"}}, "Open Implement Stage");
    });
    connect(bottomTabs_, &QTabWidget::currentChanged, this, [this](int) { emit stateChanged(); });

    rebuildLswTable();
    rebuildBlockTree();
    rebuildInspectorFromSelection();
    rebuildStageTable();
    rebuildRveTable();
    updateHudAndPolicy();
}

void ManualSocWorkbenchWidget::setPolicy(SocFlowPolicy policy) {
    cfg_.policy = policy;
    if (policyBox_) {
        QSignalBlocker b(policyBox_);
        policyBox_->setCurrentIndex(policy == SocFlowPolicy::ManualOnly ? 0 : 1);
    }
    if (policy == SocFlowPolicy::ManualOnly) {
        for (auto& s : cfg_.stages) s.manual = true;
    }
    rebuildStageTable();
    updateHudAndPolicy();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setStageManual(const QString& stageId, bool manual) {
    for (auto& s : cfg_.stages) {
        if (s.id == stageId && !s.verificationOnly) {
            s.manual = (cfg_.policy == SocFlowPolicy::ManualOnly) ? true : manual;
            break;
        }
    }
    rebuildStageTable();
    updateHudAndPolicy();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setLibrary(const QString& libraryName) {
    if (libraryName.trimmed().isEmpty()) return;
    cfg_.library = libraryName.trimmed();
    if (libEdit_ && libEdit_->text() != cfg_.library) {
        QSignalBlocker b(libEdit_);
        libEdit_->setText(cfg_.library);
    }
    refreshBlocks();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setTool(ManualCadTool tool) {
    activeTool_ = tool;
    toolSelectBtn_->setChecked(tool == ManualCadTool::SelectMove);
    toolWireBtn_->setChecked(tool == ManualCadTool::DrawWire);
    toolGuardBtn_->setChecked(tool == ManualCadTool::GuardRing);
    toolPinBtn_->setChecked(tool == ManualCadTool::PlacePin);
    toolRulerBtn_->setChecked(tool == ManualCadTool::Ruler);
    canvas_->update();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setActiveLayer(int layerIndex) {
    if (design_.layers.empty()) return;
    activeLayerIdx_ = std::clamp(layerIndex, 0, static_cast<int>(design_.layers.size()) - 1);
    if (lswTable_ && lswTable_->currentRow() != activeLayerIdx_) {
        QSignalBlocker b(lswTable_);
        lswTable_->selectRow(activeLayerIdx_);
    }
    canvas_->update();
    emit stateChanged();
}

bool ManualSocWorkbenchWidget::setActiveLayerByName(const QString& name) {
    for (size_t i = 0; i < design_.layers.size(); ++i) {
        if (design_.layers[i].name.compare(name, Qt::CaseInsensitive) == 0) {
            setActiveLayer(static_cast<int>(i));
            return true;
        }
    }
    return false;
}

bool ManualSocWorkbenchWidget::moveBlock(const QString& name, double xUm, double yUm, int rotDeg) {
    for (size_t i = 0; i < design_.blocks.size(); ++i) {
        if (design_.blocks[i].name == name) {
            design_.blocks[i].xUm = xUm;
            design_.blocks[i].yUm = yUm;
            if (rotDeg >= 0) design_.blocks[i].rotDeg = (rotDeg / 90 * 90) % 360;
            selectedBlockIdx_ = static_cast<int>(i);
            recomputeManualSocMetricsAndDrc(design_);
            rebuildBlockTree();
            rebuildInspectorFromSelection();
            rebuildRveTable();
            updateHudAndPolicy();
            canvas_->update();
            emit stateChanged();
            return true;
        }
    }
    return false;
}

bool ManualSocWorkbenchWidget::toggleGuardRing(const QString& name, bool on) {
    for (size_t i = 0; i < design_.blocks.size(); ++i) {
        if (design_.blocks[i].name == name) {
            design_.blocks[i].hasGuardRing = on;
            selectedBlockIdx_ = static_cast<int>(i);
            recomputeManualSocMetricsAndDrc(design_);
            rebuildInspectorFromSelection();
            rebuildRveTable();
            updateHudAndPolicy();
            canvas_->update();
            emit stateChanged();
            return true;
        }
    }
    return false;
}

void ManualSocWorkbenchWidget::addBlock(const QString& name, const QString& domain, double xUm, double yUm, double wUm, double hUm) {
    const QString dom = domain.isEmpty() ? QStringLiteral("Digital") : domain;
    const QString pwr = (dom == "Analog") ? QStringLiteral("AVDD") : (dom == "SRAM" ? QStringLiteral("VDD_SRAM") : QStringLiteral("VDD_CORE"));
    const QString col = (dom == "Analog") ? "#ea580c" : (dom == "SRAM" ? "#10b981" : "#0284c7");
    design_.blocks.push_back({name, "Custom Hand Block", dom, pwr, xUm, yUm, wUm, hUm, 0, 15.0, dom == "Analog", col, true, true});
    selectedBlockIdx_ = static_cast<int>(design_.blocks.size()) - 1;
    recomputeManualSocMetricsAndDrc(design_);
    rebuildBlockTree();
    rebuildInspectorFromSelection();
    rebuildRveTable();
    updateHudAndPolicy();
    canvas_->update();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::addWire(const QString& net, const QString& layerName, double widthUm, int busBits, bool shielded, const std::vector<QPointF>& pointsUm) {
    if (pointsUm.size() < 2) return;
    int gds = 30;
    for (const auto& l : design_.layers) {
        if (l.name.compare(layerName, Qt::CaseInsensitive) == 0) { gds = l.gdsLayer; break; }
    }
    ManualWireRoute w;
    w.net = net.isEmpty() ? QStringLiteral("net_hand_%1").arg(design_.wires.size() + 1) : net;
    w.layerName = layerName.isEmpty() ? QStringLiteral("M3") : layerName;
    w.gdsLayer = gds;
    w.widthUm = std::max(1.0, widthUm);
    w.busBits = std::clamp(busBits, 1, 8);
    w.shielded = shielded;
    w.pointsUm = pointsUm;
    design_.wires.push_back(w);
    recomputeManualSocMetricsAndDrc(design_);
    rebuildRveTable();
    updateHudAndPolicy();
    canvas_->update();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::addPin(const QString& name, const QString& layerName, double xUm, double yUm) {
    int gds = 30;
    for (const auto& l : design_.layers) {
        if (l.name.compare(layerName, Qt::CaseInsensitive) == 0) { gds = l.gdsLayer; break; }
    }
    design_.pins.push_back({name, layerName.isEmpty() ? QStringLiteral("M3") : layerName, gds, {xUm, yUm}});
    canvas_->update();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setOverlays(bool ratsnest, bool powerMesh, bool clockTree, bool liveDrc, bool congestion) {
    ovRatsnest_->setChecked(ratsnest);
    ovPowerMesh_->setChecked(powerMesh);
    ovClockTree_->setChecked(clockTree);
    ovLiveDrc_->setChecked(liveDrc);
    ovCongestion_->setChecked(congestion);
    emit stateChanged();
}

bool ManualSocWorkbenchWidget::scaffoldStarterSoc(const QString& libraryName) {
    if (!libraryName.trimmed().isEmpty()) cfg_.library = libraryName.trimmed();
    if (libEdit_) { QSignalBlocker b(libEdit_); libEdit_->setText(cfg_.library); }
    if (!session_) return false;
    QString msg;
    const bool ok = scaffoldManualSocHierarchy(session_->workspace(), cfg_.library.toStdString(), {}, &msg);
    if (ok) {
        appendLog(msg);
        refreshBlocks();
        emit stateChanged();
    }
    return ok;
}

bool ManualSocWorkbenchWidget::commitToWorkspace(QString* summaryOut) {
    if (!session_) return false;
    int count = 0;
    QString msg;
    const bool ok = commitManualSocToWorkspace(session_->workspace(), cfg_.library.toStdString(),
                                               cfg_.topCell.toStdString(), design_, &count, &msg);
    if (summaryOut) *summaryOut = msg;
    if (ok) {
        refreshBlocks();
        emit stateChanged();
    }
    return ok;
}

void ManualSocWorkbenchWidget::refreshBlocks() {
    if (session_) {
        const auto wsBlocks = inspectWorkspaceSocBlocks(session_->workspace(), cfg_.library.toStdString());
        for (auto& b : design_.blocks) {
            for (const auto& wb : wsBlocks) {
                if (wb.cell == b.name) {
                    b.hasSchematic = wb.hasSchematic;
                    b.hasLayout = wb.hasLayout;
                }
            }
        }
    }
    rebuildBlockTree();
}

void ManualSocWorkbenchWidget::setTab(int tabIndex) {
    bottomTabs_->setCurrentIndex(std::clamp(tabIndex, 0, bottomTabs_->count() - 1));
}

bool ManualSocWorkbenchWidget::automationAllowed(const QString& stageId) const {
    return isStageAutomationAllowed(cfg_, stageId);
}

void ManualSocWorkbenchWidget::rebuildLswTable() {
    lswTable_->setRowCount(static_cast<int>(design_.layers.size()));
    for (size_t i = 0; i < design_.layers.size(); ++i) {
        const auto& l = design_.layers[i];
        auto* nameItem = new QTableWidgetItem(QString("%1 (%2)").arg(l.name).arg(l.gdsLayer));
        QPixmap sw(12, 12);
        sw.fill(l.color);
        nameItem->setIcon(QIcon(sw));
        lswTable_->setItem(static_cast<int>(i), 0, nameItem);
        lswTable_->setItem(static_cast<int>(i), 1, new QTableWidgetItem(l.prefDir));

        auto* vCb = new QCheckBox(lswTable_);
        vCb->setChecked(l.visible);
        connect(vCb, &QCheckBox::toggled, this, [this, i](bool on) {
            design_.layers[i].visible = on;
            canvas_->update();
        });
        lswTable_->setCellWidget(static_cast<int>(i), 2, vCb);

        auto* sCb = new QCheckBox(lswTable_);
        sCb->setChecked(l.selectable);
        connect(sCb, &QCheckBox::toggled, this, [this, i](bool on) { design_.layers[i].selectable = on; });
        lswTable_->setCellWidget(static_cast<int>(i), 3, sCb);
    }
    lswTable_->selectRow(activeLayerIdx_);
}

void ManualSocWorkbenchWidget::rebuildBlockTree() {
    QSignalBlocker blk(blockTree_);
    blockTree_->clear();
    for (const auto& b : design_.blocks) {
        const QRectF r = blockFootprint(b);
        auto* item = new QTreeWidgetItem({
            b.name, b.domain, QString("%1x%2").arg(r.width(), 0, 'f', 0).arg(r.height(), 0, 'f', 0)
        });
        QPixmap sw(10, 10);
        sw.fill(b.color);
        item->setIcon(0, QIcon(sw));
        blockTree_->addTopLevelItem(item);
    }
    if (selectedBlockIdx_ >= 0 && selectedBlockIdx_ < blockTree_->topLevelItemCount())
        blockTree_->setCurrentItem(blockTree_->topLevelItem(selectedBlockIdx_));
}

void ManualSocWorkbenchWidget::rebuildInspectorFromSelection() {
    if (selectedBlockIdx_ < 0 || selectedBlockIdx_ >= static_cast<int>(design_.blocks.size())) return;
    syncingInspector_ = true;
    const auto& b = design_.blocks[static_cast<size_t>(selectedBlockIdx_)];
    selBlockTitle_->setText(QString("<b>%1</b> (R%2, %3)").arg(b.name).arg(b.rotDeg).arg(b.domain));
    blkXSpin_->setValue(b.xUm);
    blkYSpin_->setValue(b.yUm);
    blkWSpin_->setValue(b.wUm);
    blkHSpin_->setValue(b.hUm);
    blkHaloSpin_->setValue(b.haloUm);
    const int dIdx = blkDomainBox_->findText(b.powerDomain);
    if (dIdx >= 0) blkDomainBox_->setCurrentIndex(dIdx);
    blkGuardCheck_->setChecked(b.hasGuardRing);
    syncingInspector_ = false;
}

void ManualSocWorkbenchWidget::rebuildStageTable() {
    stageTable_->setRowCount(static_cast<int>(cfg_.stages.size()));
    for (size_t i = 0; i < cfg_.stages.size(); ++i) {
        const auto& s = cfg_.stages[i];
        stageTable_->setItem(static_cast<int>(i), 0, new QTableWidgetItem(s.title));
        stageTable_->setItem(static_cast<int>(i), 1, new QTableWidgetItem(s.verificationOnly ? "Verification / Signoff" : "Design / Build"));
        if (s.verificationOnly) {
            stageTable_->setItem(static_cast<int>(i), 2, new QTableWidgetItem("Verification Only (Always Active)"));
        } else if (cfg_.policy == SocFlowPolicy::ManualOnly) {
            stageTable_->setItem(static_cast<int>(i), 2, new QTableWidgetItem("Manual By Hand (Auto Locked)"));
        } else {
            auto* cb = new QComboBox(stageTable_);
            cb->addItems({"Manual (By Hand)", "Automated (Tool / OpenROAD)"});
            cb->setCurrentIndex(s.manual ? 0 : 1);
            const QString sid = s.id;
            connect(cb, &QComboBox::currentIndexChanged, this, [this, sid](int idx) { setStageManual(sid, idx == 0); });
            stageTable_->setCellWidget(static_cast<int>(i), 2, cb);
        }
        stageTable_->setItem(static_cast<int>(i), 3, new QTableWidgetItem(s.toolHint));
    }
}

void ManualSocWorkbenchWidget::rebuildRveTable() {
    int unrouted = 0;
    for (const auto& r : design_.ratsnest) if (!r.routed) ++unrouted;
    rveTable_->setRowCount(static_cast<int>(design_.drcIssues.size()) + unrouted);
    int row = 0;
    for (const auto& h : design_.drcIssues) {
        rveTable_->setItem(row, 0, new QTableWidgetItem(h.rule));
        rveTable_->setItem(row, 1, new QTableWidgetItem(h.severity));
        rveTable_->setItem(row, 2, new QTableWidgetItem(h.target));
        rveTable_->setItem(row, 3, new QTableWidgetItem(h.message));
        ++row;
    }
    for (const auto& r : design_.ratsnest) {
        if (r.routed) continue;
        const double lUm = std::abs(r.p1Um.x() - r.p0Um.x()) + std::abs(r.p1Um.y() - r.p0Um.y());
        rveTable_->setItem(row, 0, new QTableWidgetItem("OPEN.NET"));
        rveTable_->setItem(row, 1, new QTableWidgetItem("RATSNEST"));
        rveTable_->setItem(row, 2, new QTableWidgetItem(r.net));
        rveTable_->setItem(row, 3, new QTableWidgetItem(
            QStringLiteral("Unrouted flight line: %1 -> %2 (Manhattan ~%3 um) — use Wire/Bus tool (W)")
                .arg(r.fromBlock, r.toBlock).arg(lUm, 0, 'f', 0)));
        ++row;
    }
}

void ManualSocWorkbenchWidget::updateHudAndPolicy() {
    const bool allowPlace = automationAllowed("floorplan");
    const bool allowRoute = automationAllowed("layout");
    autoPlaceBtn_->setEnabled(allowPlace);
    autoRouteBtn_->setEnabled(allowRoute);
    autoFlowBtn_->setEnabled(allowRoute);
    autoPlaceBtn_->setText(allowPlace ? "Auto-Place Blocks" : "Auto-Place (Locked — Manual Mode)");
    autoRouteBtn_->setText(allowRoute ? "Auto-Route Nets" : "Auto-Route (Locked — Manual Mode)");
    autoFlowBtn_->setText(allowRoute ? "OpenROAD RTL->GDS" : "OpenROAD PnR (Locked — Manual Mode)");

    if (cfg_.policy == SocFlowPolicy::ManualOnly) {
        policyBanner_->setText(
            "<span style='color:#38bdf8;'><b>MANUAL-ONLY FULL-CUSTOM MODE</b></span> — "
            "OpenROAD &amp; auto-PnR locked OFF. All verification &amp; signoff engines remain active.");
    } else {
        policyBanner_->setText(
            "<span style='color:#fbbf24;'><b>HYBRID PER-STAGE MODE</b></span> — "
            "Mix hand-crafted macros with selective automation; signoff gates remain Verification-Only.");
    }

    int errCount = 0;
    for (const auto& h : design_.drcIssues) if (h.severity == "ERROR") ++errCount;
    const QString drcCol = errCount == 0 ? "#4ade80" : "#ff5c7a";
    hudMetricsLabel_->setText(
        QString("<b>Die:</b> %1 x %2 mm  |  <b>Macro Util:</b> %3%<br>"
                "<b>HPWL:</b> %4 mm  |  <b>Routed:</b> %5 / %6 nets<br>"
                "<b>Live DRC:</b> <span style='color:%7;'><b>%8 errors / %9 total</b></span>")
            .arg(design_.dieWidthUm / 1000.0, 0, 'f', 2).arg(design_.dieHeightUm / 1000.0, 0, 'f', 2)
            .arg(design_.macroUtilPct, 0, 'f', 1)
            .arg(design_.totalHpwlMm, 0, 'f', 2)
            .arg(design_.routedNets).arg(design_.ratsnest.size())
            .arg(drcCol).arg(errCount).arg(design_.drcIssues.size()));
}

QString ManualSocWorkbenchWidget::selectedBlockName() const {
    if (selectedBlockIdx_ >= 0 && selectedBlockIdx_ < static_cast<int>(design_.blocks.size()))
        return design_.blocks[static_cast<size_t>(selectedBlockIdx_)].name;
    return cfg_.topCell;
}

void ManualSocWorkbenchWidget::runSessionCmd(const QString& cmd, const QJsonObject& args, const QString& label) {
    if (!session_) { appendLog(QStringLiteral("[%1] No live workspace attached.").arg(label)); return; }
    const cmd::Result r = session_->call(cmd, args);
    if (r.ok) {
        const QString val = QString::fromUtf8(QJsonDocument::fromVariant(r.value.toVariant()).toJson(QJsonDocument::Compact));
        appendLog(QStringLiteral("[PASS] %1 (%2): %3").arg(label, cmd, val.left(240)));
    } else {
        appendLog(QStringLiteral("[INFO] %1 (%2): %3").arg(label, cmd, r.error));
    }
}

void ManualSocWorkbenchWidget::appendLog(const QString& msg) {
    if (logBox_) logBox_->appendPlainText(msg);
}

QJsonObject ManualSocWorkbenchWidget::stateJson() const {
    QJsonArray stArr;
    for (const auto& s : cfg_.stages) {
        stArr.append(QJsonObject{
            {"id", s.id},
            {"manual", s.manual},
            {"verificationOnly", s.verificationOnly},
            {"automationAllowed", isStageAutomationAllowed(cfg_, s.id)}
        });
    }
    QJsonArray drcArr;
    for (const auto& d : design_.drcIssues) drcArr.append(d.rule);
    const char* toolIds[] = {"select", "wire", "guard_ring", "pin", "ruler"};
    const QString activeLayer = (activeLayerIdx_ >= 0 && activeLayerIdx_ < static_cast<int>(design_.layers.size()))
                                    ? design_.layers[static_cast<size_t>(activeLayerIdx_)].name
                                    : QStringLiteral("M1");
    return QJsonObject{
        {"policy", cfg_.policy == SocFlowPolicy::ManualOnly ? "manual_only" : "hybrid"},
        {"library", cfg_.library},
        {"topCell", cfg_.topCell},
        {"tool", toolIds[static_cast<int>(activeTool_)]},
        {"activeLayer", activeLayer},
        {"tab", bottomTabs_ ? bottomTabs_->currentIndex() : 0},
        {"blockCount", static_cast<int>(design_.blocks.size())},
        {"wireCount", static_cast<int>(design_.wires.size())},
        {"pinCount", static_cast<int>(design_.pins.size())},
        {"routedNets", design_.routedNets},
        {"totalNets", static_cast<int>(design_.ratsnest.size())},
        {"liveDrcCount", static_cast<int>(design_.drcIssues.size())},
        {"drcRules", drcArr},
        {"hpwlMm", design_.totalHpwlMm},
        {"macroUtilPct", design_.macroUtilPct},
        {"autoPlaceAllowed", automationAllowed("floorplan")},
        {"autoRouteAllowed", automationAllowed("layout")},
        {"stages", stArr}
    };
}

}  // namespace app

#include "manual_soc_workbench.moc"
