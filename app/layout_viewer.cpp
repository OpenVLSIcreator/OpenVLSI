#include "app/layout_viewer.h"

#include "app/editor_items.h"
#include "app/palette.h"
#include "app/pad_ring_dialog.h"
#include "app/property_panel.h"
#include "app/tool_options.h"
#include "app/theme.h"
#include "sch/schematic.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QAction>
#include <QDockWidget>
#include <QFile>
#include <QInputDialog>
#include <QJsonArray>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QPolygonF>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <rhi/qrhi.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace app {

namespace {
constexpr int kVertex = 12;  // x, y, rgba8
constexpr int kUniforms = 80;  // mvp, opacity (std140 pads it)

QShader shader(const QString& name) {
    QFile f(name);
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

// A colour for a layer the design's tech does not name: evenly spread hues, stable per layer
QColor spread(const layout::LayerKey& k) {
    const int hue = (k.first * 137 + k.second * 61) % 360;
    return QColor::fromHsv(hue, 150, Theme::current().dark ? 235 : 170);
}

struct FlatLabelPick { const layout::FlatLabel* label = nullptr; };
FlatLabelPick nearestLabel(const layout::Flat& flat, const std::vector<LayerStyle>& styles, QPointF w, double reach) {
    FlatLabelPick out;
    double best = reach;
    for (const auto& l : flat.labels) {
        if (!styles[l.layer].visible) continue;
        const double d = std::hypot(l.x - w.x(), l.y - w.y());
        if (d <= best) {
            best = d;
            out.label = &l;
        }
    }
    return out;
}

QString engineering(double um) {
    if (std::abs(um) >= 1000) return QString::number(um / 1000, 'f', 3) + " mm";
    if (std::abs(um) >= 1) return QString::number(um, 'f', 3) + " µm";
    return QString::number(um * 1000, 'f', 1) + " nm";
}
}  // namespace

// Labels, the selection, rulers and level-limited masters, drawn over the geometry in screen space
class LayoutOverlay : public QWidget {
public:
    explicit LayoutOverlay(LayoutCanvas* c) : QWidget(c), c_(c) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const layout::Flat* flat = c_->flat();
        if (!flat) return;
        const Theme& t = Theme::current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);

        p.setPen(QPen(t.muted, 1));
        for (size_t k = 0; k + 4 <= flat->boxes.size(); k += 4) {
            const QRectF r(c_->toScreen({flat->boxes[k], flat->boxes[k + 3]}), c_->toScreen({flat->boxes[k + 2], flat->boxes[k + 1]}));
            if (r.intersects(rect())) p.drawRect(r);
        }

        if (flat->box.empty() && c_->around.empty()) {
            p.setPen(t.muted);
            p.drawText(rect(), Qt::AlignCenter, "Empty. Create > From Schematic places the devices of this cell's schematic.\nOr choose a layer on the right and press R to draw. A right click shows what else there is.");
        }

        // Labels: scale gently and drop overlapping/crowded text when zoomed out so routed geometry stays legible
        const QRectF view = rect();
        std::vector<std::pair<QPointF, const layout::FlatLabel*>> shown;
        for (const auto& l : flat->labels) {
            if (c_->styles() && !(*c_->styles())[l.layer].visible) continue;
            const QPointF at = c_->toScreen({l.x, l.y});
            if (!view.contains(at)) continue;
            shown.push_back({at, &l});
            if (shown.size() > 80) break;
        }
        if (!shown.empty() && shown.size() <= 80) {
            QFont f = font();
            f.setPixelSize(shown.size() > 36 ? 9 : shown.size() > 16 ? 10 : 11);
            p.setFont(f);
            const QFontMetrics fm(f);
            std::vector<QRectF> placed;
            placed.reserve(shown.size());
            for (const auto& [at, l] : shown) {
                const QString text = QString::fromStdString(l->text);
                const QPointF org = at + QPointF(3, -3);
                const QRectF box = QRectF(fm.boundingRect(text)).translated(org).adjusted(-2, -1, 2, 1);
                if (!view.contains(box.center())) continue;
                bool collides = false;
                for (const QRectF& other : placed) {
                    if (other.intersects(box)) {
                        collides = true;
                        break;
                    }
                }
                if (collides) continue;
                placed.push_back(box);
                p.setPen(c_->styles() ? (*c_->styles())[l->layer].color : t.ink);
                p.drawText(org, text);
            }
        }

        if (c_->mapOverlayModel && !c_->mapOverlayModel->isEmpty()) {
            const double dbuPerUm = 1.0 / c_->micronsPerDbu;
            const auto umToScreen = [this, flat, dbuPerUm](QPointF um) {
                return c_->toScreen(QPointF(um.x() * dbuPerUm - flat->originX, um.y() * dbuPerUm - flat->originY));
            };
            MapOverlayPainter::paintTiles(p, *c_->mapOverlayModel, view, umToScreen, true);
            const QRectF legendRect(14, std::max(8.0, view.height() - 108), std::min(320.0, view.width() - 28), 94);
            MapOverlayPainter::paintLegend(p, *c_->mapOverlayModel, legendRect);
        } else {
            for (const auto& [b, share] : c_->tiles) {
                const QRectF box = QRectF(c_->toScreen(b.topLeft()), c_->toScreen(b.bottomRight())).normalized();
                if (!box.intersects(view)) continue;
                QColor colour = LayoutCanvas::mapColour(share);
                colour.setAlphaF(0.6);
                p.fillRect(box, colour);
            }
            if (!c_->tiles.empty()) {  // the scale, bottom left: what the colours count
                const QRectF bar(14, view.height() - 40, 180, 12);
                p.fillRect(bar.adjusted(-8, -20, 8, 22), t.panel);
                for (int k = 0; k < 90; ++k) p.fillRect(QRectF(bar.x() + 2 * k, bar.y(), 2, bar.height()), LayoutCanvas::mapColour(k / 89.0f));
                QFont f = font();
                f.setPixelSize(11);
                p.setFont(f);
                p.setPen(t.ink);
                p.drawText(QRectF(bar.x(), bar.bottom() + 2, bar.width(), 16), Qt::AlignLeft, c_->scaleLow);
                p.drawText(QRectF(bar.x(), bar.bottom() + 2, bar.width(), 16), Qt::AlignRight, c_->scaleHigh);
            }
        }

        for (const auto& m : c_->marks) {
            QColor fill = m.color;
            fill.setAlphaF(0.45);
            p.setPen(QPen(m.color, 1.5));
            p.setBrush(fill);
            for (const QRectF& b : m.boxes) {
                const QRectF box = QRectF(c_->toScreen(b.topLeft()), c_->toScreen(b.bottomRight())).normalized();
                if (box.intersects(view)) p.drawRect(box);
            }
        }
        p.setBrush(Qt::NoBrush);

        p.setPen(QPen(t.via, 2));
        for (const QRectF& s : c_->selectedBoxes) p.drawRect(QRectF(c_->toScreen(s.topLeft()), c_->toScreen(s.bottomRight())).normalized());

        for (int k = 0; k < (int)c_->markers.size(); ++k) {
            const QRectF box = QRectF(c_->toScreen(c_->markers[k].topLeft()), c_->toScreen(c_->markers[k].bottomRight())).normalized();
            if (!box.adjusted(-8, -8, 8, 8).intersects(rect())) continue;
            const bool current = k == c_->currentMarker;
            p.setPen(QPen(t.fail, current ? 2.5 : 1));
            p.setBrush(Qt::NoBrush);
            // A marker smaller than a few pixels still shows: a cross at its place
            if (box.width() < 6 && box.height() < 6) {
                const QPointF at = box.center();
                p.drawLine(at + QPointF(-4, -4), at + QPointF(4, 4));
                p.drawLine(at + QPointF(-4, 4), at + QPointF(4, -4));
            } else {
                p.drawRect(box);
            }
        }

        if (!c_->heat.empty()) {
            p.setPen(Qt::NoPen);
            for (const auto& h : c_->heat) {
                const QPointF at = c_->toScreen(h.at);
                if (!rect().contains(at.toPoint())) continue;
                // Blue is no drop and red the worst: and bigger too, so it does not hang on colour alone
                QColor heat = QColor::fromHsvF((1.0 - h.share) * 0.66, 0.9, 1.0);
                heat.setAlphaF(0.85);
                p.setBrush(heat);
                const double r = 2.0 + 3.0 * h.share;
                p.drawEllipse(at, r, r);
            }
            p.setBrush(Qt::NoBrush);
        }

        if (!c_->pathOverlaySegs.isEmpty()) {
            const double dbuPerUm = 1.0 / c_->micronsPerDbu;
            const auto umToScreen = [this, flat, dbuPerUm](QPointF um) {
                return c_->toScreen(QPointF(um.x() * dbuPerUm - flat->originX, um.y() * dbuPerUm - flat->originY));
            };
            p.setRenderHint(QPainter::Antialiasing, true);
            for (const PathOverlaySeg& seg : c_->pathOverlaySegs) {
                const QColor col = seg.color.isValid() ? seg.color : pathRoleColor(seg.role, t);
                const QPointF sa = umToScreen(seg.fromUm);
                if (seg.isCrpMarker) {
                    QPolygonF diamond{sa + QPointF(0, -7), sa + QPointF(7, 0), sa + QPointF(0, 7), sa + QPointF(-7, 0)};
                    p.setPen(QPen(t.ink, 1.5));
                    p.setBrush(col);
                    p.drawPolygon(diamond);
                    QFont f = font();
                    f.setPixelSize(10);
                    p.setFont(f);
                    p.setPen(t.ink);
                    p.drawText(sa + QPointF(9, 4), seg.label.isEmpty() ? QString("CRP") : seg.label);
                    continue;
                }
                const QPointF sb = umToScreen(seg.toUm);
                const Qt::PenStyle style = seg.role == PathRole::LaunchClock ? Qt::DashLine
                                         : seg.role == PathRole::CaptureClock ? Qt::DotLine
                                         : Qt::SolidLine;
                p.setPen(QPen(col, seg.role == PathRole::Data ? 2.5 : 2.0, style));
                p.drawLine(sa, sb);
                p.setBrush(col);
                p.drawEllipse(sa, 2.5, 2.5);
                p.drawEllipse(sb, 2.5, 2.5);
            }
            p.setBrush(Qt::NoBrush);
            p.setRenderHint(QPainter::Antialiasing, false);
        } else if (c_->pathOverlay.size() >= 2) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(t.via, 2));
            QPolygonF line;
            for (const QPointF& w : c_->pathOverlay) line << c_->toScreen(w);
            p.drawPolyline(line);
            p.setBrush(t.via);
            for (const QPointF& s : line) p.drawEllipse(s, 2.5, 2.5);
            p.setBrush(t.pass);
            p.drawEllipse(line.first(), 4.5, 4.5);
            p.setBrush(t.fail);
            p.drawEllipse(line.last(), 4.5, 4.5);
            p.setBrush(Qt::NoBrush);
            p.setRenderHint(QPainter::Antialiasing, false);
        }

        int down = 22;
        for (const QString& title : {c_->placeTitle, c_->overlayTitle}) {
            if (title.isEmpty()) continue;
            QFont f = font();
            f.setPixelSize(12);
            p.setFont(f);
            const QRect box = p.fontMetrics().boundingRect(title).adjusted(-8, -5, 8, 5).translated(14, down);
            p.fillRect(box, t.panel);
            p.setPen(t.ink);
            p.drawText(box, Qt::AlignCenter, title);
            down += box.height() + 4;
        }

        if (!c_->flightLines.empty()) {
            QPen line(t.warn, 1);
            line.setStyle(Qt::DashLine);
            p.setPen(line);
            for (const auto& [a, b] : c_->flightLines) p.drawLine(c_->toScreen(a), c_->toScreen(b));
        }

        if (c_->rubber != LayoutCanvas::Rubber::None && !c_->rubberPoints.empty()) {
            p.setPen(QPen(t.via, 1));
            const QPointF to = c_->toScreen(c_->cursor);
            if (c_->rubber == LayoutCanvas::Rubber::Box) {
                p.drawRect(QRectF(c_->toScreen(c_->rubberPoints[0]), to).normalized());
            } else if (c_->rubber == LayoutCanvas::Rubber::Ghost) {
                const QPointF by = c_->cursor - c_->rubberPoints[0];
                if (c_->ghostLine) p.drawLine(c_->toScreen(c_->rubberPoints[0]), to);
                for (const QRectF& g : c_->ghost) p.drawRect(QRectF(c_->toScreen(g.topLeft() + by), c_->toScreen(g.bottomRight() + by)).normalized());
            } else {
                QPolygonF line;
                for (const QPointF& w : c_->rubberPoints) line << c_->toScreen(w);
                line << to;
                if (c_->rubber == LayoutCanvas::Rubber::Closed) line << c_->toScreen(c_->rubberPoints[0]);
                p.drawPolyline(line);
            }
        }

        p.setRenderHint(QPainter::Antialiasing);
        const auto ruler = [&](QPointF a, QPointF b) {
            const QPointF sa = c_->toScreen(a), sb = c_->toScreen(b);
            p.setPen(QPen(t.warn, 1));
            p.drawLine(sa, sb);
            for (const QPointF& e : {sa, sb}) p.drawEllipse(e, 2.5, 2.5);
            const double dx = (b.x() - a.x()) * c_->micronsPerDbu, dy = (b.y() - a.y()) * c_->micronsPerDbu;
            QFont f = font();
            f.setPixelSize(11);
            p.setFont(f);
            p.drawText((sa + sb) / 2 + QPointF(5, -5), engineering(std::hypot(dx, dy)));
        };
        for (const auto& [a, b] : c_->rulers) ruler(a, b);
        if (c_->rulerStart) ruler(*c_->rulerStart, c_->cursor);
    }

private:
    LayoutCanvas* c_;
};

LayoutCanvas::LayoutCanvas(QWidget* parent) : QRhiWidget(parent), overlay_(new LayoutOverlay(this)) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(200, 150);
    setAccessibleName("Layout canvas");
    setAccessibleDescription("The layout. Its contents are readable through the layout_view_state and layout_objects_get commands");
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { changed(); });
}

LayoutCanvas::~LayoutCanvas() = default;

void LayoutCanvas::changed() {
    update();
    overlay_->update();
}

void LayoutCanvas::setScene(const layout::Flat* flat, const std::vector<LayerStyle>* styles) {
    // The scene's origin moves with its box, and everything the canvas holds is relative to it: what stays put is the design
    if (flat_ == flat && hasOrigin_ && (originX_ != flat->originX || originY_ != flat->originY)) {
        const QPointF by(originX_ - flat->originX, originY_ - flat->originY);
        cx_ += by.x();
        cy_ += by.y();
        for (auto& [a, b] : rulers) {
            a += by;
            b += by;
        }
        if (rulerStart) *rulerStart += by;
        for (QPointF& p : rubberPoints) p += by;
        for (QRectF& g : ghost) g.translate(by);
        for (QPointF& p : pathOverlay) p += by;
        for (auto& h : heat) h.at += by;
        for (auto& tile : tiles) tile.first.translate(by);
    }
    originX_ = flat->originX;
    originY_ = flat->originY;
    hasOrigin_ = true;
    flat_ = flat;
    styles_ = styles;
    dirty_ = true;
    if (!moved_) fit();
    changed();
}

void LayoutCanvas::geometryChanged() {
    dirty_ = true;
    changed();
}

void LayoutCanvas::visibilityChanged() { changed(); }

void LayoutCanvas::fit() {
    if (!flat_ || flat_->box.empty()) return;
    const double w = flat_->box.x1 - flat_->box.x0, h = flat_->box.y1 - flat_->box.y0;
    scale_ = 0.92 * std::min(width() / std::max(w, 1.0), height() / std::max(h, 1.0));
    cx_ = (flat_->box.x0 + flat_->box.x1) / 2 - flat_->originX;
    cy_ = (flat_->box.y0 + flat_->box.y1) / 2 - flat_->originY;
    moved_ = false;
    changed();
}

void LayoutCanvas::zoomTo(double x0, double y0, double x1, double y1) {
    if (!flat_) return;
    const double w = std::max(x1 - x0, 1.0), h = std::max(y1 - y0, 1.0);
    scale_ = std::min(width() / w, height() / h);
    cx_ = (x0 + x1) / 2 - flat_->originX;
    cy_ = (y0 + y1) / 2 - flat_->originY;
    moved_ = true;
    changed();
}

void LayoutCanvas::lookAt(QPointF at, double scale) {
    if (!flat_) return;
    scale_ = scale;
    cx_ = at.x() - flat_->originX;
    cy_ = at.y() - flat_->originY;
    moved_ = true;
    changed();
}

QPointF LayoutCanvas::toWorld(QPointF px) const {
    return {cx_ + (px.x() - width() / 2.0) / scale_, cy_ - (px.y() - height() / 2.0) / scale_};
}

QPointF LayoutCanvas::toScreen(QPointF w) const {
    return {width() / 2.0 + (w.x() - cx_) * scale_, height() / 2.0 - (w.y() - cy_) * scale_};
}

void LayoutCanvas::zoomBy(double factor, QPointF about) {
    const QPointF before = toWorld(about);
    moved_ = true;
    scale_ *= factor;
    const QPointF after = toWorld(about);
    cx_ += before.x() - after.x();
    cy_ += before.y() - after.y();
    changed();
}

void LayoutCanvas::panBy(QPointF px) {
    moved_ = true;
    cx_ -= px.x() / scale_;
    cy_ += px.y() / scale_;
    changed();
}

void LayoutCanvas::resizeEvent(QResizeEvent* e) {
    QRhiWidget::resizeEvent(e);
    overlay_->setGeometry(rect());
    if (!moved_) fit();
}

void LayoutCanvas::mousePressEvent(QMouseEvent* e) {
    setFocus();
    if (e->button() != Qt::LeftButton && e->button() != Qt::MiddleButton) return;  // a right one opens the menu
    button_ = e->button();
    dragFrom_ = e->position().toPoint();
    pressAt_ = dragFrom_.value();
    dragged_ = false;
}

