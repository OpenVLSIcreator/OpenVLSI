#pragma once
// A plot of waveforms over one x (time, frequency, a sweep), in strips one above another: each strip with its own left y axis,
// and a right one for traces in another unit. Linear or log axes. A drag zooms to the box dragged (undone by undoZoom), a drag
// of a curve into another strip moves it there, the wheel zooms about the pointer, a click places cursor A (with shift, cursor B),
// markers are dragged, a double click fits. It can draw its traces on a Smith chart instead (reflections: S11 and the like), or
// one signal against another (x-y: the viewer gives each trace the other's values as its x).
#include "app/wave_search.h"

#include <QJsonObject>
#include <QWidget>

#include <complex>
#include <map>
#include <optional>
#include <vector>

namespace app {

struct PlotTrace {
    QString name;
    QColor color;
    std::vector<double> x, y;
    std::vector<std::complex<double>> z = {};  // the waveform as it is, for the Smith chart (empty: none)
    int strip = 0;
    QString unit = {};
    bool dashed = false;  // past the palette's colours
};

// A marker: point (on a trace, at x), vertical (x), horizontal (y, on a strip's axis), delta (a trace at x and at x2), edge (the
// nth crossing of level y by a trace, rising, falling or either), spec (a limit y a trace must stay under, "max", or over, "min")
struct Marker {
    QString name, kind;
    int trace = -1;
    double x = 0, x2 = 0, y = 0;
    int n = 1, strip = 0, axis = 0;
    QString edge = "either", sense = "max";
};

QString si(double v, int digits = 4);  // 1.5k, 10u, -3.2m

class Plot : public QWidget {
    Q_OBJECT
public:
    explicit Plot(QWidget* parent = nullptr);

    // fit: show all of them; else the view stays (a trace moved between strips, colours changed)
    void setTraces(std::vector<PlotTrace> traces, bool logX, const QString& xLabel, bool fitView = true);
    const std::vector<PlotTrace>& traces() const { return traces_; }

    int strips() const;
    QRectF stripRect(int strip) const;  // its drawing area, in the widget
    int stripAt(const QPointF& at) const;
    int axisOf(int trace) const;  // 0 the left, 1 the right (another unit than the strip's first trace)
    QString axisUnit(int strip, int axis) const;

    std::pair<double, double> xRange() const { return {x0_, x1_}; }
    std::pair<double, double> yRange(int strip = 0, int axis = 0) const;
    bool logX() const { return logX_; }
    bool logY() const { return logY_; }
    void setLog(bool x, bool y);  // throws when an axis to be log has nothing positive
    void fit();
    void setXRange(double lo, double hi);
    void setYRange(int strip, int axis, double lo, double hi);  // throws on lo >= hi
    bool undoZoom();  // false: nothing to undo
    void remember();  // the view as it is, for undoZoom

    void setSmith(bool on);
    bool smith() const { return smith_; }
    void setHint(const QString& what) { hint_ = what; }  // said where nothing is plotted yet
    void setXY(bool on) { xy_ = on; update(); }
    bool xy() const { return xy_; }
    void setSearchHits(const std::vector<WaveHit>& hits, int activeIndex = -1);
    void clearSearchHits();
    const std::vector<WaveHit>& searchHits() const { return searchHits_; }
    int activeSearchHit() const { return activeSearchHit_; }

    // cursors A (0) and B (1), at an x value
    void setCursor(int k, double x);
    std::optional<double> cursor(int k) const { return cursors_[k]; }
    std::optional<double> valueAt(const PlotTrace& t, double x) const;  // interpolated on the plot's x scale
    std::optional<std::complex<double>> complexAt(const PlotTrace& t, double x) const;

    const std::vector<Marker>& markers() const { return markers_; }
    // throws on a marker that makes no sense (no such trace, outside it, no such crossing); a name "" gets M1, M2, ...
    QString addMarker(Marker m);
    void changeMarker(const QString& name, const Marker& to);
    bool removeMarker(const QString& name);  // "": all
    void forgetTrace(int removed);           // markers of a removed trace go; later ones keep their trace
    // {name, kind, trace, x, y, x2, y2, dx, dy, slope, note}: what the marker says now
    QJsonObject markerInfo(const Marker& m) const;
    const Marker* marker(const QString& name) const;

    int traceAt(const QPointF& at) const;  // the trace drawn there, or -1
    std::optional<QPointF> mouse() const { return mouse_; }
    double xAt(double px) const;
    double yAt(int strip, int axis, double py) const;

    // Where a reflection g is drawn on the Smith chart: the unit circle (|g| = 1) centred, unless traces reach beyond it
    QPointF smithPoint(std::complex<double> g) const;

    void draw(QPainter& p);  // what the widget shows, on any device of its size (SVG)

signals:
    void cursorsChanged();
    void markersChanged();
    void traceMoved(int trace, int strip);  // dragged into another strip
    void traceClicked(int trace);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;

private:
    struct View { double x0, x1; std::map<std::pair<int, int>, std::pair<double, double>> y; };
    bool rightAxis() const;
    double px(double x) const;
    double py(int strip, int axis, double y) const;
    void paintSmith(QPainter& p);
    void paintStrip(QPainter& p, int strip);
    void paintMarkers(QPainter& p);
    bool monotonic(const PlotTrace& t) const;
    double u(double x) const { return logX_ ? std::log10(x) : x; }
    double v(double y) const { return logY_ ? std::log10(y) : y; }
    int markerAt(const QPointF& at, int* end) const;

    std::vector<PlotTrace> traces_;
    std::vector<Marker> markers_;
    std::vector<WaveHit> searchHits_;
    int activeSearchHit_ = -1;
    QString xLabel_;
    QString hint_;
    bool logX_ = false, logY_ = false, smith_ = false, xy_ = false;
    double x0_ = 0, x1_ = 1;
    std::map<std::pair<int, int>, std::pair<double, double>> fixed_;  // y limits set by hand, by (strip, axis)
    std::vector<View> history_;
    std::optional<double> cursors_[2];
    std::optional<QPointF> dragFrom_, mouse_;
    QPointF dragTo_;
    int dragTrace_ = -1, dragMarker_ = -1, dragEnd_ = 0;
    bool wheeling_ = false;
};

}  // namespace app