void LayoutCanvas::mouseMoveEvent(QMouseEvent* e) {
    cursor = toWorld(e->position());
    emit moved(cursor);
    if (dragFrom_) {
        const QPoint at = e->position().toPoint();
        if ((at - pressAt_).manhattanLength() > 3) dragged_ = true;
        if (dragged_ && button_ == Qt::LeftButton && dragSelects) {
            rubber = Rubber::Box;
            rubberPoints = {toWorld(pressAt_)};
        } else if (dragged_) {
            panBy(at - *dragFrom_);
        }
        dragFrom_ = at;
    }
    if (rulerStart || rubber != Rubber::None) overlay_->update();
}

void LayoutCanvas::mouseReleaseEvent(QMouseEvent* e) {
    if (!dragFrom_ || e->button() != button_) return;
    dragFrom_.reset();
    if (std::exchange(swallowRelease_, false) && !dragged_) return;
    const bool extend = e->modifiers() & Qt::ShiftModifier;
    if (!dragged_) {
        if (button_ == Qt::LeftButton) emit clicked(toWorld(e->position()), extend);
    } else if (button_ == Qt::LeftButton && dragSelects) {
        rubber = Rubber::None;
        rubberPoints.clear();
        emit boxed(QRectF(toWorld(pressAt_), toWorld(e->position())).normalized(), extend);
        overlay_->update();
    }
}

void LayoutCanvas::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    mousePressEvent(e);       // it may be the start of a drag
    swallowRelease_ = true;   // the double click is this press: its release is not one more
    emit doubleClicked(toWorld(e->position()), e->modifiers() & Qt::ShiftModifier);
}

void LayoutCanvas::contextMenuEvent(QContextMenuEvent* e) { emit menuRequested(toWorld(e->pos()), e->globalPos()); }

void LayoutCanvas::keyPressEvent(QKeyEvent* e) {  // the arrows move the window by a quarter of itself
    const int dx = (e->key() == Qt::Key_Left) - (e->key() == Qt::Key_Right), dy = (e->key() == Qt::Key_Up) - (e->key() == Qt::Key_Down);
    if (!dx && !dy) return QRhiWidget::keyPressEvent(e);
    panBy({dx * width() / 4.0, dy * height() / 4.0});
}

void LayoutCanvas::refreshOverlay() { overlay_->update(); }

void LayoutCanvas::wheelEvent(QWheelEvent* e) {
    // A trackpad scrolls (its pinch arrives as a gesture); a mouse wheel, or Ctrl with either, zooms. Only a trackpad's scroll has a
    // phase: macOS gives a mouse wheel a pixel delta too, so that alone would pan where the wheel should zoom.
    if (e->phase() != Qt::NoScrollPhase && !(e->modifiers() & Qt::ControlModifier)) panBy(e->pixelDelta());
    else zoomBy(std::pow(1.0015, e->angleDelta().y()), e->position());
    e->accept();
}

bool LayoutCanvas::event(QEvent* e) {
    if (e->type() == QEvent::NativeGesture) {
        auto* g = static_cast<QNativeGestureEvent*>(e);
        if (g->gestureType() == Qt::ZoomNativeGesture) {
            zoomBy(1.0 + g->value(), g->position());
            return true;
        }
    }
    return QRhiWidget::event(e);
}

void LayoutCanvas::releaseResources() {
    lines_.reset();
    triangles_.reset();
    srb_.reset();
    lineSrb_.reset();
    ubuf_.reset();
    lineBuf_.reset();
    vbuf_.reset();
    rhi_ = nullptr;
    dirty_ = true;
}

void LayoutCanvas::initialize(QRhiCommandBuffer*) {
    if (rhi_ != rhi()) releaseResources();
    if (lines_) return;
    rhi_ = rhi();
    const auto makeUniforms = [&](std::unique_ptr<QRhiBuffer>& buf, std::unique_ptr<QRhiShaderResourceBindings>& srb) {
        buf.reset(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, kUniforms));
        buf->create();
        srb.reset(rhi_->newShaderResourceBindings());
        srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, buf.get())});
        srb->create();
    };
    makeUniforms(ubuf_, srb_);
    makeUniforms(lineBuf_, lineSrb_);
    QRhiVertexInputLayout layout;
    layout.setBindings({{kVertex}});
    layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}, {0, 1, QRhiVertexInputAttribute::UNormByte4, 2 * sizeof(float)}});
    auto make = [&](QRhiGraphicsPipeline::Topology t) {
        std::unique_ptr<QRhiGraphicsPipeline> p(rhi_->newGraphicsPipeline());
        p->setTopology(t);
        p->setShaderStages({{QRhiShaderStage::Vertex, shader(":/shaders/layout.vert.qsb")},
                            {QRhiShaderStage::Fragment, shader(":/shaders/layout.frag.qsb")}});
        QRhiGraphicsPipeline::TargetBlend blend;  // the fragment shader premultiplies
        blend.enable = true;
        blend.srcColor = QRhiGraphicsPipeline::One;
        blend.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
        blend.srcAlpha = QRhiGraphicsPipeline::One;
        blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
        p->setTargetBlends({blend});
        p->setVertexInputLayout(layout);
        p->setShaderResourceBindings(srb_.get());
        p->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
        p->setSampleCount(sampleCount());
        p->create();
        return p;
    };
    lines_ = make(QRhiGraphicsPipeline::Lines);
    triangles_ = make(QRhiGraphicsPipeline::Triangles);
    dirty_ = true;
}

void LayoutCanvas::render(QRhiCommandBuffer* cb) {
    QRhiResourceUpdateBatch* u = rhi_->nextResourceUpdateBatch();
    if (dirty_ && flat_ && styles_) {
        // ponytail: every vertex carries its layer's colour, 12 bytes each, and a colour or theme change re-uploads. A shape
        // is about 170 bytes on the GPU, so 1e7 shapes is 1.7 GB; levels of detail are the upgrade for chips of that size.
        quint64 vertices = 0;
        for (const auto& l : flat_->layers) vertices += (l.tri.size() + l.line.size()) / 2;
        for (const auto& a : around) vertices += (a.tri.size() + a.line.size()) / 2;
        QByteArray bytes((qsizetype)(vertices * kVertex), Qt::Uninitialized);
        char* out = bytes.data();
        fills_.assign(flat_->layers.size(), {});
        outlines_.assign(flat_->layers.size(), {});
        quint32 at = 0;
        // A layer that covers the chip (a well, a metal's fill) must not wash out the ones that draw the design:
        // its fill fades with its coverage, and the outlines keep it readable.
        std::vector<double> covered(flat_->layers.size(), 0.0);
        for (const auto& s : flat_->shapes) covered[s.layer] += (double)(s.x1 - s.x0) * (double)(s.y1 - s.y0);
        const double chip = flat_->box.empty() ? 1.0 : std::max(1.0, (flat_->box.x1 - flat_->box.x0) * (flat_->box.y1 - flat_->box.y0));
        const double strongest = Theme::current().dark ? 0.30 : 0.34;
        auto put = [&](const std::vector<float>& xy, const QColor& c, float alpha) {
            const unsigned char rgba[4] = {(unsigned char)c.red(), (unsigned char)c.green(), (unsigned char)c.blue(), (unsigned char)(alpha * 255)};
            for (size_t k = 0; k + 1 < xy.size(); k += 2) {
                memcpy(out, &xy[k], 8);
                memcpy(out + 8, rgba, 4);
                out += kVertex;
            }
        };
        for (size_t k = 0; k < flat_->layers.size(); ++k) {
            const QColor c = (*styles_)[k].color;
            fills_[k] = {at, (quint32)(flat_->layers[k].tri.size() / 2)};
            put(flat_->layers[k].tri, c, (float)std::max(0.05, strongest / (1.0 + 4.0 * covered[k] / chip)));
            at += fills_[k].count;
            outlines_[k] = {at, (quint32)(flat_->layers[k].line.size() / 2)};
            put(flat_->layers[k].line, c, 0.95f);
            at += outlines_[k].count;
        }
        aroundFills_.assign(around.size(), {});
        aroundLines_.assign(around.size(), {});
        for (size_t k = 0; k < around.size(); ++k) {
            aroundFills_[k] = {at, (quint32)(around[k].tri.size() / 2)};
            put(around[k].tri, around[k].color, 0.07f);
            at += aroundFills_[k].count;
            aroundLines_[k] = {at, (quint32)(around[k].line.size() / 2)};
            put(around[k].line, around[k].color, 0.3f);
            at += aroundLines_[k].count;
        }
        if (!vbuf_ || (quint64)vbuf_->size() < (quint64)bytes.size()) {
            vbuf_.reset(rhi_->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, (quint32)std::max<qsizetype>(bytes.size(), 16)));
            vbuf_->create();
        }
        if (!bytes.isEmpty()) u->uploadStaticBuffer(vbuf_.get(), 0, (quint32)bytes.size(), bytes.constData());
        dirty_ = false;
    }
    const float w = width() / (float)scale_, h = height() / (float)scale_;
    QMatrix4x4 mvp = rhi_->clipSpaceCorrMatrix();
    mvp.ortho((float)cx_ - w / 2, (float)cx_ + w / 2, (float)cy_ - h / 2, (float)cy_ + h / 2, -1, 1);
    u->updateDynamicBuffer(ubuf_.get(), 0, 64, mvp.constData());
    u->updateDynamicBuffer(lineBuf_.get(), 0, 64, mvp.constData());
    // The mean spacing of shapes on screen: at about 8 pixels outlines are whole, and they fade below it
    float outline = 1.0f;
    if (flat_ && !flat_->shapes.empty() && !flat_->box.empty()) {
        const double area = (flat_->box.x1 - flat_->box.x0) * (flat_->box.y1 - flat_->box.y0);
        outline = (float)std::clamp(scale_ * std::sqrt(area / flat_->shapes.size()) / 8.0, 0.1, 1.0);
    }
    const float whole = 1.0f;
    u->updateDynamicBuffer(ubuf_.get(), 64, 4, &whole);
    u->updateDynamicBuffer(lineBuf_.get(), 64, 4, &outline);

    const QSize size = renderTarget()->pixelSize();
    cb->beginPass(renderTarget(), Theme::current().canvas, {1.0f, 0}, u);
    cb->setViewport({0, 0, (float)size.width(), (float)size.height()});
    if (vbuf_ && styles_) {
        const QRhiCommandBuffer::VertexInput in(vbuf_.get(), 0);
        const auto pass = [&](QRhiGraphicsPipeline* pipeline, QRhiShaderResourceBindings* srb, const std::vector<Range>& ranges, const std::vector<Range>& outside) {
            cb->setGraphicsPipeline(pipeline);
            cb->setShaderResources(srb);
            cb->setVertexInput(0, 1, &in);
            for (size_t k = 0; k < outside.size() && k < around.size(); ++k)
                if ((!layerShown || layerShown(around[k].key)) && outside[k].count) cb->draw(outside[k].count, 1, outside[k].first);
            for (size_t k = 0; k < ranges.size(); ++k)
                if ((*styles_)[k].visible && ranges[k].count) cb->draw(ranges[k].count, 1, ranges[k].first);
        };
        pass(triangles_.get(), srb_.get(), fills_, aroundFills_);
        pass(lines_.get(), lineSrb_.get(), outlines_, aroundLines_);
    }
    cb->endPass();
}

// What each tool can be told, by its name in layout_view_tool
static std::map<QString, std::vector<ToolOption>> knownOptions() {
    using O = ToolOption;
    const auto angle = [](const char* standard) { return O{"angle", "Angle", O::Choice, standard, "how it runs from the last point: right angles, those and diagonals, or any", {"right", "diagonal", "any"}}; };
    const O text{"text", "Text", O::Text, "", "what it says", {}}, net{"text", "Net", O::Text, "", "the net it names", {}};
    return {{"path", {{"width", "Width (µm)", O::Microns, "", "blank: the least the metal may have", {}}, {"ends", "Ends", O::Choice, "extended", "past its last points by half its width, or flush with them", {"extended", "flush"}}, angle("right")}},
            {"polygon", {angle("any")}},
            {"via", {{"columns", "Columns", O::Count, "1", "cuts side by side", {}}, {"rows", "Rows", O::Count, "1", "cuts one over the other", {}}}},
            {"label", {text}},
            {"pin", {net}},
            {"instance", {{"columns", "Columns", O::Count, "1", "an array's", {}}, {"rows", "Rows", O::Count, "1", "an array's", {}},
                          {"column_pitch", "Column pitch (µm)", O::Microns, "", "from one to the next; blank: side by side by the cell's boundary", {}}, {"row_pitch", "Row pitch (µm)", O::Microns, "", "blank: one on the other", {}}}},
            {"move", {angle("any")}},
            {"copy", {{"copies", "Copies", O::Count, "1", "each as far from the last as the first from what is copied", {}}, angle("any")}}};
}

LayoutViewer::LayoutViewer(Session& session, const QString& lib, const QString& cell, const QString& view, QWidget* parent)
    : QMainWindow(parent, Qt::Window), session_(session), lib_(lib), cell_(cell), view_(view), canvas_(new LayoutCanvas(this)), panel_(new PropertyPanel(this)),
      options_(new ToolOptions(canvas_, knownOptions())) {
    setWindowTitle("Layout: " + lib + " " + cell + " " + view);
    setCentralWidget(canvas_);
    setFocusProxy(canvas_);

    auto* dock = new QDockWidget("Layers", this);
    dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    auto* panel = new QWidget(dock);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layerFilter_ = new QLineEdit(panel);
    layerFilter_->setPlaceholderText("Filter layers");
    layerFilter_->setClearButtonEnabled(true);
    layerTree_ = new QTreeWidget(panel);
    layerTree_->setHeaderHidden(true);
    layerTree_->setRootIsDecorated(false);
    layerTree_->setIconSize({14, 14});
    auto* filterRow = new QVBoxLayout;
    filterRow->setContentsMargins(4, 4, 4, 4);
    filterRow->setSpacing(0);
    filterRow->addWidget(layerFilter_);
    layout->addLayout(filterRow);
    layout->addWidget(layerTree_, 1);
    panel->setMinimumWidth(210);
    dock->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, dock);

    addDockWidget(Qt::RightDockWidgetArea, panel_);
    panel_->setVisible(PropertyPanel::wanted());
    connect(panel_, &PropertyPanel::edited, this, &LayoutViewer::setProperty);
    connect(panel_, &PropertyPanel::toggled, this, &LayoutViewer::refreshPanel);

    markerDock_ = new QDockWidget("Markers", this);
    markerDock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
    markerTree_ = new QTreeWidget(markerDock_);
    markerTree_->setHeaderHidden(true);
    markerTree_->setWordWrap(true);  // (a rule in its deck's words is longer than the dock is wide)
    markerTree_->setIndentation(12);
    markerTree_->setAccessibleName("What the check found");
    markerDock_->setWidget(markerTree_);
    addDockWidget(Qt::RightDockWidgetArea, markerDock_);
    markerDock_->hide();
    connect(markerTree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) {
        if (i && i->data(0, Qt::UserRole).isValid()) showMarker(i->data(0, Qt::UserRole).toInt());
    });
    // An LVS marker of a net or a device cross-probes to the schematic and waveforms
    auto* probe = new QAction("Cross-Probe in Schematic && Waveforms", markerTree_);
    probe->setProperty("api", "cross_probe");
    markerTree_->addAction(probe);
    markerTree_->setContextMenuPolicy(Qt::ActionsContextMenu);
    connect(probe, &QAction::triggered, this, [this] {
        const QTreeWidgetItem* i = markerTree_->currentItem();
        const QString net = i ? i->data(0, Qt::UserRole + 1).toString() : QString(), instance = i ? i->data(0, Qt::UserRole + 2).toString() : QString();
        if (instance.isEmpty() && net.isEmpty()) return hint("Choose a net or a device that LVS found in the schematic");
        QJsonObject a{{"library", lib_}, {"cell", cell_}, {"schematic_view", markerReport_["schematic_view"].toString("schematic")}, {"open", true}};
        if (!instance.isEmpty()) a["instance"] = instance;
        if (!net.isEmpty()) a["net"] = net;
        const cmd::Result r = session_.call("cross_probe", a);
        hint(r.ok ? "Cross-probed " + (instance.isEmpty() ? net : instance) : r.error);
    });

    status_ = new QLabel(this);
    position_ = new QLabel(this);
    statusBar()->addWidget(status_, 1);
    statusBar()->addPermanentWidget(position_);

    connect(layerFilter_, &QLineEdit::textChanged, this, [this](const QString& q) {
        for (int k = 0; k < layerTree_->topLevelItemCount(); ++k) {
            auto* i = layerTree_->topLevelItem(k);
            i->setHidden(!q.isEmpty() && !i->text(0).contains(q, Qt::CaseInsensitive));
        }
    });
    connect(layerTree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* i) {
        const layout::LayerKey key{i->data(0, Qt::UserRole).toPoint().x(), i->data(0, Qt::UserRole).toPoint().y()};
        shown_[key] = i->checkState(0) == Qt::Checked;
        for (size_t k = 0; k < flat_.layers.size(); ++k)
            if (flat_.layers[k].key == key) {
                styles_[k].visible = shown_[key];
                canvas_->visibilityChanged();
            }
    });
    connect(layerTree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) {
        if (i) current_ = layout::LayerKey{i->data(0, Qt::UserRole).toPoint().x(), i->data(0, Qt::UserRole).toPoint().y()};
    });
    connect(&session_, &Session::changed, this, [this] { reloadIfChanged(); });
    // Two quick clicks end a path or polygon. To every other tool they are two clicks: a reference point right after selecting at
    // the same place must not be lost
    connect(canvas_, &LayoutCanvas::doubleClicked, this, [this](QPointF w, bool extend) {
        if ((tool_ == Tool::Path || tool_ == Tool::Polygon) && !points_.empty()) finishTool();
        else click(w, extend);
    });
    connect(canvas_, &LayoutCanvas::moved, this, [this](QPointF w) {
        if (tool_ != Tool::Select) canvas_->cursor = worldOf(held(snapped(w)));
        const double um = canvas_->micronsPerDbu;
        const double xu = (w.x() + flat_.originX) * um;
        const double yu = (w.y() + flat_.originY) * um;
        position_->setText(QString("%1, %2 µm  |  %3  |  sel %4")
                               .arg(xu, 0, 'f', 3)
                               .arg(yu, 0, 'f', 3)
                               .arg(nameOf(tool_))
                               .arg(selection_.size()));
    });
    connect(canvas_, &LayoutCanvas::clicked, this, [this](QPointF w, bool extend) { click(w, extend); });
    connect(canvas_, &LayoutCanvas::boxed, this, [this](QRectF w, bool extend) {
        const int n = select({}, {}, {}, w, extend ? "add" : "replace");
        hint(QString("%1 selected").arg(n));
    });
    connect(canvas_, &LayoutCanvas::menuRequested, this, [this](QPointF w, QPoint at) { itemsFor(this, underPointer(w))->popup(at); });
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] {
        buildStyles();
        fillLayers();
        canvas_->geometryChanged();
    });

    canvas_->layerShown = [this](const layout::LayerKey& k) {
        const auto it = shown_.find(k);
        return it == shown_.end() || it->second;
    };
    connect(options_, &ToolOptions::refused, this, &LayoutViewer::hint);
    connect(options_, &ToolOptions::changed, this, [this] { if (tool_ == Tool::Instance) carryInstance(); });

    buildMenus();
    reload();
}

QString LayoutViewer::nameOf(Tool t) {
    static const char* names[] = {"select", "ruler", "rect", "path", "polygon", "label", "pin", "via", "instance", "move", "copy", "stretch", "paste", "mark_net", "mark_path"};
    return names[(int)t];
}

void LayoutViewer::setToolText(const QString& text) {
    options_->set("label", "text", text);
    options_->set("pin", "text", text);
}

void LayoutViewer::buildMenus() {
    // One table: the menu bar, the right-click menu (what each is for), the shortcuts and ui_actions all come of it
    const auto add = [this](QMenu* m, const QString& text, const QKeySequence& key, const char* command, int for_, std::function<void()> fn) { return addItem(this, m, text, key, command, for_, std::move(fn)); };
    QMenu* edit = menuBar()->addMenu("&Edit");
    add(edit, "Undo", QKeySequence("U"), "edit_undo", on::Nothing, [this] { undo(); });
    add(edit, "Redo", QKeySequence("Shift+U"), "edit_redo", on::Nothing, [this] { redo(); });
    edit->addSeparator();
    add(edit, "Move", QKeySequence("M"), "layout_view_tool", on::Object, [this] { startTool(Tool::Move); });
    add(edit, "Copy", QKeySequence("C"), "layout_view_tool", on::Object, [this] { startTool(Tool::Copy); });
    add(edit, "Stretch", QKeySequence("S"), "layout_view_tool", on::Shape, [this] { startTool(Tool::Stretch); });
    add(edit, "Rotate", QKeySequence("Shift+O"), "layout_view_turn", on::Object | on::Tool, [this] { turn("R90"); });
    add(edit, "Flip Left to Right", {}, "layout_view_turn", on::Object | on::Tool, [this] { turn("MY"); });
    add(edit, "Flip Top to Bottom", {}, "layout_view_turn", on::Object | on::Tool, [this] { turn("MX"); });
    edit->addSeparator();
    add(edit, "Cut", QKeySequence::Cut, "layout_view_cut", on::Object, [this] { cut(); });
    add(edit, "Copy to Clipboard", QKeySequence::Copy, "layout_view_copy", on::Object, [this] { copy(); });
    add(edit, "Paste", QKeySequence::Paste, "layout_view_paste", on::Nothing, [this] { startPaste(); });
    const auto chosen = [this](bool instances) {
        QJsonArray out;
        for (const int64_t id : selection_)
            if ((id < 0) == instances) out.append(double(id < 0 ? -id : id));
        return out;
    };
    // A form on a command that changes this layout, then the layout again
    const auto changeForm = [this](const char* command, QJsonObject prefill) {
        prefill["library"] = lib_;
        prefill["cell"] = cell_;
        prefill["view"] = view_;
        CommandForm form(*session_.registry().find(command), prefill, this);
        if (form.exec() != QDialog::Accepted) return;
        QJsonObject args;
        QString error;
        if (!form.arguments(&args, &error)) return hint(error);
        change(command, args);
    };
    add(edit, "Merge", QKeySequence("Shift+M"), "layout_merge", on::Shape | on::Several, [this, chosen] {
        const QJsonArray shapes = chosen(false);
        if (shapes.isEmpty()) return hint("Merge: select the shapes to join first.");
        if (change("layout_merge", {{"shapes", shapes}})) hint(QString("%1 shapes joined into %2").arg(shapes.size()).arg(selection_.size()));
    });
    add(edit, "Size…", {}, "layout_size", on::Shape | on::Several, [this, chosen, changeForm] {
        const QJsonArray shapes = chosen(false);
        if (shapes.isEmpty()) return hint("Size: select the shapes to grow or shrink first.");
        changeForm("layout_size", {{"shapes", shapes}});
    });
    add(edit, "Chop…", QKeySequence("Shift+S"), "layout_chop", on::Shape, [this, chosen, changeForm] {
        const QJsonArray shapes = chosen(false);
        if (shapes.isEmpty()) return hint("Chop: select the rectangles to cut first.");
        changeForm("layout_chop", {{"shapes", shapes}});
    });
    // Both keys on one action: a hidden action's shortcut does not fire
    add(edit, "Delete", QKeySequence::Delete, "layout_view_delete", on::Object, [this] { deleteSelection(); })->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    add(edit, "Properties", QKeySequence("Q"), "layout_view_properties", on::Object, [this] { panel_->toggle(panel_->isHidden()); });
    finish_ = add(edit, "Finish", QKeySequence(Qt::Key_Return), "layout_view_finish", on::Tool, [this] { finishTool(); });
    finish_->setEnabled(false);  // or its Return would not reach a field being typed in
    finish_->setShortcuts({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    add(edit, "Tool Options", QKeySequence("F3"), "layout_view_options", on::Tool, [this] { if (!options_->take()) hint("Tool options: start a tool that has some first: a path, a via, an instance, Copy"); });
    add(edit, "Cancel", QKeySequence(Qt::Key_Escape), "layout_view_cancel", on::Tool, [this] { cancelTool(); });
    QMenu* selectMenu = menuBar()->addMenu("&Select");
    add(selectMenu, "Select All", QKeySequence::SelectAll, "layout_view_choose", on::Nothing, [this] { select({}); });
    add(selectMenu, "Select Nothing", QKeySequence("Ctrl+D"), "layout_view_choose", 0, [this] { selectIds({}); });
    add(selectMenu, "Invert Selection", {}, "layout_view_choose", 0, [this] { select({}, {}, {}, {}, "invert"); });
    add(selectMenu, "All Instances", {}, "layout_view_choose", 0, [this] { select("instance"); });
    add(selectMenu, "All Shapes", {}, "layout_view_choose", 0, [this] { select("shape"); });
    add(selectMenu, "All Labels", {}, "layout_view_choose", 0, [this] { select("text"); });
    add(selectMenu, "All on This Layer", {}, "layout_view_choose", on::Shape | on::Label, [this] {
        const auto layer = selection_.empty() ? current_ : layerSelected();
        if (!layer) return hint("Select a shape on the layer, or choose one in the layer panel");
        hint(QString("%1 selected").arg(select({}, {}, layer)));
    });
    add(selectMenu, "Find…", QKeySequence("Ctrl+Shift+F"), "layout_view_choose", on::Nothing, [this] {
        const QString name = QInputDialog::getText(this, "Find", "Name of a placed cell or text (* for any):");
        if (name.isEmpty()) return;
        if (const int n = select({}, name)) fitSelection(), hint(QString("Found %1").arg(n));
        else hint("Nothing here is named " + name);
    });
    QMenu* create = menuBar()->addMenu("&Create");
    add(create, "Rectangle", QKeySequence("R"), "layout_view_tool", on::Nothing, [this] { startTool(Tool::Rect); });
    add(create, "Path", QKeySequence("P"), "layout_view_tool", on::Nothing, [this] { startTool(Tool::Path); });
    add(create, "Polygon", QKeySequence("Shift+P"), "layout_view_tool", on::Nothing, [this] { startTool(Tool::Polygon); });
    add(create, "Via", QKeySequence("O"), "layout_view_tool", on::Nothing, [this] { startTool(Tool::Via); });
    add(create, "Label…", QKeySequence("L"), "layout_view_tool", on::Nothing, [this] { askLabel(Tool::Label); });
    add(create, "Pin…", QKeySequence("Ctrl+P"), "layout_view_tool", on::Nothing, [this] { askLabel(Tool::Pin); });
    create->addSeparator();
    add(create, "Instance…", QKeySequence("I"), "layout_view_tool", on::Nothing, [this] { askPlaceInstance(); });
    // The shortest gate the process's kit allows, in database units
    const auto shortest = [this] {
        const double um = canvas_->micronsPerDbu;
        for (const auto& d : session_.call("layout_devices", {{"library", lib_}}).value.toArray())
            if (d.toObject()["make"] == "transistor") return std::round(d.toObject()["min_l_um"].toDouble() / um);
        return std::round(0.13 / um);
    };
    add(create, "From Schematic", {}, "layout_generate", on::Nothing, [this] {
        const cmd::Result r = session_.call("layout_generate", {{"library", lib_}, {"cell", cell_}, {"view", view_}});
        if (!r.ok) return hint(r.error);
        reload();
        canvas_->fit();
        hint("The devices are placed. The dashed lines are what is left to wire: by hand, or Route > All Nets");
    });
    add(create, "Device…", QKeySequence("Shift+D"), "layout_device", on::Nothing, [this] { askDevice("layout_device", {{"library", lib_}}); });
    add(create, "Transistor…", QKeySequence("Shift+I"), "layout_pcell_mos", 0, [this, shortest] { askDevice("layout_pcell_mos", {{"library", lib_}, {"type", "nmos"}, {"w", 1000}, {"l", shortest()}, {"ng", 1}}); });
    add(create, "Current Mirror…", {}, "layout_pcell_mirror", 0, [this] { askDevice("layout_pcell_mirror", {{"library", lib_}, {"type", "nmos"}, {"finger_w", 2000}, {"l", 500}, {"ng", QJsonArray{2, 4}}}); });
    add(create, "Matched Pair…", {}, "layout_pcell_pair", 0, [this] { askDevice("layout_pcell_pair", {{"library", lib_}, {"type", "nmos"}, {"w", 4000}, {"l", 500}, {"ng", 4}}); });
    add(create, "Resistor…", QKeySequence("Shift+R"), "layout_pcell_res", 0, [this] { askDevice("layout_pcell_res", {{"library", lib_}, {"type", "rsil"}, {"w", 500}, {"l", 2000}}); });
    add(create, "Capacitor…", QKeySequence("Shift+C"), "layout_pcell_cap", 0, [this] { askDevice("layout_pcell_cap", {{"library", lib_}, {"w", 7000}, {"l", 7000}}); });
    add(create, "Guard Ring…", QKeySequence("Shift+G"), "layout_guard_ring", on::Object, [this, chosen, changeForm] {
        if (selection_.empty()) return hint("Guard ring: select what it goes around first.");
        QJsonObject prefill{{"type", "ptap"}, {"net", "vss"}};
        if (const QJsonArray s = chosen(false); !s.isEmpty()) prefill["shapes"] = s;
        if (const QJsonArray i = chosen(true); !i.isEmpty()) prefill["instances"] = i;
        changeForm("layout_guard_ring", prefill);
    });
    create->addSeparator();
    // A form on a command that changes this layout, then the layout again
    const auto chipForm = [this](const char* command, QJsonObject prefill) {
        const cmd::Command* c = session_.registry().find(command);
        prefill["library"] = lib_;
        prefill["cell"] = cell_;
        prefill["view"] = view_;
        CommandForm form(*c, prefill, this);
        if (form.exec() != QDialog::Accepted) return;
        QJsonObject args;
        QString error;
        if (!form.arguments(&args, &error)) return hint(error);
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const cmd::Result r = session_.call(command, args);
        QApplication::restoreOverrideCursor();
        if (!r.ok) return hint(r.error);
        reload();
        canvas_->fit();
    };
    add(create, "Pad Ring…", {}, "layout_pad_ring", 0, [this] {  // from the pads the schematic places, else the kit's own example of a ring
        const cmd::Result plan = session_.call("layout_pads_plan", {{"library", lib_}, {"cell", cell_}});
        QJsonObject from = plan.value.toObject();
        if (!plan.ok) {
            from = session_.call("layout_tech_get", {{"library", lib_}}).value.toObject()["pad_ring_example"].toObject();
            if (from.isEmpty()) return hint(plan.error);
        }
        PadRingDialog dialog(from, this);
        dialog.setRun([this](QJsonObject ring) {
            ring["library"] = lib_, ring["cell"] = cell_, ring["view"] = view_;
            return session_.call("layout_pad_ring", ring).error;
        });
        if (dialog.exec() != QDialog::Accepted) return;
        reload();
        canvas_->fit();
        hint("The ring is placed: Create > Chip's Blocks puts the blocks inside it, then Route > Pads and Supplies");
    });
    add(create, "Chip's Blocks", {}, "layout_place_blocks", 0, [this] {
        const cmd::Result r = session_.call("layout_place_blocks", {{"library", lib_}, {"cell", cell_}, {"view", view_}});
        if (!r.ok) return hint(r.error);
        reload();
        const qsizetype n = r.value.toObject()["placed"].toArray().size();
        hint(n ? QString("%1 block%2 placed, %3 um apart: drag them as you like, then Route > Pads and Supplies").arg(n).arg(n == 1 ? "" : "s").arg(r.value.toObject()["room_um"].toDouble()) : QString("All of the schematic's blocks are placed already"));
    });
    add(create, "Seal Ring…", {}, "layout_seal_ring", 0, [chipForm] { chipForm("layout_seal_ring", {}); });
    add(create, "Fill…", {}, "layout_fill", 0, [chipForm] { chipForm("layout_fill", {}); });
    QMenu* route = menuBar()->addMenu("&Route");
    add(route, "All Nets", QKeySequence("Shift+W"), "layout_route", 0, [this] {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const cmd::Result r = session_.call("layout_route", {{"library", lib_}, {"cell", cell_}, {"view", view_}});
        QApplication::restoreOverrideCursor();
        if (!r.ok) return hint(r.error);
        reload();
        QStringList failed;
        for (const auto& n : r.value.toObject()["failed"].toArray()) failed << n.toString();
        hint(QString("Routed %1 nets").arg(r.value.toObject()["routed"].toArray().size()) + (failed.isEmpty() ? QString(". Check them with DRC and LVS") : ". No way was found for " + failed.join(", ")));
    });
    add(route, "All Nets with…", {}, "layout_route", 0, [chipForm] { chipForm("layout_route", {}); });
    add(route, "Pads and Supplies", {}, "layout_route_chip", 0, [this] {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const cmd::Result r = session_.call("layout_route_chip", {{"library", lib_}, {"cell", cell_}, {"view", view_}});
        QApplication::restoreOverrideCursor();
        if (!r.ok) return hint(r.error);
        reload();
        const QJsonObject done = r.value.toObject();
        double wide = 0;
        for (const auto& n : done["routed"].toArray()) if (n.toObject()["supply"].toBool()) wide = n.toObject()["width_um"].toDouble();
        QStringList failed;
        for (const auto& n : done["failed"].toArray()) failed << n.toObject()["net"].toString() + " (" + n.toObject()["why"].toString() + ")";
        hint(QString("Wired %1 nets").arg(done["routed"].toArray().size()) + (wide > 0 ? QString(", the supplies %1 um wide").arg(wide) : QString()) + (failed.isEmpty() ? QString(". Check them with DRC and LVS") : ". Not these: " + failed.join("; ")));
    });
    add(route, "Pads and Supplies with…", {}, "layout_route_chip", 0, [chipForm] { chipForm("layout_route_chip", {}); });
    route->addSeparator();
    add(route, "Mark Net", QKeySequence("N"), "layout_view_mark_net", on::Nothing, [this] { startTool(Tool::MarkNet); });
    add(route, "Mark This Net", {}, "layout_view_mark_net", on::Shape | on::Instance, [this] {
        if (lastAt_) markNet(*lastAt_);
        else hint("Click a wire first");
    });
    add(route, "Path Between Two Points", QKeySequence("Ctrl+Shift+N"), "layout_view_mark_net", on::Nothing, [this] { startTool(Tool::MarkPath); });
    add(route, "Clear Marks", QKeySequence("Shift+N"), "layout_view_marks_clear", on::Nothing, [this] { clearMarks(); });
    add(route, "Cross-Probe in Schematic & Waveforms", QKeySequence("Ctrl+Shift+P"), "cross_probe", on::Shape | on::Label | on::Instance, [this] { crossProbeSelection(); });
    QMenu* check = menuBar()->addMenu("Chec&k");
    const auto checkNow = [this](const char* command, const QString& what) {
        const cmd::Result r = session_.call(command, {{"library", lib_}, {"cell", cell_}, {"view", view_}, {"wait", false}});
        hint(r.ok ? what + " runs: the Verify panel and the Jobs tab follow it" : r.error);
    };
    add(check, "Design Rules (DRC)", QKeySequence("Ctrl+Shift+D"), "verify_drc", on::Nothing, [checkNow] { checkNow("verify_drc", "The design rule check"); });
    add(check, "Against the Schematic (LVS)", QKeySequence("Ctrl+Shift+L"), "verify_lvs", on::Nothing, [checkNow] { checkNow("verify_lvs", "The comparison with the schematic"); });
    add(check, "Ship It", {}, "ship_view", on::Nothing, [this] {
        const cmd::Result r = session_.call("ship_view", {{"library", lib_}, {"cell", cell_}, {"view", view_}});
        if (!r.ok) hint(r.error);
    });
    QMenu* hier = menuBar()->addMenu("&Hierarchy");
    add(hier, "Edit in Place", QKeySequence("X"), "layout_view_descend", on::Instance, [this] { descend(true); });
    add(hier, "Descend", QKeySequence("Shift+X"), "layout_view_descend", on::Instance, [this] { descend(); });
    add(hier, "Make Cell…", {}, "layout_make_cell", on::Object, [this] {
        if (selection_.empty()) return hint("Make Cell: select what goes into it first.");
        const QString name = QInputDialog::getText(this, "Make Cell", "Name of the new cell:").trimmed();
        if (name.isEmpty()) return;
        QJsonObject args = this->chosen();
        args["name"] = name;
        if (change("layout_make_cell", args)) hint(name + " holds what was selected, and is placed where it was");
    });
    const auto flatten = [this, chosen](int levels) {
        const QJsonArray instances = chosen(true);
        if (instances.isEmpty()) return hint("Flatten: select a placed cell first.");
        if (change("layout_flatten", {{"instances", instances}, {"levels", levels}})) hint(QString("%1 objects in its place").arg(selection_.size()));
    };
    add(hier, "Flatten One Level", {}, "layout_flatten", on::Instance | on::Several, [flatten] { flatten(1); });
    add(hier, "Flatten All Levels", {}, "layout_flatten", on::Instance | on::Several, [flatten] { flatten(100); });
    add(hier, "Array to Single Instances", {}, "layout_flatten", on::Instance | on::Several, [flatten] { flatten(0); });
    add(hier, "Return", QKeySequence("Shift+B"), "layout_view_return", on::Nothing, [this] { goBack(); });
    QMenu* viewMenu = menuBar()->addMenu("&View");
    QAction* flight = viewMenu->addAction("Flight Lines", this, [this](bool on) { setFlightLinesShown(on); });
    flight->setCheckable(true);
    flight->setChecked(true);
    flight->setProperty("api", "layout_view_flight_lines");
    add(viewMenu, "Fit", QKeySequence("F"), "layout_view_fit", on::Nothing, [this] { canvas_->fit(); });
    add(viewMenu, "Fit Selection", QKeySequence("Ctrl+T"), "layout_view_fit", on::Object, [this] { fitSelection(); });
    add(viewMenu, "Show All Levels", QKeySequence("Shift+F"), "layout_view_levels", 0, [this] { setLevels(1 << 30); });
    add(viewMenu, "Show Top Level Only", QKeySequence("Ctrl+F"), "layout_view_levels", 0, [this] { setLevels(0); });
    add(viewMenu, "Zoom In", QKeySequence("]"), "layout_view_zoom", 0, [this] { canvas_->zoomBy(1.5, canvas_->rect().center()); });
    add(viewMenu, "Zoom Out", QKeySequence("["), "layout_view_zoom", 0, [this] { canvas_->zoomBy(1 / 1.5, canvas_->rect().center()); });
    QMenu* measure = menuBar()->addMenu("&Measure");
    add(measure, "Ruler", QKeySequence("K"), "layout_view_ruler", on::Nothing, [this] { startRuler(); });
    add(measure, "Clear Rulers", QKeySequence("Shift+K"), "layout_view_rulers_clear", 0, [this] { clearRulers(); });
    QMenu* layers = menuBar()->addMenu("&Layers");
    add(layers, "Show All", {}, "layout_view_layers_all", 0, [this] { setAllLayersVisible(true); });
    add(layers, "Hide All", {}, "layout_view_layers_all", 0, [this] { setAllLayersVisible(false); });
    add(layers, "Combine Two Layers…", {}, "layout_layers_combine", 0, [this, changeForm] { changeForm("layout_layers_combine", {{"a", currentLayerName()}, {"op", "and"}}); });
    add(layers, "Draw on This Layer", {}, "layout_view_current_layer", on::Shape | on::Label, [this] {
        if (const auto k = layerSelected()) setCurrentLayer(k->first, k->second), hint("Drawing on " + currentLayerName());
        else hint("Select a shape on the layer first");
    });
    add(layers, "Hide This Layer", {}, "layout_view_layer", on::Shape | on::Label, [this] {
        if (const auto k = layerSelected()) setLayerVisible(k->first, k->second, false), selectIds({});
        else hint("Select a shape on the layer first");
    });
}

LayoutViewer::~LayoutViewer() = default;

static bool isNoisyAux(const QString& name, const layout::LayerKey& key, const QSet<QString>& metals, const std::optional<layout::LayerKey>& boundary) {
    const QString purpose = name.section('.', 1);
    if (purpose.isEmpty()) return false;
    static const QStringList alwaysQuiet = {"label", "net", "lvs", "mask", "filler", "nofill", "opc", "iopc", "noqrc"};
    if (alwaysQuiet.contains(purpose, Qt::CaseInsensitive)) return true;
    if (purpose.compare("boundary", Qt::CaseInsensitive) == 0) return !boundary || *boundary != key;
    if (purpose.compare("pin", Qt::CaseInsensitive) == 0) return !metals.isEmpty() && !metals.contains(name.section('.', 0, 0));
    return false;
}

static std::pair<QSet<QString>, std::optional<layout::LayerKey>> techAuxHints(Session& session, const QString& lib) {
    const QJsonObject tech = session.call("layout_tech_get", {{"library", lib}}).value.toObject();
    QSet<QString> metals;
    for (const auto& v : tech["metals"].toArray()) metals.insert(v.toObject()["name"].toString());
    std::optional<layout::LayerKey> boundary;
    if (const QJsonArray b = tech["cell_boundary"].toArray(); b.size() == 2) boundary = layout::LayerKey{b[0].toInt(), b[1].toInt()};
    return {metals, boundary};
}

void LayoutViewer::buildStyles() {
    const auto [metals, boundary] = techAuxHints(session_, lib_);
    std::map<layout::LayerKey, QJsonObject> table;
    std::map<int, QString> layerBase;
    for (const auto& v : session_.call("layout_layers", {{"library", lib_}}).value.toArray()) {
        const QJsonObject o = v.toObject();
        const int layerNum = o["layer"].toInt();
        table[{layerNum, o["datatype"].toInt()}] = o;
        if (!layerBase.count(layerNum)) {
            const QString base = o["name"].toString().section('.', 0, 0);
            if (!base.isEmpty()) layerBase[layerNum] = base;
        }
    }
    styles_.clear();
    for (size_t k = 0; k < flat_.layers.size(); ++k) {
        const auto& key = flat_.layers[k].key;
        LayerStyle s;
        const QString numbers = QString("%1/%2").arg(key.first).arg(key.second);
        const auto it = table.find(key);
        const QString rawName = it == table.end() ? QString() : it->second["name"].toString();
        if (it != table.end()) s.name = rawName + "  " + numbers;
        else if (layerBase.count(key.first)) s.name = layerBase[key.first] + QString(" (dt %1)  %2").arg(key.second).arg(numbers);
        else s.name = QString("Layer %1 (dt %2)").arg(key.first).arg(key.second);
        s.color = it == table.end() ? spread(key) : QColor(it->second["color"].toString());
        const bool defaultVisible = !isNoisyAux(rawName, key, metals, boundary) && (it == table.end() || it->second["visible"].toBool());
        s.visible = shown_.try_emplace(key, defaultVisible).first->second;
        // A .lyp's white and black vanish on one theme's canvas: mid-grey carries both
        if (s.color.lightnessF() > 0.92 || s.color.lightnessF() < 0.08) s.color = Theme::current().muted;
        styles_.push_back(s);
    }
}

void LayoutViewer::fillLayers() {
    layerTree_->blockSignals(true);
    layerTree_->clear();
    const auto addRow = [&](const layout::LayerKey& key, const QString& name, const QColor& color, qulonglong shapes) {
        auto* item = new QTreeWidgetItem(layerTree_);
        item->setText(0, name);
        item->setToolTip(0, QString("%1 shapes").arg(shapes));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const auto seen = shown_.find(key);
        item->setCheckState(0, seen == shown_.end() || seen->second ? Qt::Checked : Qt::Unchecked);
        item->setData(0, Qt::UserRole, QPoint(key.first, key.second));
        QPixmap chip(14, 14);
        chip.fill(color);
        item->setIcon(0, QIcon(chip));
        if (current_ && *current_ == key) layerTree_->setCurrentItem(item);
    };
    std::set<layout::LayerKey> listed;
    for (size_t k = 0; k < styles_.size(); ++k) {
        if (!flat_.layers[k].shapes) continue;
        listed.insert(flat_.layers[k].key);
        addRow(flat_.layers[k].key, styles_[k].name, styles_[k].color, flat_.layers[k].shapes);
    }
    // What the process offers to draw on and nothing uses yet
    const auto [metals, boundary] = techAuxHints(session_, lib_);
    for (const auto& value : session_.call("layout_layers", {{"library", lib_}}).value.toArray()) {
        const QJsonObject o = value.toObject();
        const layout::LayerKey key{o["layer"].toInt(), o["datatype"].toInt()};
        if (listed.insert(key).second) {
            const QString rawName = o["name"].toString();
            shown_.try_emplace(key, !isNoisyAux(rawName, key, metals, boundary) && o["visible"].toBool(true));
            addRow(key, rawName + QString("  %1/%2").arg(key.first).arg(key.second), QColor(o["color"].toString()), 0);
        }
    }
    if (!current_ && layerTree_->topLevelItemCount()) {
        for (int k = 0; k < layerTree_->topLevelItemCount(); ++k)
            if (layerTree_->topLevelItem(k)->text(0).startsWith("Metal1")) {
                layerTree_->setCurrentItem(layerTree_->topLevelItem(k));
                current_ = layout::LayerKey{layerTree_->topLevelItem(k)->data(0, Qt::UserRole).toPoint().x(), layerTree_->topLevelItem(k)->data(0, Qt::UserRole).toPoint().y()};
                break;
            }
    }
    layerTree_->blockSignals(false);
}

void LayoutViewer::reload() {
    // ponytail: loads on the GUI thread (a 13 MB routed block takes about a second); a worker when designs outgrow that
    hierarchy_ = std::make_unique<layout::Hierarchy>(session_.workspace(), lib_.toStdString(), cell_.toStdString(), view_.toStdString());
    flat_ = hierarchy_->flatten(levels_);
    canvas_->micronsPerDbu = hierarchy_->metersPerDbu() * 1e6;
    const QJsonObject tech = session_.call("layout_tech_get", {{"library", lib_}}).value.toObject();
    grid_ = std::max<qint64>(1, (qint64)tech["grid"].toDouble(1));
    buildStyles();
    fillLayers();
    const QString alone = surround();
    canvas_->setScene(&flat_, &styles_);
    if (const auto it = session_.inPlace.find(key()); it != session_.inPlace.end() && it->second.contains("scale")) {  // entered just now: as it stood in the window it was entered from
        const QJsonArray at = it->second.take("centre").toArray();
        canvas_->lookAt({at[0].toDouble(), at[1].toDouble()}, it->second.take("scale").toDouble());
    }
    lightMarks();
    panelStale_ = true;
    refreshSelection();
    refreshFlightLines();
    placeMarkers();
    lastRevision_ = 0;
    for (const auto& name : session_.workspace().libraries()) lastRevision_ += session_.workspace().library(name).revision();
    const double um = canvas_->micronsPerDbu;
    if (!alone.isEmpty()) hint(alone);
    else if (flat_.box.empty()) status_->setText("Empty. Choose a layer and press R to draw.");
    else status_->setText(QString("%L1 shapes, %L2 instances, %3 x %4")
                         .arg(flat_.shapes.size()).arg(flat_.instances)
                         .arg(engineering((flat_.box.x1 - flat_.box.x0) * um), engineering((flat_.box.y1 - flat_.box.y0) * um)));
}

QString LayoutViewer::status() const { return status_->text(); }

bool LayoutViewer::setLayerVisible(int layer, int datatype, bool visible) {
    for (size_t k = 0; k < flat_.layers.size(); ++k) {
        if (flat_.layers[k].key != layout::LayerKey{layer, datatype}) continue;
        styles_[k].visible = visible;
        shown_[flat_.layers[k].key] = visible;
        fillLayers();
        canvas_->visibilityChanged();
        return true;
    }
    return false;
}

bool LayoutViewer::setLayerColor(int layer, int datatype, const QColor& color) {
    if (!color.isValid()) return false;
    for (size_t k = 0; k < flat_.layers.size(); ++k) {
        if (flat_.layers[k].key != layout::LayerKey{layer, datatype}) continue;
        styles_[k].color = color;
        fillLayers();
        canvas_->geometryChanged();
        return true;
    }
    return false;
}

QColor LayoutViewer::layerColor(int layer, int datatype) const {
    for (size_t k = 0; k < flat_.layers.size(); ++k)
        if (flat_.layers[k].key == layout::LayerKey{layer, datatype}) return styles_[k].color;
    return {};
}

void LayoutViewer::setLevels(int levels) {
    if (levels == levels_) return;
    levels_ = levels;
    reload();
}

bool LayoutViewer::covers(const layout::FlatShape& s, float x, float y) const {
    if (x < s.x0 || x > s.x1 || y < s.y0 || y > s.y1) return false;
    const auto& tri = flat_.layers[s.layer].tri;
    bool inside = s.triCount == 0;
    for (uint32_t t = 0; !inside && t + 3 <= s.triCount; t += 3) {
        const float* v = &tri[2 * (size_t)(s.tri + t)];
        const auto side = [&](int a, int b) { return (v[2 * b] - v[2 * a]) * (y - v[2 * a + 1]) - (v[2 * b + 1] - v[2 * a + 1]) * (x - v[2 * a]); };
        const float d0 = side(0, 1), d1 = side(1, 2), d2 = side(2, 0);
        inside = (d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0);
    }
    return inside;
}

QJsonObject LayoutViewer::selectAt(QPointF w, bool extend) {
    lastAt_ = oadb::Point{std::llround(w.x() + flat_.originX), std::llround(w.y() + flat_.originY)};
    // Linear in shapes: a click, not a frame. The smallest shape under the point wins, so a via beats the metal it sits on;
    // a label within a few pixels wins only over a shape much larger than that reach, so zoomed out the design stays selectable.
    if (!extend) selection_.clear();
    std::optional<size_t> best;
    double bestArea = 1e300;
    const float x = (float)w.x(), y = (float)w.y();
    for (size_t k = 0; k < flat_.shapes.size(); ++k) {
        const auto& s = flat_.shapes[k];
        if (x < s.x0 || x > s.x1 || y < s.y0 || y > s.y1 || !styles_[s.layer].visible) continue;
        const double area = (double)(s.x1 - s.x0) * (double)(s.y1 - s.y0);
        if (area >= bestArea) continue;
        if (covers(s, x, y)) { best = k; bestArea = area; }
    }
    const double um = canvas_->micronsPerDbu;
    const double reach = 6.0 / canvas_->scale();
    const FlatLabelPick label = nearestLabel(flat_, styles_, w, reach);
    if (label.label && (!best || std::min(flat_.shapes[*best].x1 - flat_.shapes[*best].x0, flat_.shapes[*best].y1 - flat_.shapes[*best].y0) > 4 * reach)) {
        const auto& l = *label.label;
        if (extend && selection_.count(l.object)) selection_.erase(l.object);
        else selection_.insert(l.object);
        refreshSelection();
        status_->setText(QString::fromStdString(l.text) + " on " + styles_[l.layer].name);
        const auto key = flat_.layers[l.layer].key;
        return {{"layer", key.first}, {"datatype", key.second}, {"text", QString::fromStdString(l.text)}, {"object", (double)l.object}};
    }
    if (!best) {
        refreshSelection();
        return {};
    }
    const auto& s = flat_.shapes[*best];
    if (extend && selection_.count(s.object)) selection_.erase(s.object);
    else selection_.insert(s.object);
    refreshSelection();
    const auto key = flat_.layers[s.layer].key;
    const QString master = QString::fromStdString(flat_.masters[s.master]);
    const double wx = (s.x1 - s.x0) * um, hy = (s.y1 - s.y0) * um;
    status_->setText(styles_[s.layer].name + "   in " + master + "   " + engineering(wx) + " x " + engineering(hy));
    return {{"layer", key.first}, {"datatype", key.second}, {"master", master}, {"width_um", wx}, {"height_um", hy},
            {"x0_um", (s.x0 + flat_.originX) * um}, {"y0_um", (s.y0 + flat_.originY) * um}, {"object", (double)s.object}};
}

void LayoutViewer::refreshSelection() {
    // One box per object: an instance's is the union of what it draws
    std::map<int64_t, QRectF> boxes;
    const auto note = [&](int64_t object, const QRectF& r) {
        if (!selection_.count(object)) return;
        auto [it, fresh] = boxes.try_emplace(object, r);
        if (!fresh) it->second = it->second.united(r);
    };
    if (!selection_.empty()) {
        for (const auto& s : flat_.shapes) note(s.object, QRectF(QPointF(s.x0, s.y0), QPointF(s.x1, s.y1)));
        const double reach = 3.0 / canvas_->scale();
        for (const auto& l : flat_.labels) note(l.object, QRectF(l.x - reach, l.y - reach, 2 * reach, 2 * reach));
    }
    std::set<int64_t> alive;
    canvas_->selectedBoxes.clear();
    for (const auto& [object, r] : boxes) {
        alive.insert(object);
        canvas_->selectedBoxes.push_back(r);
    }
    selection_ = alive;  // what an undo or another window removed
    canvas_->refreshOverlay();
    refreshPanel();
}

void LayoutViewer::refreshFlightLines() {
    canvas_->flightLines.clear();
    if (!flightShown_) {
        canvas_->refreshOverlay();
        return;
    }
    const cmd::Result r = session_.call("layout_connectivity", {{"library", lib_}, {"cell", cell_}, {"view", view_}});
    if (r.ok)
        for (const auto& net : r.value.toObject()["nets"].toArray())
            for (const auto& line : net.toObject()["flightLines"].toArray()) {
                const QJsonArray a = line.toArray();
                canvas_->flightLines.push_back({{a[0].toDouble() - flat_.originX, a[1].toDouble() - flat_.originY},
                                                {a[2].toDouble() - flat_.originX, a[3].toDouble() - flat_.originY}});
            }
    canvas_->refreshOverlay();
}

void LayoutViewer::setFlightLinesShown(bool on) {
    flightShown_ = on;
    refreshFlightLines();
}

void LayoutViewer::setAllLayersVisible(bool on) {
    layerTree_->blockSignals(true);
    for (int k = 0; k < layerTree_->topLevelItemCount(); ++k) layerTree_->topLevelItem(k)->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
    layerTree_->blockSignals(false);
    for (size_t k = 0; k < styles_.size(); ++k) {
        styles_[k].visible = on;
        shown_[flat_.layers[k].key] = on;
    }
    for (auto& [key, visible] : shown_) visible = on;
    canvas_->visibilityChanged();
}

double LayoutViewer::addRuler(double x0, double y0, double x1, double y1) {
    canvas_->rulers.push_back({{x0 - flat_.originX, y0 - flat_.originY}, {x1 - flat_.originX, y1 - flat_.originY}});
    canvas_->refreshOverlay();
    return std::hypot(x1 - x0, y1 - y0) * canvas_->micronsPerDbu;
}

QJsonObject LayoutViewer::state() const {
    const QPointF a = canvas_->toWorld(QPointF(0, canvas_->height())), b = canvas_->toWorld(QPointF(canvas_->width(), 0));
    QJsonArray selected, shown, hidden, rulers;
    for (int64_t o : selection_) selected.append((double)o);
    for (const auto& [key, on] : shown_) (on ? shown : hidden).append(QString("%1/%2").arg(key.first).arg(key.second));
    for (const auto& [from, to] : canvas_->rulers)
        rulers.append(QJsonArray{from.x() + flat_.originX, from.y() + flat_.originY, to.x() + flat_.originX, to.y() + flat_.originY});
    QJsonObject out{{"window", QJsonArray{a.x() + flat_.originX, a.y() + flat_.originY, b.x() + flat_.originX, b.y() + flat_.originY}},
                    {"scale", canvas_->scale()}, {"levels", levels_}, {"tool", nameOf(tool_)}, {"selection", selected},
                    {"layers_shown", shown}, {"layers_hidden", hidden}, {"markers", (int)canvas_->markers.size()}, {"current_marker", canvas_->currentMarker}, {"rulers", rulers},
                    {"flight_lines", (int)canvas_->flightLines.size()}, {"path_overlay", [this] {
                        if (!canvas_->pathOverlay.empty()) return (int)canvas_->pathOverlay.size();
                        int segs = 0;
                        for (const auto& s : canvas_->pathOverlaySegs) if (!s.isCrpMarker) ++segs;
                        return segs > 0 ? segs + 1 : 0;
                    }()}, {"heat_points", (int)canvas_->heat.size()}, {"map_tiles", canvas_->mapOverlayModel && !canvas_->mapOverlayModel->isEmpty() ? canvas_->mapOverlayModel->nx() * canvas_->mapOverlayModel->ny() : (int)canvas_->tiles.size()}, {"marked", [this] { int n = 0; for (const auto& m : canvas_->marks) n += (int)m.boxes.size(); return n; }()}, {"overlay", canvas_->overlayTitle}, {"status", status_->text()}, {"shapes", (double)flat_.shapes.size()}};
    out["marked_nets"] = (int)netMarks_.size();
    if (!around_.isEmpty()) out["in_place"] = around_;
    if (current_) out["current_layer"] = QString("%1/%2").arg(current_->first).arg(current_->second);
    return out;
}

QColor LayoutCanvas::mapColour(float share) {
    // ponytail: three stops of a ramp that rises in lightness, so it reads without colour; a table of many is the upgrade
    static const QColor stops[] = {QColor(68, 1, 84), QColor(33, 145, 140), QColor(253, 231, 37)};
    const float at = std::clamp(share, 0.0f, 1.0f) * 2;
    const int k = at >= 1 ? 1 : 0;
    const float t = at - (float)k;
    const QColor &a = stops[k], &b = stops[k + 1];
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t, a.blueF() + (b.blueF() - a.blueF()) * t);
}

void LayoutViewer::setMapOverlay(const std::vector<std::pair<QRectF, float>>& microns, const QString& title, const QString& low, const QString& high) {
    const double dbuPerUm = 1.0 / canvas_->micronsPerDbu;
    canvas_->tiles.clear(), canvas_->heat.clear(), canvas_->pathOverlay.clear(), canvas_->pathOverlaySegs.clear();
    if (canvas_->mapOverlayModel && !microns.empty()) canvas_->mapOverlayModel->clear();
    for (const auto& [r, share] : microns)
        canvas_->tiles.push_back({QRectF(r.x() * dbuPerUm - flat_.originX, r.y() * dbuPerUm - flat_.originY, r.width() * dbuPerUm, r.height() * dbuPerUm), share});
    canvas_->scaleLow = low, canvas_->scaleHigh = high;
    canvas_->overlayTitle = title;
    canvas_->refreshOverlay();
}

void LayoutViewer::setMapOverlayModel(MapOverlayModel* model) {
    if (mapModelConn_) QObject::disconnect(mapModelConn_);
    canvas_->mapOverlayModel = model;
    if (model) {
        canvas_->tiles.clear();
        canvas_->heat.clear();
        canvas_->pathOverlay.clear();
        canvas_->pathOverlaySegs.clear();
        mapModelConn_ = QObject::connect(model, &MapOverlayModel::changed, canvas_, [this] {
            canvas_->overlayTitle = canvas_->mapOverlayModel ? canvas_->mapOverlayModel->title() : QString();
            canvas_->refreshOverlay();
        });
        canvas_->overlayTitle = model->isEmpty() ? QString() : model->title();
    }
    canvas_->refreshOverlay();
}

void LayoutViewer::setPathOverlay(const std::vector<QPointF>& microns, const QString& title) {
    const double dbuPerUm = 1.0 / canvas_->micronsPerDbu;
    canvas_->pathOverlay.clear();
    canvas_->pathOverlaySegs.clear();
    canvas_->heat.clear();
    canvas_->tiles.clear();
    if (canvas_->mapOverlayModel && !microns.empty()) canvas_->mapOverlayModel->clear();
    for (const QPointF& p : microns) canvas_->pathOverlay.push_back({p.x() * dbuPerUm - flat_.originX, p.y() * dbuPerUm - flat_.originY});
    canvas_->overlayTitle = title;
    canvas_->refreshOverlay();
}

void LayoutViewer::setPathOverlaySegments(const QList<PathOverlaySeg>& segments, const QString& title) {
    canvas_->pathOverlaySegs = segments;
    canvas_->pathOverlay.clear();
    canvas_->heat.clear();
    canvas_->tiles.clear();
    if (canvas_->mapOverlayModel && !segments.isEmpty()) canvas_->mapOverlayModel->clear();
    canvas_->overlayTitle = title;
    canvas_->refreshOverlay();
}

void LayoutViewer::setHeatOverlay(const std::vector<std::array<double, 3>>& nodes, double worst, const QString& title) {
    const double dbuPerUm = 1.0 / canvas_->micronsPerDbu;
    canvas_->heat.clear();
    canvas_->tiles.clear();
    canvas_->pathOverlay.clear();
    canvas_->pathOverlaySegs.clear();
    if (canvas_->mapOverlayModel && !nodes.empty()) canvas_->mapOverlayModel->clear();
    for (const auto& n : nodes) canvas_->heat.push_back({{n[0] * dbuPerUm - flat_.originX, n[1] * dbuPerUm - flat_.originY}, worst > 0 ? (float)(n[2] / worst) : 0.0f});
    canvas_->overlayTitle = title;
    canvas_->refreshOverlay();
}

void LayoutViewer::placeMarkers() {
    canvas_->markers.clear();
    markerOfItem_.clear();
    const double dbuPerUm = 1.0 / canvas_->micronsPerDbu;
    for (const auto& rv : markerReport_["rules"].toArray())
        for (const auto& mv : rv.toObject()["markers"].toArray()) {
            const QJsonObject m = mv.toObject();
            const QJsonArray points = m["points"].toArray();
            if (points.isEmpty()) continue;
            const QString cell = m["cell"].toString();
            std::vector<layout::Xform> where = hierarchy_->placements(cell.toStdString());
            if (cell.isEmpty()) where = {layout::Xform{}};
            for (const auto& t : where) {
                layout::Box box;
                for (const auto& pv : points) {
                    double x, y;
                    t.apply(pv.toArray()[0].toDouble() * dbuPerUm, pv.toArray()[1].toDouble() * dbuPerUm, x, y);
                    box.add(x - flat_.originX, y - flat_.originY);
                }
                canvas_->markers.push_back(QRectF(QPointF(box.x0, box.y0), QPointF(box.x1, box.y1)));
            }
        }
    canvas_->refreshOverlay();
}

int LayoutViewer::setMarkers(const QJsonObject& report) {
    markerReport_ = report;
    placeMarkers();
    markerTree_->blockSignals(true);
    markerTree_->clear();
    int at = 0;
    const double dbuPerUm = 1.0 / canvas_->micronsPerDbu;
    for (const auto& rv : report["rules"].toArray()) {
        const QJsonObject rule = rv.toObject();
        // what the rule asks, in the words of the process's own deck, and how often it is broken
        const QString name = rule["rule"].toString(), says = rule["description"].toString();
        auto* top = new QTreeWidgetItem(markerTree_, {(says.isEmpty() ? name : says.startsWith(name) ? says : name + ": " + says) + "  (" + QString::number(rule["count"].toInt()) + ")"});
        top->setToolTip(0, rule["description"].toString());
        for (const auto& mv : rule["markers"].toArray()) {
            const QJsonObject m = mv.toObject();
            const QString cell = m["cell"].toString();
            if (m["points"].toArray().isEmpty()) {  // nowhere in the layout (LVS: only in the schematic), yet it can be cross-probed
                if (!m.contains("label")) continue;
                auto* item = new QTreeWidgetItem(top, {m["label"].toString()});
                item->setData(0, Qt::UserRole + 1, m["schematic_net"].toString());
                item->setData(0, Qt::UserRole + 2, m["schematic_instance"].toString());
                item->setToolTip(0, m["description"].toString());
                continue;
            }
            const size_t places = cell.isEmpty() ? 1 : hierarchy_->placements(cell.toStdString()).size();
            for (size_t k = 0; k < places; ++k, ++at) {
                const QRectF r = canvas_->markers[at];
                const QString where = QString("%1, %2 µm").arg((r.center().x() + flat_.originX) / dbuPerUm, 0, 'f', 2).arg((r.center().y() + flat_.originY) / dbuPerUm, 0, 'f', 2);
                auto* item = new QTreeWidgetItem(top, {m.contains("label") ? m["label"].toString() + "  at " + where : where});  // an LVS marker names its net or device
                item->setData(0, Qt::UserRole, at);
                item->setData(0, Qt::UserRole + 1, m["schematic_net"].toString());
                item->setData(0, Qt::UserRole + 2, m["schematic_instance"].toString());
                item->setToolTip(0, m.contains("description") ? m["description"].toString() : rule["description"].toString() + (cell.isEmpty() ? QString() : "\nin " + cell));
            }
        }
    }
    markerTree_->blockSignals(false);
    markerDock_->setVisible(!canvas_->markers.empty() || report["total"].toInt() > 0);
    canvas_->refreshOverlay();
    return (int)canvas_->markers.size();
}

QRectF LayoutViewer::markerWindow(int index) const {
    if (index < 0 || index >= (int)canvas_->markers.size()) return {};
    const QRectF r = canvas_->markers[index];
    const double margin = std::max({r.width(), r.height(), 400.0}) * 2;
    return r.adjusted(-margin, -margin, margin, margin);
}

void LayoutViewer::showMarker(int index) {
    if (index < 0 || index >= (int)canvas_->markers.size()) return;
    canvas_->currentMarker = index;
    const QRectF w = markerWindow(index);
    canvas_->zoomTo(w.left() + flat_.originX, w.top() + flat_.originY, w.right() + flat_.originX, w.bottom() + flat_.originY);
    canvas_->refreshOverlay();
}

void LayoutViewer::reloadIfChanged() {
    int64_t revision = 0;
    for (const auto& name : session_.workspace().libraries()) revision += session_.workspace().library(name).revision();
    const auto it = session_.inPlace.find(key());
    if (revision != lastRevision_ || (it == session_.inPlace.end() ? !around_.isEmpty() : it->second["around"].toArray() != around_ || it->second.contains("scale"))) reload();
}

// ---- A cell in its surroundings, and nets lit up

QString LayoutViewer::surround() {
    canvas_->around.clear();
    canvas_->placeTitle.clear();
    around_ = {};
    const auto entered = session_.inPlace.find(key());
    if (entered == session_.inPlace.end()) return {};
    const QJsonArray levels = entered->second["around"].toArray();
    std::map<layout::LayerKey, QColor> colors;
    for (const auto& v : session_.call("layout_layers", {{"library", lib_}}).value.toArray()) colors[{v.toObject()["layer"].toInt(), v.toObject()["datatype"].toInt()}] = QColor(v.toObject()["color"].toString());
    std::map<layout::LayerKey, LayoutCanvas::Around> out;
    const auto add = [&](const layout::Flat& f, const layout::Xform& by) {
        for (const auto& l : f.layers) {
            if (l.tri.empty() && l.line.empty()) continue;
            auto& to = out[l.key];
            const auto moved = [&](const std::vector<float>& xy, std::vector<float>& into) {
                double x, y;
                for (size_t k = 0; k + 1 < xy.size(); k += 2) {
                    by.apply(xy[k] + f.originX, xy[k + 1] + f.originY, x, y);
                    into.push_back((float)(x - flat_.originX)), into.push_back((float)(y - flat_.originY));
                }
            };
            moved(l.tri, to.tri), moved(l.line, to.line);
        }
    };
    try {
        layout::Xform to;  // from a level's own coordinates to this cell's: from the nearest out
        std::string childLib = lib_.toStdString(), childCell = cell_.toStdString(), childView = view_.toStdString();
        for (qsizetype k = levels.size() - 1; k >= 0; --k) {
            const QJsonObject o = levels[k].toObject();
            const std::string lib = o["library"].toString().toStdString(), cell = o["cell"].toString().toStdString(), view = o["view"].toString().toStdString();
            const int64_t id = (int64_t)o["instance"].toDouble();
            const int col = o["col"].toInt(), row = o["row"].toInt();
            const auto placed = session_.workspace().library(lib).layoutInstances(cell, view);
            const auto i = std::find_if(placed.begin(), placed.end(), [&](const auto& p) { return p.id == id && p.cell == childCell && col < p.cols && row < p.rows; });
            if (i == placed.end()) throw std::runtime_error("it is no longer placed in " + cell);
            to = layout::Xform::of(*i, col, row).back().then(to);
            add(layout::Hierarchy(session_.workspace(), lib, cell, view).flatten(1 << 30, id), to);
            if (i->cols * i->rows > 1) {
                const layout::Flat one = layout::Hierarchy(session_.workspace(), childLib, childCell, childView).flatten();
                for (int c = 0; c < i->cols; ++c)
                    for (int r = 0; r < i->rows; ++r)
                        if (c != col || r != row) add(one, layout::Xform::of(*i, c, r).then(to));
            }
            childLib = lib, childCell = cell, childView = view;
        }
        const size_t times = layout::Hierarchy(session_.workspace(), childLib, childCell, childView).placements(cell_.toStdString(), 1000).size();
        canvas_->placeTitle = QString("Editing %1 in place in %2").arg(cell_, QString::fromStdString(childCell)) + (times > 1 ? QString(": a change shows in all %1 places it is used there").arg(times >= 1000 ? "1000 or more" : QString::number(times)) : QString());
    } catch (const std::exception& e) {
        session_.inPlace.erase(key());
        return QString("Its surroundings are not shown: ") + e.what();
    }
    for (auto& [k, a] : out) {
        a.key = k;
        a.color = colors.count(k) ? colors[k] : spread(k);
        canvas_->around.push_back(std::move(a));
    }
    around_ = levels;
    return {};
}

QString LayoutViewer::metalAt(QPointF w) const {
    const QJsonObject tech = session_.call("layout_tech_get", {{"library", lib_}}).value.toObject();
    std::map<QString, layout::LayerKey> named;
    for (const auto& l : tech["layers"].toArray()) named[l.toObject()["name"].toString()] = {l.toObject()["layer"].toInt(), l.toObject()["datatype"].toInt()};
    const QJsonArray metals = tech["metals"].toArray();
    for (qsizetype m = metals.size() - 1; m >= 0; --m) {
        const QString name = metals[m].toObject()["name"].toString();
        for (const auto& s : flat_.shapes)
            if (flat_.layers[s.layer].key == named[name] && styles_[s.layer].visible && covers(s, (float)w.x(), (float)w.y())) return name;
    }
    return {};
}

QJsonObject LayoutViewer::markNet(oadb::Point at, QString metal, std::optional<oadb::Point> to, const QString& toMetal) {
    if (metal.isEmpty()) metal = metalAt(worldOf(at));
    if (metal.isEmpty()) {
        lastError_ = "Mark Net: there is no metal shown at that point";
        hint(lastError_);
        return {};
    }
    QJsonObject args{{"at", QJsonArray{(double)at.x, (double)at.y}}, {"metal", metal}};
    if (to) args["to"] = QJsonArray{(double)to->x, (double)to->y};
    if (!toMetal.isEmpty()) args["to_metal"] = toMetal;
    QJsonValue net;
    if (!run("layout_net", args, &net)) return {};
    // Colours apart from each other, on a light canvas and a dark one
    static const QColor hues[] = {QColor(0xff, 0xb0, 0x00), QColor(0x00, 0xb8, 0xd4), QColor(0xe0, 0x40, 0xb0), QColor(0x5c, 0xc8, 0x3c), QColor(0x7c, 0x6c, 0xff), QColor(0xff, 0x5c, 0x38)};
    netMarks_.push_back({at, metal, to, toMetal, hues[netMarks_.size() % std::size(hues)]});
    lightMarks();
    const QJsonObject o = net.toObject();
    QStringList names, metals;
    for (const auto& n : o["nets"].toArray()) names << n.toString();
    if (names.isEmpty()) for (const auto& n : o["labels"].toArray()) names << n.toString();
    const QJsonObject area = o["area_um2"].toObject();
    for (auto it = area.begin(); it != area.end(); ++it) metals << it.key() + " " + QString::number(it.value().toDouble(), 'g', 4) + " µm²";
    QString said = (names.size() > 1 ? "Joined here: " + names.join(", ") : names.isEmpty() ? QString("A net with no name") : "Net " + names[0]) + ". ";
    if (to) said += QString("%1 µm from one point to the other, through %2 shapes").arg(o["length_um"].toDouble(), 0, 'g', 4).arg(o["path"].toArray().size());
    else said += metals.join(", ") + QString(", %1 cuts").arg(o["cuts"].toInt());
    hint(said);
    return o;
}

// ponytail: every net marked is traced again after each change of the layout; past a few hundred thousand rectangles that is a second each
void LayoutViewer::lightMarks() {
    canvas_->marks.clear();
    std::vector<NetMark> there;
    for (const auto& m : netMarks_) {
        QJsonObject args{{"library", lib_}, {"cell", cell_}, {"view", view_}, {"at", QJsonArray{(double)m.at.x, (double)m.at.y}}, {"metal", m.metal}};
        if (m.to) args["to"] = QJsonArray{(double)m.to->x, (double)m.to->y};
        if (!m.toMetal.isEmpty()) args["to_metal"] = m.toMetal;
        const cmd::Result r = session_.call("layout_net", args);
        if (!r.ok) continue;  // its metal is gone, or the two are apart now
        there.push_back(m);
        LayoutCanvas::Mark lit{m.color, {}};
        for (const auto& v : r.value.toObject()[m.to ? "path" : "shapes"].toArray()) {
            const QJsonArray b = v.toArray();
            lit.boxes.push_back(QRectF(QPointF(b[1].toDouble() - flat_.originX, b[2].toDouble() - flat_.originY), QPointF(b[3].toDouble() - flat_.originX, b[4].toDouble() - flat_.originY)));
        }
        canvas_->marks.push_back(std::move(lit));
    }
    netMarks_ = std::move(there);
    canvas_->refreshOverlay();
}

void LayoutViewer::clearMarks() {
    netMarks_.clear();
    lightMarks();
}

int LayoutViewer::highlightNetByName(const QString& net, bool zoom) {
    if (net.isEmpty()) return 0;
    const QString target = net.trimmed();
    QRectF bounds;
    auto addBox = [&](const QRectF& b) { bounds = bounds.isNull() ? b : bounds.united(b); };
    LayoutCanvas::Mark mark{QColor(0xff, 0xb0, 0x00), {}};
    std::set<int64_t> labelIds;
    for (const auto& l : flat_.labels) {
        const QString txt = QString::fromStdString(l.text).trimmed();
        if (txt.compare(target, Qt::CaseInsensitive) != 0) continue;
        if (l.object > 0) labelIds.insert(l.object);
        const oadb::Point pt{std::llround(l.x + flat_.originX), std::llround(l.y + flat_.originY)};
        const QString metal = metalAt(QPointF(l.x, l.y));
        bool traced = false;
        if (!metal.isEmpty()) {
            const cmd::Result r = session_.call("layout_net", {{"library", lib_}, {"cell", cell_}, {"view", view_}, {"at", QJsonArray{(double)pt.x, (double)pt.y}}, {"metal", metal}});
            if (r.ok) {
                for (const auto& v : r.value.toObject()["shapes"].toArray()) {
                    const QJsonArray b = v.toArray();
                    if (b.size() < 5) continue;
                    const QRectF box(QPointF(b[1].toDouble() - flat_.originX, b[2].toDouble() - flat_.originY),
                                     QPointF(b[3].toDouble() - flat_.originX, b[4].toDouble() - flat_.originY));
                    mark.boxes.push_back(box);
                    addBox(box);
                    traced = true;
                }
            }
        }
        if (!traced) {
            // Also check any visible shape directly under the label
            for (const auto& s : flat_.shapes) {
                if (l.x >= s.x0 && l.x <= s.x1 && l.y >= s.y0 && l.y <= s.y1) {
                    const QRectF box(QPointF(s.x0, s.y0), QPointF(s.x1, s.y1));
                    mark.boxes.push_back(box);
                    addBox(box);
                    traced = true;
                }
            }
        }
        if (!traced) {
            const double pad = std::max(200.0, 0.2 / std::max(1e-6, canvas_->micronsPerDbu));
            const QRectF box(QPointF(l.x - pad, l.y - pad), QPointF(l.x + pad, l.y + pad));
            mark.boxes.push_back(box);
            addBox(box);
        }
    }
    if (mark.boxes.empty()) return 0;
    canvas_->marks.clear();
    canvas_->marks.push_back(mark);
    if (!labelIds.empty()) selectIds(labelIds);
    canvas_->refreshOverlay();
    if (zoom && !bounds.isNull()) {
        const double pad = std::max({bounds.width(), bounds.height(), 400.0}) * 0.4;
        const QRectF w = bounds.adjusted(-pad, -pad, pad, pad);
        canvas_->zoomTo(w.left() + flat_.originX, w.top() + flat_.originY, w.right() + flat_.originX, w.bottom() + flat_.originY);
    }
    hint(QString("Cross-probed net %1 (%2 highlight%3)").arg(target).arg(mark.boxes.size()).arg(mark.boxes.size() == 1 ? "" : "s"));
    return (int)mark.boxes.size();
}

bool LayoutViewer::highlightInstanceByName(const QString& inst, bool zoom) {
    if (inst.isEmpty()) return false;
    const QString target = inst.trimmed();
    std::set<int64_t> ids;
    for (const auto& i : session_.workspace().library(lib_.toStdString()).layoutInstances(cell_.toStdString(), view_.toStdString())) {
        const QString cn = QString::fromStdString(i.cell);
        if (cn.compare(target, Qt::CaseInsensitive) == 0 || cn.endsWith("_" + target, Qt::CaseInsensitive) || cn.contains(target, Qt::CaseInsensitive))
            ids.insert(-i.id);
    }
    if (ids.empty()) {
        for (const auto& l : flat_.labels)
            if (l.object > 0 && QString::fromStdString(l.text).compare(target, Qt::CaseInsensitive) == 0) ids.insert(l.object);
    }
    if (ids.empty()) return false;
    selectIds(ids);
    if (zoom) fitSelection();
    hint(QString("Cross-probed device %1").arg(target));
    return true;
}

void LayoutViewer::crossProbeSelection() {
    // 1. Selected label text -> net cross-probe
    for (const auto& l : flat_.labels) {
        if (l.object > 0 && selection_.count(l.object)) {
            const QString net = QString::fromStdString(l.text).trimmed();
            if (!net.isEmpty()) {
                const cmd::Result r = session_.call("cross_probe", {{"library", lib_}, {"cell", cell_}, {"net", net}, {"probe", true}});
                return hint(r.ok ? "Cross-probed net " + net : r.error);
            }
        }
    }
    // 2. Selected metal at lastAt_ -> trace net name via layout_net
    if (lastAt_) {
        const QString metal = metalAt(worldOf(*lastAt_));
        if (!metal.isEmpty()) {
            const cmd::Result nr = session_.call("layout_net", {{"library", lib_}, {"cell", cell_}, {"view", view_},
                                                                {"at", QJsonArray{(double)lastAt_->x, (double)lastAt_->y}}, {"metal", metal}});
            if (nr.ok) {
                QString net;
                const QJsonObject o = nr.value.toObject();
                if (!o["nets"].toArray().isEmpty()) net = o["nets"].toArray()[0].toString();
                else if (!o["labels"].toArray().isEmpty()) net = o["labels"].toArray()[0].toString();
                if (!net.isEmpty()) {
                    const cmd::Result r = session_.call("cross_probe", {{"library", lib_}, {"cell", cell_}, {"net", net}, {"probe", true}});
                    return hint(r.ok ? "Cross-probed net " + net : r.error);
                }
            }
        }
    }
    // 3. Selected layout instance -> device cross-probe
    for (const int64_t id : selection_) {
        if (id < 0) {
            for (const auto& i : session_.workspace().library(lib_.toStdString()).layoutInstances(cell_.toStdString(), view_.toStdString())) {
                if (i.id == -id) {
                    const QString cn = QString::fromStdString(i.cell);
                    const cmd::Result r = session_.call("cross_probe", {{"library", lib_}, {"cell", cell_}, {"instance", cn}});
                    return hint(r.ok ? "Cross-probed instance " + cn : r.error);
                }
            }
        }
    }
    hint("Cross-Probe: select a net label, routed metal, or device first");
}

// ---- Tools

oadb::Point LayoutViewer::snapped(QPointF w) const {
    const auto on = [&](double absolute) { return (int64_t)std::llround(absolute / (double)grid_) * grid_; };
    oadb::Point p{on(w.x() + flat_.originX), on(w.y() + flat_.originY)};
    // Gravity: drawing on a metal, a point within a few pixels of an edge of that metal (a placed cell's included) lands
    // on it, so a shape meets what it joins with no sliver between
    const bool drawing = tool_ == Tool::Rect || tool_ == Tool::Pin || tool_ == Tool::Path || tool_ == Tool::Polygon;
    if (!drawing || !current_) return p;
    const double reach = 6 / std::max(1e-12, canvas_->scale());
    double bestX = reach, bestY = reach;
    for (const auto& s : flat_.shapes) {
        if (flat_.layers[s.layer].key.first != current_->first) continue;
        if (w.y() >= s.y0 - reach && w.y() <= s.y1 + reach)
            for (const double e : {(double)s.x0, (double)s.x1})
                if (const double d = std::abs(w.x() - e); d < bestX) { bestX = d; p.x = std::llround(e + flat_.originX); }
        if (w.x() >= s.x0 - reach && w.x() <= s.x1 + reach)
            for (const double e : {(double)s.y0, (double)s.y1})
                if (const double d = std::abs(w.y() - e); d < bestY) { bestY = d; p.y = std::llround(e + flat_.originY); }
    }
    return p;
}

// A cell's outline on the layer the process's kit names for it, else the box of its own shapes: what abuts its neighbours
std::optional<layout::Rect> LayoutViewer::boundaryOf(const QString& lib, const QString& cell) const {
    oadb::Library& l = session_.workspace().library((lib.isEmpty() ? lib_ : lib).toStdString());
    const QJsonArray outline = session_.call("layout_tech_get", {{"library", QString::fromStdString(l.name())}}).value.toObject()["cell_boundary"].toArray();
    const layout::LayerKey boundary = outline.size() == 2 ? layout::LayerKey{outline[0].toInt(), outline[1].toInt()} : layout::LayerKey{-1, -1};
    std::optional<layout::Rect> all, pr;
    for (const auto& s : l.layoutShapes(cell.toStdString(), "layout")) {
        if (s.kind == "text" || s.points.empty()) continue;
        layout::Rect r{INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN};
        for (const auto& p : s.points) r = {std::min(r.x0, p.x), std::min(r.y0, p.y), std::max(r.x1, p.x), std::max(r.y1, p.y)};
        auto& into = layout::LayerKey{s.layer, s.datatype} == boundary ? pr : all;
        into = into ? layout::Rect{std::min(into->x0, r.x0), std::min(into->y0, r.y0), std::max(into->x1, r.x1), std::max(into->y1, r.y1)} : r;
    }
    if (pr) return pr;
    // A block of placed cells: its own boundary is its instances' (one level: enough to abut blocks of cells)
    for (const auto& i : l.layoutInstances(cell.toStdString(), "layout")) {
        if (i.angle != 0 || i.mirrorX) continue;
        if (const auto b = boundaryOf(QString::fromStdString(i.lib.empty() ? (lib.isEmpty() ? lib_.toStdString() : lib.toStdString()) : i.lib), QString::fromStdString(i.cell))) {
            const layout::Rect r{b->x0 + i.at.x, b->y0 + i.at.y, b->x1 + i.at.x, b->y1 + i.at.y};
            all = all ? layout::Rect{std::min(all->x0, r.x0), std::min(all->y0, r.y0), std::max(all->x1, r.x1), std::max(all->y1, r.y1)} : r;
        }
    }
    return all;
}

// Where an instance placed at `at` goes: a boundary within a few pixels of a neighbour's lines up with it (abutment), so
// cells join their rails without a zoom that resolves every database unit
oadb::Point LayoutViewer::abutted(oadb::Point at) const {
    auto mine = boundaryOf(instanceLib_, instanceMaster_);
    if (!mine) return at;
    const oadb::Point p = sch::transform(orient_.toStdString(), {mine->x0, mine->y0}), q = sch::transform(orient_.toStdString(), {mine->x1, mine->y1});
    mine = layout::Rect{std::min(p.x, q.x), std::min(p.y, q.y), std::max(p.x, q.x), std::max(p.y, q.y)};
    const double reach = 8 / std::max(1e-12, canvas_->scale());
    double bestX = reach, bestY = reach;
    oadb::Point out = at;
    for (const auto& i : session_.workspace().library(lib_.toStdString()).layoutInstances(cell_.toStdString(), view_.toStdString())) {
        if (i.angle != 0 || i.mirrorX) continue;
        const auto b = boundaryOf(QString::fromStdString(i.lib), QString::fromStdString(i.cell));
        if (!b) continue;
        const layout::Rect them{b->x0 + i.at.x, b->y0 + i.at.y, b->x1 + i.at.x, b->y1 + i.at.y};
        // my left on their right, my right on their left; bottoms and tops in line, or stacked
        for (const auto [mineX, theirsX] : {std::pair{mine->x0, them.x1}, {mine->x1, them.x0}, {mine->x0, them.x0}})
            if (const double d = std::abs((double)(at.x + mineX - theirsX)); d < bestX) { bestX = d; out.x = theirsX - mineX; }
        for (const auto [mineY, theirsY] : {std::pair{mine->y0, them.y0}, {mine->y0, them.y1}, {mine->y1, them.y0}})
            if (const double d = std::abs((double)(at.y + mineY - theirsY)); d < bestY) { bestY = d; out.y = theirsY - mineY; }
    }
    return out;
}

QPointF LayoutViewer::worldOf(oadb::Point p) const { return {(double)p.x - flat_.originX, (double)p.y - flat_.originY}; }

void LayoutViewer::hint(const QString& text) { status_->setText(text); }

// ---- Selecting

std::map<int64_t, QRectF> LayoutViewer::objectBoxes() const {
    std::map<int64_t, QRectF> out;
    const auto note = [&](int64_t object, const QRectF& r) {
        auto [it, fresh] = out.try_emplace(object, r);
        if (fresh) return;
        QRectF& b = it->second;  // by hand: united() takes a text's box, which has no size, for none
        b = QRectF(QPointF(std::min(b.left(), r.left()), std::min(b.top(), r.top())), QPointF(std::max(b.right(), r.right()), std::max(b.bottom(), r.bottom())));
    };
    for (const auto& s : flat_.shapes) if (styles_[s.layer].visible) note(s.object, QRectF(QPointF(s.x0, s.y0), QPointF(s.x1, s.y1)));
    for (const auto& l : flat_.labels) if (styles_[l.layer].visible) note(l.object, QRectF(l.x, l.y, 0, 0));
    return out;
}

int LayoutViewer::selectIds(const std::set<int64_t>& ids, const QString& mode) {
    std::set<int64_t> either = selection_, next;
    either.insert(ids.begin(), ids.end());
    for (const int64_t id : either)
        if (chosenAfter(mode, selection_.count(id), ids.count(id))) next.insert(id);
    selection_ = std::move(next);
    refreshSelection();
    return (int)selection_.size();
}

int LayoutViewer::select(const QString& kind, const QString& name, std::optional<layout::LayerKey> layer, std::optional<QRectF> window, const QString& mode) {
    std::map<int64_t, QString> texts, cells;
    std::map<int64_t, layout::LayerKey> on;
    for (const auto& l : flat_.labels) if (l.object > 0) texts[l.object] = QString::fromStdString(l.text), on[l.object] = flat_.layers[l.layer].key;
    if (layer) for (const auto& s : flat_.shapes) if (s.object > 0) on[s.object] = flat_.layers[s.layer].key;
    if (!name.isEmpty()) for (const auto& i : session_.workspace().library(lib_.toStdString()).layoutInstances(cell_.toStdString(), view_.toStdString())) cells[-i.id] = QString::fromStdString(i.cell);
    std::set<int64_t> met;
    for (const auto& [id, box] : objectBoxes()) {
        const bool text = texts.count(id) > 0;
        if (!kind.isEmpty() && kind != (id < 0 ? "instance" : text ? "text" : "shape")) continue;
        if (!name.isEmpty() && !((id < 0 || text) && named(id < 0 ? cells[id] : texts[id], name))) continue;
        if (layer && (id < 0 || on[id] != *layer)) continue;
        if (window && (box.left() < window->left() || box.right() > window->right() || box.top() < window->top() || box.bottom() > window->bottom())) continue;
        met.insert(id);
    }
    return selectIds(met, mode);
}

QJsonObject LayoutViewer::chosen() const {
    QJsonArray shapes, instances;
    for (const int64_t id : selection_) (id > 0 ? shapes : instances).append((double)std::abs(id));
    return {{"shapes", shapes}, {"instances", instances}};
}

void LayoutViewer::choose(const QJsonObject& made) {
    std::set<int64_t> ids;
    for (const auto& s : made["shapes"].toArray()) ids.insert((int64_t)s.toDouble());
    for (const auto& i : made["instances"].toArray()) ids.insert(-(int64_t)i.toDouble());
    selectIds(ids);
}

bool LayoutViewer::change(const char* command, QJsonObject args) {
    args["library"] = lib_, args["cell"] = cell_, args["view"] = view_;
    const cmd::Result r = session_.call(command, args);
    if (!r.ok) {
        hint(r.error);
        return false;
    }
    selection_.clear();
    reload();
    choose(r.value.isArray() ? QJsonObject{{"shapes", r.value}} : r.value.isDouble() ? QJsonObject{{"instances", QJsonArray{r.value}}} : r.value.toObject());
    return true;
}

std::optional<layout::LayerKey> LayoutViewer::layerSelected() const {
    for (const auto& s : flat_.shapes) if (s.object > 0 && selection_.count(s.object)) return flat_.layers[s.layer].key;
    for (const auto& l : flat_.labels) if (l.object > 0 && selection_.count(l.object)) return flat_.layers[l.layer].key;
    return std::nullopt;
}

int LayoutViewer::underPointer(QPointF w) {
    if (tool_ != Tool::Select || rulerMode_) return on::Tool;
    const std::set<int64_t> before = selection_;
    const QJsonObject hit = selectAt(w);
    if (hit.isEmpty()) return on::Nothing;
    const int64_t id = (int64_t)hit["object"].toDouble();
    if (before.size() > 1 && before.count(id)) {  // one of several: they stay chosen
        selectIds(before);
        return on::Several;
    }
    return id < 0 ? on::Instance : hit.contains("text") ? on::Label : on::Shape;
}

QJsonArray LayoutViewer::menuAt(QPointF w) {
    const std::unique_ptr<QMenu> menu(itemsFor(this, underPointer(w)));
    return listed(*menu);
}

void LayoutViewer::fitSelection() {
    layout::Box box;
    for (const auto& [id, r] : objectBoxes())
        if (selection_.count(id)) box.add(r.left(), r.top()), box.add(r.right(), r.bottom());
    if (box.empty()) return hint("Select something first");
    const double margin = std::max({box.x1 - box.x0, box.y1 - box.y0, 100.0}) * 0.1;
    canvas_->zoomTo(box.x0 - margin + flat_.originX, box.y0 - margin + flat_.originY, box.x1 + margin + flat_.originX, box.y1 + margin + flat_.originY);
}

// ---- The clipboard, and turning

void LayoutViewer::carry(const QJsonObject& content, oadb::Point at) {
    carried_ = content;
    carriedAt_ = at;
    // What follows the cursor: each object's box, turned; all in one past a few hundred
    std::vector<layout::Box> boxes;
    const auto add = [&](const layout::Box& b, const layout::Xform& by) {
        layout::Box out;
        for (const auto& [x, y] : {std::pair{b.x0, b.y0}, {b.x1, b.y0}, {b.x1, b.y1}, {b.x0, b.y1}}) {
            double ox, oy;
            by.apply(x, y, ox, oy);
            const oadb::Point t = sch::transform(orient_.toStdString(), {std::llround(ox) - at.x, std::llround(oy) - at.y});
            out.add((double)(t.x + at.x), (double)(t.y + at.y));
        }
        boxes.push_back(out);
    };
    for (const auto& v : content["shapes"].toArray()) {
        layout::Box b;
        for (const auto& p : v.toObject()["points"].toArray()) b.add(p.toArray()[0].toDouble(), p.toArray()[1].toDouble());
        if (!b.empty()) add(b, {});
    }
    std::map<QString, layout::Box> masters;
    const QString from = content["library"].toString(lib_);
    for (const auto& v : content["instances"].toArray()) {
        const QJsonObject o = v.toObject();
        const QString lib = o["library"].toString().isEmpty() ? from : o["library"].toString(), key = lib + "/" + o["cell"].toString();
        if (!masters.count(key)) {
            try {
                masters[key] = layout::Hierarchy(session_.workspace(), lib.toStdString(), o["cell"].toString().toStdString(), o["view"].toString().isEmpty() ? "layout" : o["view"].toString().toStdString()).box();
            } catch (const std::exception&) {  // the command that places it says what is wrong
                masters[key] = {};
            }
        }
        if (masters[key].empty()) continue;
        const auto pair = [&](const char* k) { return oadb::Point{(int64_t)o[k].toArray()[0].toDouble(), (int64_t)o[k].toArray()[1].toDouble()}; };
        oadb::LayoutInstance i;
        i.at = pair("at"), i.angle = o["angle"].toDouble(), i.mag = o["mag"].toDouble(1), i.mirrorX = o["mirrorX"].toBool();
        i.cols = o["cols"].toInt(1), i.rows = o["rows"].toInt(1);
        if (o.contains("colStep")) i.colStep = pair("colStep"), i.rowStep = pair("rowStep");
        for (const int col : std::set<int>{0, i.cols - 1}) for (const int row : std::set<int>{0, i.rows - 1}) add(masters[key], layout::Xform::of(i, col, row));
    }
    if (boxes.size() > 300) {
        layout::Box all;
        for (const auto& b : boxes) all.add(b.x0, b.y0), all.add(b.x1, b.y1);
        boxes = {all};
    }
    canvas_->ghost.clear();
    for (const auto& b : boxes) canvas_->ghost.push_back(QRectF(QPointF(b.x0 - flat_.originX, b.y0 - flat_.originY), QPointF(b.x1 - flat_.originX, b.y1 - flat_.originY)));
    canvas_->ghostLine = false;
    canvas_->rubber = LayoutCanvas::Rubber::Ghost;
    canvas_->rubberPoints = {worldOf(at)};
    canvas_->refreshOverlay();
}

bool LayoutViewer::turn(const QString& by) {
    if (tool_ == Tool::Instance || tool_ == Tool::Paste) {
        orient_ = QString::fromStdString(sch::turned(orient_.toStdString(), by.toStdString()));
        carry(carried_, carriedAt_);
        return true;
    }
    layout::Box box;
    for (const auto& [id, r] : objectBoxes())
        if (selection_.count(id)) box.add(r.left(), r.top()), box.add(r.right(), r.bottom());
    if (box.empty()) {
        hint("Rotate and Flip: select something first");
        return false;
    }
    const oadb::Point about = snapped({(box.x0 + box.x1) / 2, (box.y0 + box.y1) / 2});
    QJsonObject args = chosen();
    args["orient"] = by, args["x"] = (double)about.x, args["y"] = (double)about.y;
    return run("layout_objects_turn", args);
}

bool LayoutViewer::copy() {
    if (selection_.empty()) {
        hint("Copy: select something first");
        return false;
    }
    QJsonValue content;
    if (!run("layout_objects_get", chosen(), &content)) return false;
    toClipboard("layout", content.toObject());
    hint(QString("Copied %1 object(s)").arg(selection_.size()));
    return true;
}

bool LayoutViewer::cut() {
    if (!copy()) return false;
    deleteSelection();
    return lastError_.isEmpty();
}

bool LayoutViewer::startPaste() {
    QString error;
    const QJsonObject content = fromClipboard("layout", &error);
    if (content.isEmpty()) {
        hint(error);
        return false;
    }
    startTool(Tool::Paste);
    carry(content, {0, 0});
    QRectF all;
    for (const QRectF& g : canvas_->ghost) all = all.isNull() ? g : all.united(g);
    carry(content, snapped(all.center()));  // held by its middle, on the grid
    return true;
}

bool LayoutViewer::descend(bool inPlace) {
    if (selection_.size() == 1 && *selection_.begin() < 0)
        for (const auto& i : session_.workspace().library(lib_.toStdString()).layoutInstances(cell_.toStdString(), view_.toStdString())) {
            if (i.id != -*selection_.begin()) continue;
            const QString lib = i.lib.empty() ? lib_ : QString::fromStdString(i.lib), cell = QString::fromStdString(i.cell), view = i.view.empty() ? "layout" : QString::fromStdString(i.view);
            const QString into = lib + "/" + cell + "/" + view;
            const auto before = session_.inPlace.find(into);
            const std::optional<QJsonObject> was = before == session_.inPlace.end() ? std::nullopt : std::optional<QJsonObject>(before->second);
            session_.inPlace.erase(into);
            if (inPlace) {
                // Which of an array: the one that was clicked
                int col = 0, row = 0;
                if (lastAt_) {
                    const layout::Box b = layout::Hierarchy(session_.workspace(), lib.toStdString(), cell.toStdString(), view.toStdString()).box();
                    for (int c = 0; c < i.cols; ++c)
                        for (int r = 0; r < i.rows; ++r) {
                            double x, y;
                            layout::Xform::of(i, c, r).back().apply((double)lastAt_->x, (double)lastAt_->y, x, y);
                            if (x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1) col = c, row = r;
                        }
                }
                QJsonArray around = around_;
                around.append(QJsonObject{{"library", lib_}, {"cell", cell_}, {"view", view_}, {"instance", (double)i.id}, {"col", col}, {"row", row}});
                const QPointF centre = canvas_->toWorld(QPointF(canvas_->width() / 2.0, canvas_->height() / 2.0));
                double x, y;
                layout::Xform::of(i, col, row).back().apply(centre.x() + flat_.originX, centre.y() + flat_.originY, x, y);
                session_.inPlace[into] = {{"around", around}, {"centre", QJsonArray{x, y}}, {"scale", canvas_->scale() * i.mag}};
            }
            const cmd::Result r = session_.call("editor_open", {{"library", lib}, {"cell", cell}, {"view", view}});
            if (!r.ok) {
                session_.inPlace.erase(into);
                if (was) session_.inPlace[into] = *was;
                hint(r.error);
                return false;
            }
            session_.cameFrom[into] = {{"library", lib_}, {"cell", cell_}, {"view", view_}};
            emit session_.changed();  // a window that was open already draws its surroundings, or no longer
            return true;
        }
    hint(QString(inPlace ? "Edit in Place" : "Descend") + ": select one placed cell");
    return false;
}

bool LayoutViewer::goBack() {
    const auto from = session_.cameFrom.find(key());
    if (from == session_.cameFrom.end()) {
        hint("Return: this layout was opened by itself, not descended into");
        return false;
    }
    const QJsonObject to = from->second;
    const cmd::Result r = session_.call("editor_open", to);
    if (!r.ok) hint(r.error);
    else if (session_.inPlace.erase(key())) emit session_.changed();
    return r.ok;
}

// ---- The Properties panel

static const QStringList kEnds = {"flush", "round", "extended"}, kAngles = {"0", "90", "180", "270"}, kYesNo = {"no", "yes"};

void LayoutViewer::refreshPanel() {
    if (panel_->isHidden() || (!panelStale_ && panelOf_ == selection_)) return;
    panelStale_ = false;
    panelOf_ = selection_;
    if (selection_.empty()) return panel_->setProperties("Select something to see its properties", {});
    if (selection_.size() > 5000) return panel_->setProperties(QString("%1 objects: too many to list. layout_objects_set changes them all").arg(selection_.size()), {});
    QJsonObject where = chosen();
    where["library"] = lib_, where["cell"] = cell_, where["view"] = view_;
    const QJsonObject o = session_.call("layout_objects_get", where).value.toObject();
    const double um = canvas_->micronsPerDbu;
    const auto length = [&](double dbu) { return QString::number(dbu * um, 'g', 12); };
    std::map<layout::LayerKey, QString> names;
    QStringList layers;
    for (int k = 0; k < layerTree_->topLevelItemCount(); ++k) {
        const QPoint key = layerTree_->topLevelItem(k)->data(0, Qt::UserRole).toPoint();
        names[{key.x(), key.y()}] = layerTree_->topLevelItem(k)->text(0);
        layers << layerTree_->topLevelItem(k)->text(0);
    }
    std::vector<std::vector<Property>> each;
    int paths = 0, texts = 0, polygons = 0;
    for (const auto& v : o["shapes"].toArray()) {
        const QJsonObject s = v.toObject();
        oadb::LayoutShape shape;
        shape.kind = s["kind"].toString().toStdString();
        layout::Box b;
        for (const auto& p : s["points"].toArray()) {
            shape.points.push_back({(int64_t)p.toArray()[0].toDouble(), (int64_t)p.toArray()[1].toDouble()});
            b.add(p.toArray()[0].toDouble(), p.toArray()[1].toDouble());
        }
        std::vector<Property> p{{"layer", "Layer", names[{s["layer"].toInt(), s["datatype"].toInt()}], layers}};
        if (shape.kind == "text") ++texts, p.push_back({"text", "Text", s["text"].toString()});
        else if (shape.kind == "path") {
            ++paths;
            p.push_back({"width", "Width (µm)", length(s["width"].toDouble()), {}, "Of the wire"});
            p.push_back({"pathType", "Ends", kEnds.value(s["pathType"].toInt()), kEnds, "Extended ends reach half a width past the last point"});
        } else {
            ++polygons;
            if (layout::rectangleOf(shape)) {
                p.push_back({"w", "Width (µm)", length(b.x1 - b.x0), {}, "Left to right; the left edge stays"});
                p.push_back({"h", "Height (µm)", length(b.y1 - b.y0), {}, "Bottom to top; the lower edge stays"});
            }
        }
        p.push_back({"x", "Left (µm)", length(b.x0)});
        p.push_back({"y", "Bottom (µm)", length(b.y0)});
        each.push_back(std::move(p));
    }
    for (const auto& v : o["instances"].toArray()) {
        const QJsonObject i = v.toObject();
        const auto step = [&](const char* k) { return length(i[k].toArray()[0].toDouble()) + ", " + length(i[k].toArray()[1].toDouble()); };
        std::vector<Property> p{{"master", "Cell", i["cell"].toString(), {}, "Another cell of that library replaces it"}, {"library", "Library", i["library"].toString().isEmpty() ? lib_ : i["library"].toString()},
                                {"x", "X (µm)", length(i["at"].toArray()[0].toDouble()), {}, "Of its origin"}, {"y", "Y (µm)", length(i["at"].toArray()[1].toDouble()), {}, "Of its origin"},
                                {"angle", "Angle", QString::number(i["angle"].toDouble()), kAngles, "Degrees counter-clockwise, after the mirror"}, {"mirrorX", "Mirrored", kYesNo[i["mirrorX"].toBool()], kYesNo, "Top and bottom swapped, before the angle"},
                                {"cols", "Columns", QString::number(i["cols"].toInt())}, {"rows", "Rows", QString::number(i["rows"].toInt())}};
        if (i["cols"].toInt() > 1) p.push_back({"colStep", "Column step (µm)", step("colStep"), {}, "x, y from one column to the next"});
        if (i["rows"].toInt() > 1) p.push_back({"rowStep", "Row step (µm)", step("rowStep"), {}, "x, y from one row to the next"});
        each.push_back(std::move(p));
    }
    QStringList what;
    for (const auto& [n, name] : {std::pair{polygons, "shape"}, {paths, "path"}, {texts, "label"}, {(int)o["instances"].toArray().size(), "placed cell"}})
        if (n) what << QString("%1 %2%3").arg(n).arg(name, n > 1 ? "s" : "");
    panel_->setProperties(what.join(", "), inCommon(each));
}

void LayoutViewer::setProperty(const QString& name, const QString& text) {
    const auto back = [&](const QString& why) {  // a refused value goes back to what it was
        panelStale_ = true;
        refreshPanel();
        hint("✗ " + why);
    };
    bool good = true;
    const auto length = [&](const QString& s) {  // microns to whole database units
        bool ok = false;
        const double dbu = s.trimmed().toDouble(&ok) / canvas_->micronsPerDbu;
        good = good && ok && std::abs(dbu - std::round(dbu)) < 1e-6 * std::max(1.0, std::abs(dbu));
        return std::round(dbu);
    };
    QJsonValue value;
    const QString v = text.trimmed();
    if (name == "layer") value = v.section(' ', -1);  // "Metal1  8/0"
    else if (name == "pathType") value = kEnds.indexOf(v), good = kEnds.contains(v);
    else if (name == "mirrorX") value = v == "yes", good = kYesNo.contains(v);
    else if (name == "angle" || name == "cols" || name == "rows") value = v.toDouble(&good);
    else if (name == "text" || name == "master" || name == "library") value = v;
    else if (name == "colStep" || name == "rowStep") value = QJsonArray{length(v.section(',', 0, 0)), length(v.section(',', 1))};
    else value = length(v);
    if (!good) return back(v + (name == "pathType" || name == "mirrorX" ? " is not one of the choices" : name.endsWith("Step") ? " is not x, y in microns" : QString(" is not a number, or falls between the drawing's steps of %1 µm").arg(canvas_->micronsPerDbu)));
    QJsonObject args = chosen();
    args["values"] = QJsonObject{{name, value}};
    if (!run("layout_objects_set", args)) back(lastError_);
}

QString LayoutViewer::currentLayerName() const {
    return current_ ? QString("%1/%2").arg(current_->first).arg(current_->second) : QString();
}

bool LayoutViewer::currentIsMetal(QString* name) const {
    if (!current_) return false;
    const QJsonObject tech = session_.call("layout_tech_get", {{"library", lib_}}).value.toObject();
    for (const auto& l : tech["layers"].toArray())
        if (l.toObject()["layer"].toInt() == current_->first && l.toObject()["datatype"].toInt() == current_->second)
            for (const auto& m : tech["metals"].toArray())
                if (m.toObject()["name"].toString() == l.toObject()["name"].toString()) {
                    *name = m.toObject()["name"].toString();
                    return true;
                }
    return false;
}

bool LayoutViewer::run(const QString& command, QJsonObject args, QJsonValue* value) {
    args["library"] = lib_;
    args["cell"] = cell_;
    args["view"] = view_;
    const cmd::Result r = session_.call(command, args);
    if (!r.ok) {
        lastError_ = r.error;
        hint(r.error);
        return false;
    }
    lastError_.clear();
    if (value) *value = r.value;
    return true;
}

void LayoutViewer::setCurrentLayer(int layer, int datatype) {
    current_ = layout::LayerKey{layer, datatype};
    for (int k = 0; k < layerTree_->topLevelItemCount(); ++k)
        if (layerTree_->topLevelItem(k)->data(0, Qt::UserRole).toPoint() == QPoint(layer, datatype)) layerTree_->setCurrentItem(layerTree_->topLevelItem(k));
}

void LayoutViewer::setTool(Tool t) {
    tool_ = t;
    canvas_->dragSelects = t == Tool::Select && !rulerMode_;
    finish_->setEnabled(t == Tool::Path || t == Tool::Polygon);
    if (options_->has(nameOf(t))) options_->show(nameOf(t));
    else options_->hide();
}

oadb::Point LayoutViewer::held(oadb::Point at) const {
    const QString angle = options_->value(nameOf(tool_), "angle");
    if (points_.empty() || angle.isEmpty() || angle == "any") return at;
    const oadb::Point a = points_.back();
    const int64_t dx = at.x - a.x, dy = at.y - a.y, w = std::abs(dx), h = std::abs(dy);
    if (angle == "diagonal" && 2 * w < 5 * h && 2 * h < 5 * w) {  // nearer to a diagonal than to an axis
        const int64_t d = std::llround((double)(w + h) / 2 / (double)grid_) * grid_;
        return {a.x + (dx < 0 ? -d : d), a.y + (dy < 0 ? -d : d)};
    }
    return w >= h ? oadb::Point{at.x, a.y} : oadb::Point{a.x, at.y};
}

// The instance to place, with its array, on the cursor
void LayoutViewer::carryInstance() {
    const auto count = [&](const char* k) { return options_->value("instance", k).toInt(); };
    const int cols = count("columns"), rows = count("rows");
    QJsonObject i{{"library", instanceLib_}, {"cell", instanceMaster_}, {"at", QJsonArray{0, 0}}, {"cols", cols}, {"rows", rows}};
    std::optional<layout::Rect> b;
    if (cols > 1 || rows > 1) b = boundaryOf(instanceLib_, instanceMaster_);
    const auto pitch = [&](const char* k, int64_t own) {
        const QString um = options_->value("instance", k);
        return um.isEmpty() ? (double)own : std::round(um.toDouble() / canvas_->micronsPerDbu);
    };
    i["colStep"] = QJsonArray{pitch("column_pitch", b ? b->x1 - b->x0 : 0), 0};
    i["rowStep"] = QJsonArray{0, pitch("row_pitch", b ? b->y1 - b->y0 : 0)};
    carry({{"instances", QJsonArray{i}}}, {0, 0});
}

void LayoutViewer::startTool(Tool t) {
    QString metal;
    if ((t == Tool::Move || t == Tool::Copy || t == Tool::Stretch) && selection_.empty()) {
        setTool(Tool::Select);
        return hint("Select something first");
    }
    if (t == Tool::Via && !currentIsMetal(&metal)) {
        setTool(Tool::Select);
        return hint("Choose a metal layer for the via's lower side");
    }
    points_.clear();
    canvas_->rubber = LayoutCanvas::Rubber::None;
    canvas_->rubberPoints.clear();
    canvas_->ghost.clear();
    canvas_->ghostLine = true;
    orient_ = "R0";
    setTool(t);
    switch (t) {
        case Tool::Rect: hint("Rectangle: click two corners. Esc ends."); break;
        case Tool::Path: hint("Path: click its points, Enter ends it."); break;
        case Tool::Polygon: hint("Polygon: click its points, Enter closes it."); break;
        case Tool::Via: hint("Via: click where its cuts go."); break;
        case Tool::Label: hint("Label: click where it goes."); break;
        case Tool::Pin: hint("Pin: click two corners."); break;
        case Tool::Instance:
            hint("Instance: click where " + instanceMaster_ + " goes. Shift+O turns it, a right click flips it.");
            carryInstance();
            break;
        case Tool::Paste: hint("Paste: click where it goes. Shift+O turns it, a right click flips it."); break;
        case Tool::Move: hint("Move: click a reference point, then its destination."); break;
        case Tool::Copy: hint("Copy: click a reference point, then its destination."); break;
        case Tool::MarkNet: hint("Mark Net: click a wire, and another. Esc ends."); break;
        case Tool::MarkPath: hint("Path between two points: click both, on the same net."); break;
        case Tool::Stretch: hint("Stretch: click an edge of the selection, then where it goes."); break;
        default: break;
    }
    canvas_->refreshOverlay();
}

void LayoutViewer::cancelTool() {
    rulerMode_ = false;
    canvas_->rulerStart.reset();
    const bool wasIdle = tool_ == Tool::Select && points_.empty();
    setTool(Tool::Select);
    points_.clear();
    canvas_->rubber = LayoutCanvas::Rubber::None;
    canvas_->rubberPoints.clear();
    canvas_->ghost.clear();
    if (wasIdle) {
        selection_.clear();
        refreshSelection();
    }
    canvas_->refreshOverlay();
}

void LayoutViewer::click(QPointF w, bool extend) {
    if (rulerMode_) {
        const QPointF at = worldOf(snapped(w));
        if (!canvas_->rulerStart) {
            canvas_->rulerStart = at;
        } else {
            canvas_->rulers.push_back({*canvas_->rulerStart, at});
            canvas_->rulerStart.reset();
            rulerMode_ = false;
            setTool(tool_);
        }
        canvas_->visibilityChanged();
        return;
    }
    if (tool_ == Tool::Select) return void(selectAt(w, extend));
    if (tool_ != Tool::MarkNet && tool_ != Tool::MarkPath) return toolPoint(held(snapped(w)));
    const oadb::Point at{std::llround(w.x() + flat_.originX), std::llround(w.y() + flat_.originY)};
    if (tool_ == Tool::MarkNet) return void(markNet(at));
    if (points_.empty()) {
        if (metalAt(w).isEmpty()) return hint("There is no metal shown at that point");
        points_.push_back(at);
        canvas_->rubber = LayoutCanvas::Rubber::Line;
        canvas_->rubberPoints = {w};
        return hint("And the other point, on the same net");
    }
    const oadb::Point from = points_[0];
    cancelTool();
    markNet(from, {}, at, metalAt(w));
}

void LayoutViewer::clickDbu(double x, double y, bool extend) { click({x - flat_.originX, y - flat_.originY}, extend); }

void LayoutViewer::toolPoint(oadb::Point at) {
    const auto pointJson = [](oadb::Point p) { return QJsonArray{(double)p.x, (double)p.y}; };
    const auto rubberFrom = [&](LayoutCanvas::Rubber kind) {
        canvas_->rubber = kind;
        canvas_->rubberPoints.clear();
        for (const auto& p : points_) canvas_->rubberPoints.push_back(worldOf(p));
        canvas_->cursor = worldOf(at);
        canvas_->refreshOverlay();
    };
    const auto resetRubber = [&] {
        points_.clear();
        canvas_->rubber = LayoutCanvas::Rubber::None;
        canvas_->rubberPoints.clear();
        canvas_->ghost.clear();
        canvas_->refreshOverlay();
    };
    switch (tool_) {
        case Tool::Rect:
        case Tool::Pin: {
            points_.push_back(at);
            if (points_.size() == 1) return rubberFrom(LayoutCanvas::Rubber::Box);
            const oadb::Point a = points_[0];
            resetRubber();
            if (tool_ == Tool::Rect) {
                run("layout_shape_add", {{"layer", currentLayerName()}, {"kind", "rect"}, {"points", QJsonArray{pointJson(a), pointJson(at)}}});
            } else {
                QString metal;
                if (!currentIsMetal(&metal)) return hint("A pin goes on a metal: choose one in the layer panel");
                run("layout_pin_add", {{"name", options_->value("pin", "text")}, {"metal", metal},
                                       {"box", QJsonArray{(double)std::min(a.x, at.x), (double)std::min(a.y, at.y), (double)std::max(a.x, at.x), (double)std::max(a.y, at.y)}}});
            }
            return;
        }
        case Tool::Path:
        case Tool::Polygon:
            if (points_.empty() || !(points_.back() == at)) points_.push_back(at);
            return rubberFrom(tool_ == Tool::Path ? LayoutCanvas::Rubber::Line : LayoutCanvas::Rubber::Closed);
        case Tool::Via: {
            QString metal;
            if (currentIsMetal(&metal)) run("layout_via_add", {{"from", metal}, {"at", pointJson(at)}, {"cols", options_->value("via", "columns").toInt()}, {"rows", options_->value("via", "rows").toInt()}});
            return;
        }
        case Tool::Label:
            run("layout_shape_add", {{"layer", currentLayerName()}, {"kind", "text"}, {"points", QJsonArray{pointJson(at)}}, {"text", options_->value("label", "text")}});
            return;
        case Tool::Instance:
            at = abutted(at);
            {
                const QJsonObject i = carried_["instances"].toArray()[0].toObject();
                const auto step = [&](const char* k) { return oadb::Point{(int64_t)i[k].toArray()[0].toDouble(), (int64_t)i[k].toArray()[1].toDouble()}; };
                oadb::LayoutInstance turned;
                turned.cols = i["cols"].toInt(1), turned.rows = i["rows"].toInt(1), turned.colStep = step("colStep"), turned.rowStep = step("rowStep");
                if ((turned.cols > 1 && turned.colStep.x == 0) || (turned.rows > 1 && turned.rowStep.y == 0)) return hint("An array of " + instanceMaster_ + " needs its pitch: it has no size of its own to go by");
                layout::turn(turned, orient_.toStdString());
                QJsonObject args{{"master", instanceMaster_}, {"at", pointJson(at)}, {"angle", turned.angle}, {"mirrorX", turned.mirrorX}};
                if (turned.cols * turned.rows > 1) args["cols"] = turned.cols, args["rows"] = turned.rows, args["colStep"] = pointJson(turned.colStep), args["rowStep"] = pointJson(turned.rowStep);
                if (!instanceLib_.isEmpty()) args["masterLibrary"] = instanceLib_;
                run("layout_instance_add", args);
            }
            return;
        case Tool::Paste: {
            QJsonValue made;
            if (!run("layout_objects_add", {{"content", carried_}, {"dx", (double)(at.x - carriedAt_.x)}, {"dy", (double)(at.y - carriedAt_.y)}, {"orient", orient_}, {"x", (double)carriedAt_.x}, {"y", (double)carriedAt_.y}}, &made)) return;
            resetRubber();
            setTool(Tool::Select);
            choose(made.toObject());
            return;
        }
        case Tool::Move:
        case Tool::Copy: {
            points_.push_back(at);
            if (points_.size() == 1) {
                canvas_->ghost = canvas_->selectedBoxes;
                return rubberFrom(LayoutCanvas::Rubber::Ghost);
            }
            const oadb::Point a = points_[0];
            const bool move = tool_ == Tool::Move;
            resetRubber();
            QJsonArray shapes, instances;
            for (int64_t o : selection_) (o > 0 ? shapes : instances).append((double)std::abs(o));
            QJsonValue made;
            QJsonObject args{{"shapes", shapes}, {"instances", instances}, {"dx", (double)(at.x - a.x)}, {"dy", (double)(at.y - a.y)}};
            if (!move) args["copies"] = options_->value("copy", "copies").toInt();
            if (run(move ? "layout_objects_move" : "layout_objects_copy", args, &made)) {
                setTool(Tool::Select);
                if (!move) choose(made.toObject());
            }
            return;
        }
        case Tool::Stretch: {
            if (points_.empty()) {
                // The nearest edge of the selected shapes within a few pixels: its end points are what move
                const double reach = 8.0 / canvas_->scale();
                std::optional<std::pair<oadb::Point, oadb::Point>> edge;
                double bestDistance = reach;
                stretchShapes_.clear();
                for (const auto& shape : session_.workspace().library(lib_.toStdString()).layoutShapes(cell_.toStdString(), view_.toStdString())) {
                    if (!selection_.count(shape.id) || shape.kind != "polygon") continue;
                    for (size_t k = 0; k + 1 < shape.points.size(); ++k) {
                        const oadb::Point p = shape.points[k], q = shape.points[k + 1];
                        const double dx = (double)(q.x - p.x), dy = (double)(q.y - p.y), len2 = std::max(1.0, dx * dx + dy * dy);
                        const double u = std::clamp(((at.x - p.x) * dx + (at.y - p.y) * dy) / len2, 0.0, 1.0);
                        const double dist = std::hypot(p.x + u * dx - at.x, p.y + u * dy - at.y);
                        if (dist <= bestDistance) {
                            bestDistance = dist;
                            edge = {p, q};
                            stretchShapes_ = {shape.id};
                        }
                    }
                }
                if (!edge) return hint("Stretch: click on an edge of a selected polygon");
                stretchWindow_ = {std::min(edge->first.x, edge->second.x), std::min(edge->first.y, edge->second.y), std::max(edge->first.x, edge->second.x), std::max(edge->first.y, edge->second.y)};
                stretchX_ = edge->first.x == edge->second.x;   // an upright edge moves sideways
                stretchY_ = edge->first.y == edge->second.y;   // and a level one up and down
                points_.push_back(at);
                return rubberFrom(LayoutCanvas::Rubber::Line);
            }
            const oadb::Point a = points_[0];
            resetRubber();
            QJsonArray ids;
            for (int64_t id : stretchShapes_) ids.append((double)id);
            const bool free = !stretchX_ && !stretchY_;
            if (run("layout_stretch", {{"shapes", ids}, {"window", QJsonArray{(double)stretchWindow_[0], (double)stretchWindow_[1], (double)stretchWindow_[2], (double)stretchWindow_[3]}},
                                       {"dx", stretchX_ || free ? (double)(at.x - a.x) : 0.0}, {"dy", stretchY_ || free ? (double)(at.y - a.y) : 0.0}}))
                setTool(Tool::Select);
            return;
        }
        default:
            return;
    }
}

void LayoutViewer::finishTool() {
    if (tool_ != Tool::Path && tool_ != Tool::Polygon) return;
    QJsonArray points;
    for (const auto& p : points_) points.append(QJsonArray{(double)p.x, (double)p.y});
    const bool isPath = tool_ == Tool::Path;
    const size_t have = points_.size();
    points_.clear();
    canvas_->rubber = LayoutCanvas::Rubber::None;
    canvas_->rubberPoints.clear();
    canvas_->refreshOverlay();
    if (have < (isPath ? 2u : 3u)) return hint(isPath ? "A path needs two points" : "A polygon needs three points");
    QJsonObject args{{"layer", currentLayerName()}, {"kind", isPath ? "path" : "polygon"}, {"points", points}};
    if (isPath) {
        QString metal;
        double width = 200;
        if (currentIsMetal(&metal))
            for (const auto& m : session_.call("layout_tech_get", {{"library", lib_}}).value.toObject()["metals"].toArray())
                if (m.toObject()["name"].toString() == metal) width = m.toObject()["minWidth"].toDouble();
        if (const QString um = options_->value("path", "width"); !um.isEmpty()) width = std::round(um.toDouble() / canvas_->micronsPerDbu);
        args["width"] = width;
        args["pathType"] = options_->value("path", "ends") == "flush" ? 0 : 2;
    }
    run("layout_shape_add", args);
}

void LayoutViewer::deleteSelection() {
    if (selection_.empty()) return hint("Select something first");
    QJsonArray shapes, instances;
    for (int64_t o : selection_) (o > 0 ? shapes : instances).append((double)std::abs(o));
    run("layout_objects_delete", {{"shapes", shapes}, {"instances", instances}});
}

void LayoutViewer::undo() {
    const cmd::Result r = session_.call("edit_undo", {{"library", lib_}});
    hint(r.ok ? "Undid " + r.value.toString() : r.error);
}

void LayoutViewer::redo() {
    const cmd::Result r = session_.call("edit_redo", {{"library", lib_}});
    hint(r.ok ? "Redid " + r.value.toString() : r.error);
}

void LayoutViewer::askLabel(Tool t) {
    bool ok = false;
    const QString text = QInputDialog::getText(this, t == Tool::Pin ? "Pin" : "Label", t == Tool::Pin ? "Net name" : "Text", QLineEdit::Normal, options_->value(nameOf(t), "text"), &ok);
    if (!ok || text.isEmpty()) return;
    setToolText(text);
    startTool(t);
}

// A master from any library with layouts: a standard cell, a pad, a block, or a cell of this one
void LayoutViewer::askPlaceInstance() {
    QDialog d(this);
    d.setWindowTitle("Place an instance");
    auto* form = new QFormLayout(&d);
    auto *libs = new QComboBox(&d), *cells = new QComboBox(&d);
    libs->setAccessibleName("Library");
    cells->setAccessibleName("Cell");
    form->addRow("Library", libs);
    form->addRow("Cell", cells);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    const auto fill = [&] {
        cells->clear();
        const std::string l = libs->currentText().toStdString();
        if (l.empty()) return;
        oadb::Library& lib = session_.workspace().library(l);
        for (const auto& c : lib.cells())
            for (const auto& v : lib.views(c))
                if (v.type == "layout" && !(libs->currentText() == lib_ && QString::fromStdString(c) == cell_)) cells->addItem(QString::fromStdString(c));
    };
    for (const auto& l : session_.workspace().libraries()) {
        bool layouts = false;
        for (const auto& c : session_.workspace().library(l).cells())
            for (const auto& v : session_.workspace().library(l).views(c)) layouts = layouts || v.type == "layout";
        if (layouts) libs->addItem(QString::fromStdString(l));
    }
    connect(libs, &QComboBox::currentTextChanged, &d, fill);
    libs->setCurrentText(instanceLib_.isEmpty() ? lib_ : instanceLib_);
    fill();
    if (!instanceMaster_.isEmpty()) cells->setCurrentText(instanceMaster_);
    if (d.exec() != QDialog::Accepted || cells->currentText().isEmpty()) return;
    instanceLib_ = libs->currentText() == lib_ ? QString() : libs->currentText();
    instanceMaster_ = cells->currentText();
    startTool(Tool::Instance);
}

// A generated device: its form, then its master on the cursor to place
void LayoutViewer::askDevice(const QString& command, const QJsonObject& prefill) {
    const cmd::Command* c = session_.registry().find(command);
    if (!c) return;
    CommandForm form(*c, prefill, this);
    if (form.exec() != QDialog::Accepted) return;
    QJsonObject args;
    QString error;
    if (!form.arguments(&args, &error)) return hint(error);
    const cmd::Result r = session_.call(command, args);
    if (!r.ok) return hint(r.error);
    instanceMaster_ = r.value.toString();
    instanceLib_.clear();  // a generated device is this library's
    startTool(Tool::Instance);
}

QJsonObject LayoutViewer::selectAtDbu(double x, double y) { return selectAt({x - flat_.originX, y - flat_.originY}); }

void LayoutViewer::zoomToMicrons(double x0, double y0, double x1, double y1) {
    const double um = canvas_->micronsPerDbu;
    canvas_->zoomTo(x0 / um, y0 / um, x1 / um, y1 / um);
}

void LayoutViewer::startRuler() {
    cancelTool();
    rulerMode_ = true;
    setTool(tool_);
    canvas_->rulerStart.reset();
    status_->setText("Click the ruler's two ends");
}

void LayoutViewer::clearRulers() {
    canvas_->rulers.clear();
    canvas_->rulerStart.reset();
    rulerMode_ = false;
    setTool(tool_);
    canvas_->visibilityChanged();
}

}  // namespace app
