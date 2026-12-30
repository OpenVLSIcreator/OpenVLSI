#include "app/clock_lcm_view.h"
#include "app/theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace app {
namespace {

QString xmlEsc(const QString& s) {
    QString out;
    out.reserve(s.size() + 8);
    for (QChar ch : s) {
        switch (ch.unicode()) {
            case '&': out += QStringLiteral("&amp;"); break;
            case '<': out += QStringLiteral("&lt;"); break;
            case '>': out += QStringLiteral("&gt;"); break;
            case '"': out += QStringLiteral("&quot;"); break;
            default: out += ch; break;
        }
    }
    return out;
}

QString fmtNs(double v) {
    return std::isfinite(v) ? QString::number(v, 'f', 3) + QStringLiteral(" ns") : QStringLiteral("—");
}

QVector<double> collectEdges(const ClockWaveformSpec& s, double span, bool includeLatency) {
    QVector<double> edges;
    if (!std::isfinite(s.period_ns) || s.period_ns <= 0.0 || !std::isfinite(span) || span <= 0.0) return edges;
    const double shift = s.phaseOffset_ns + (includeLatency ? s.latency_ns : 0.0);
    double start = std::fmod(shift, s.period_ns);
    if (start < 0.0) start += s.period_ns;
    // Cap edge count to keep rendering O(bounded) even on extreme ratios.
    constexpr int kMaxEdges = 256;
    for (double t = start; t <= span + 1e-9 && edges.size() < kMaxEdges; t += s.period_ns) {
        edges.append(t);
    }
    return edges;
}

}  // namespace

ClosestLaunchCapture analyzeClockAlignment(const ClockWaveformSpec& launch,
                                           const ClockWaveformSpec& capture,
                                           double span_ns,
                                           double minEdgeGap_ns) {
    ClosestLaunchCapture res;
    if (launch.period_ns <= 0.0 || capture.period_ns <= 0.0 || span_ns <= 0.0) {
        res.summary = QStringLiteral("Invalid clock periods or time span.");
        return res;
    }
    const QVector<double> lEdges = collectEdges(launch, span_ns, true);
    // Include one extra capture period so a launch near the end of [0, span_ns] still pairs with its next capture edge.
    const QVector<double> cEdges = collectEdges(capture, span_ns + capture.period_ns + std::max(0.0, capture.latency_ns), true);
    double bestGap = std::numeric_limits<double>::infinity();
    for (double lt : lEdges) {
        for (double ct : cEdges) {
            const double gap = ct - lt;
            if (gap > minEdgeGap_ns && gap < bestGap) {
                bestGap = gap;
                res.valid = true;
                res.launch_ns = lt;
                res.capture_ns = ct;
                res.setupWindow_ns = gap;
                res.holdMargin_ns = 0.0;
            }
        }
    }
    if (res.valid) {
        res.summary = QStringLiteral("Tightest setup window: %1 (%2 -> %3)")
                          .arg(fmtNs(res.setupWindow_ns), fmtNs(res.launch_ns), fmtNs(res.capture_ns));
    } else {
        res.summary = QStringLiteral("No distinct positive launch->capture edge pair in span.");
    }
    return res;
}

ClockLcmCanvas::ClockLcmCanvas(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Shared LCM clock axis canvas"));
    connect(qobject_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { update(); });
}

void ClockLcmCanvas::setModel(const ClockGraphModel* model) {
    model_ = model;
    if (model_ && !model_->domains().isEmpty()) {
        const QString d0 = model_->domains().first().name;
        const QString d1 = model_->domains().size() > 1 ? model_->domains().at(1).name : d0;
        setDomainPair(d0, d1);
    }
}

void ClockLcmCanvas::setDomainPair(const QString& domainA, const QString& domainB) {
    if (!model_) return;
    const ClockDomainInfo* da = model_->findDomain(domainA);
    const ClockDomainInfo* db = model_->findDomain(domainB);
    if (!da || !db) return;
    const Theme& t = Theme::current();
    a_ = {da->name, da->period_ns > 0 ? da->period_ns : 10.0, da->phaseOffset_ns, 0.5, da->maxLatency_ns,
          model_->resolvedDomainColor(da->name, t)};
    b_ = {db->name, db->period_ns > 0 ? db->period_ns : 10.0, db->phaseOffset_ns, 0.5, db->maxLatency_ns,
          model_->resolvedDomainColor(db->name, t)};
    relation_ = ClockRelation::Unknown;
    if (const ClockCrossing* c = model_->matrix().crossing(domainA, domainB)) relation_ = c->relation;
    ratio_ = model_->computeDomainRatio(domainA, domainB);
    recompute();
}

void ClockLcmCanvas::setCustomPair(const ClockWaveformSpec& a, const ClockWaveformSpec& b, ClockRelation relation) {
    a_ = a;
    b_ = b;
    relation_ = relation;
    ratio_ = ClockGraphModel::computePeriodRatio(a.period_ns, b.period_ns);
    if (relation == ClockRelation::Asynchronous || relation == ClockRelation::Exclusive) {
        ratio_.isAsynchronous = true;
    }
    recompute();
}

void ClockLcmCanvas::setShowLatency(bool show) {
    showLatency_ = show;
    recompute();
}

void ClockLcmCanvas::recompute() {
    if (ratio_.valid && !ratio_.isAsynchronous && ratio_.commonPeriod_ns > 0.0 && ratio_.commonPeriod_ns <= 1e5) {
        span_ns_ = ratio_.commonPeriod_ns;
    } else {
        span_ns_ = std::max(a_.period_ns, b_.period_ns) * 4.0;
    }
    if (!std::isfinite(span_ns_) || span_ns_ <= 0.0) span_ns_ = 40.0;
    ClockWaveformSpec ea = a_, eb = b_;
    if (!showLatency_) { ea.latency_ns = 0.0; eb.latency_ns = 0.0; }
    alignment_ = analyzeClockAlignment(ea, eb, span_ns_);
    update();
}

QVector<double> ClockLcmCanvas::risingEdges(const ClockWaveformSpec& spec, double span) const {
    return collectEdges(spec, span, showLatency_);
}

void ClockLcmCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Theme& t = Theme::current();
    p.fillRect(rect(), t.canvas);

    if (a_.domain.isEmpty() || b_.domain.isEmpty()) {
        p.setPen(t.muted);
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("Select two clock domains"));
        return;
    }

    const double left = 112.0;
    const double right = width() - 24.0;
    const double plotW = std::max(80.0, right - left);
    const auto xOf = [&](double ns) { return left + (ns / span_ns_) * plotW; };

    // Time grid
    const int ticks = 8;
    p.setFont(QFont(QStringLiteral("Menlo"), 8));
    for (int i = 0; i <= ticks; ++i) {
        const double ns = (span_ns_ * i) / ticks;
        const double x = xOf(ns);
        p.setPen(QPen(t.canvasGrid, 1.0, Qt::DotLine));
        p.drawLine(QPointF(x, 28), QPointF(x, height() - 34));
        p.setPen(t.muted);
        p.drawText(QRectF(x - 28, height() - 28, 56, 18), Qt::AlignCenter, QString::number(ns, 'f', 1));
    }

    // Header badge
    const QString hdr = ratio_.isAsynchronous
        ? QStringLiteral("ASYNC / NO SMALL LCM  —  showing %1 window").arg(fmtNs(span_ns_))
        : QStringLiteral("Shared LCM = %1 (%2 × %3 = %4 × %5)")
              .arg(fmtNs(span_ns_)).arg(ratio_.ratioA).arg(a_.domain).arg(ratio_.ratioB).arg(b_.domain);
    p.setPen(ratio_.isAsynchronous ? t.warn : t.pass);
    p.drawText(QRectF(left, 6, plotW, 18), Qt::AlignLeft | Qt::AlignVCenter, hdr);

    auto drawWave = [&](const ClockWaveformSpec& s, double yBase, double amp, const QColor& fallback) {
        const QColor col = s.color.isValid() ? s.color : fallback;
        p.setPen(col);
        p.drawText(QRectF(8, yBase - amp, left - 16, amp + 10), Qt::AlignRight | Qt::AlignVCenter,
                   QStringLiteral("%1\nT=%2").arg(s.domain, fmtNs(s.period_ns)));
        const double duty = std::clamp(s.dutyCycle, 0.1, 0.9);
        const double highW = s.period_ns * duty;
        const QVector<double> edges = risingEdges(s, span_ns_);
        p.setPen(QPen(col, 2.0));
        for (double rt : edges) {
            const double ft = std::min(span_ns_, rt + highW);
            const double nt = std::min(span_ns_, rt + s.period_ns);
            const double x0 = xOf(rt), x1 = xOf(ft), x2 = xOf(nt);
            p.drawLine(QPointF(x0, yBase), QPointF(x0, yBase - amp));
            p.drawLine(QPointF(x0, yBase - amp), QPointF(x1, yBase - amp));
            if (ft < span_ns_ - 1e-9) {
                p.drawLine(QPointF(x1, yBase - amp), QPointF(x1, yBase));
                p.drawLine(QPointF(x1, yBase), QPointF(x2, yBase));
            }
        }
    };

    const double yA = height() * 0.40;
    const double yB = height() * 0.74;
    const double amp = std::max(26.0, height() * 0.16);
    drawWave(a_, yA, amp, t.via);
    drawWave(b_, yB, amp, t.pass);

    // Highlight tightest setup window
    if (alignment_.valid) {
        const double lx = xOf(alignment_.launch_ns);
        const double cx = std::min(right, xOf(alignment_.capture_ns));
        QColor band = ratio_.isAsynchronous ? t.fail : t.via;
        band.setAlpha(t.dark ? 45 : 32);
        p.fillRect(QRectF(lx, 28, std::max(2.0, cx - lx), height() - 62), band);
        p.setPen(QPen(ratio_.isAsynchronous ? t.fail : t.via, 1.8));
        p.drawLine(QPointF(lx, yA - amp * 0.5), QPointF(cx, yB - amp * 0.5));
        const QString tag = QStringLiteral("Δ=%1").arg(fmtNs(alignment_.setupWindow_ns));
        p.drawText(QRectF((lx + cx) * 0.5 - 40, (yA + yB - amp) * 0.5 - 10, 80, 18), Qt::AlignCenter, tag);
    }
}

bool ClockLcmCanvas::exportSvg(QString* out, QString* error) const {
    if (!out) return false;
    if (a_.domain.isEmpty() || b_.domain.isEmpty()) {
        if (error) *error = QStringLiteral("No clock pair selected.");
        return false;
    }
    const Theme& t = Theme::current();
    const double w = 760.0, left = 112.0, plotW = w - left - 24.0;
    const auto xOf = [&](double ns) { return left + (ns / span_ns_) * plotW; };
    QString s;
    s += QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    s += QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 760 260\" width=\"760\" height=\"260\">\n");
    s += QStringLiteral("<rect x=\"0\" y=\"0\" width=\"760\" height=\"260\" fill=\"%1\"/>\n").arg(t.canvas.name());
    auto emitWave = [&](const ClockWaveformSpec& sp, double yBase, double amp, const QColor& fb) {
        const QColor c = sp.color.isValid() ? sp.color : fb;
        s += QStringLiteral("<text x=\"102\" y=\"%1\" text-anchor=\"end\" fill=\"%2\" font-family=\"monospace\" font-size=\"11\">%3</text>\n")
                 .arg(yBase - amp * 0.35, 0, 'f', 1).arg(c.name(), xmlEsc(sp.domain));
        const double duty = std::clamp(sp.dutyCycle, 0.1, 0.9);
        const QVector<double> edges = risingEdges(sp, span_ns_);
        for (double rt : edges) {
            const double ft = std::min(span_ns_, rt + sp.period_ns * duty);
            const double nt = std::min(span_ns_, rt + sp.period_ns);
            s += QStringLiteral("<polyline fill=\"none\" stroke=\"%1\" stroke-width=\"2\" points=\"%2,%3 %2,%4 %5,%4 %5,%3 %6,%3\"/>\n")
                     .arg(c.name()).arg(xOf(rt), 0, 'f', 1).arg(yBase, 0, 'f', 1)
                     .arg(yBase - amp, 0, 'f', 1).arg(xOf(ft), 0, 'f', 1).arg(xOf(nt), 0, 'f', 1);
        }
    };
    emitWave(a_, 110.0, 44.0, t.via);
    emitWave(b_, 200.0, 44.0, t.pass);
    s += QStringLiteral("</svg>\n");
    *out = std::move(s);
    return true;
}

bool ClockLcmCanvas::saveSvgFile(const QString& path, QString* error) const {
    QString svg;
    if (!exportSvg(&svg, error)) return false;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    const QByteArray bytes = svg.toUtf8();
    if (f.write(bytes) != bytes.size() || !f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

ClockLcmView::ClockLcmView(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Cross-domain clock LCM view"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    auto* tb = new QHBoxLayout();
    launchCombo_ = new QComboBox(this);
    launchCombo_->setAccessibleName(QStringLiteral("Launch clock"));
    captureCombo_ = new QComboBox(this);
    captureCombo_->setAccessibleName(QStringLiteral("Capture clock"));
    latencyCheck_ = new QCheckBox(QStringLiteral("Include latency"), this);
    latencyCheck_->setChecked(true);
    exportBtn_ = new QPushButton(QStringLiteral("Export SVG"), this);
    tb->addWidget(new QLabel(QStringLiteral("Launch:"), this));
    tb->addWidget(launchCombo_);
    tb->addWidget(new QLabel(QStringLiteral("Capture:"), this));
    tb->addWidget(captureCombo_);
    tb->addWidget(latencyCheck_);
    tb->addStretch(1);
    tb->addWidget(exportBtn_);
    root->addLayout(tb);

    canvas_ = new ClockLcmCanvas(this);
    root->addWidget(canvas_, 1);

    summary_ = new QLabel(QStringLiteral("Ready"), this);
    summary_->setWordWrap(true);
    root->addWidget(summary_);

    auto syncPair = [this] {
        if (quiet_) return;
        canvas_->setDomainPair(launchCombo_->currentText(), captureCombo_->currentText());
        updateSummary();
    };
    connect(launchCombo_, &QComboBox::currentTextChanged, this, syncPair);
    connect(captureCombo_, &QComboBox::currentTextChanged, this, syncPair);
    connect(latencyCheck_, &QCheckBox::toggled, this, [this](bool on) {
        canvas_->setShowLatency(on);
        updateSummary();
    });
    connect(exportBtn_, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getSaveFileName(this, QStringLiteral("Export LCM Axis SVG"), {}, QStringLiteral("SVG (*.svg)"));
        if (p.isEmpty()) return;
        QString err;
        summary_->setText(canvas_->saveSvgFile(p, &err) ? QStringLiteral("Saved %1").arg(p) : err);
    });
}

void ClockLcmView::setModel(const ClockGraphModel* model) {
    model_ = model;
    populateCombos();
    canvas_->setModel(model);
    updateSummary();
}

void ClockLcmView::populateCombos() {
    quiet_ = true;
    launchCombo_->clear();
    captureCombo_->clear();
    if (model_) {
        for (const ClockDomainInfo& d : model_->domains()) {
            launchCombo_->addItem(d.name);
            captureCombo_->addItem(d.name);
        }
        if (captureCombo_->count() > 1) captureCombo_->setCurrentIndex(1);
    }
    quiet_ = false;
}

void ClockLcmView::selectPair(const QString& domainA, const QString& domainB) {
    quiet_ = true;
    const int iA = launchCombo_->findText(domainA);
    const int iB = captureCombo_->findText(domainB);
    if (iA >= 0) launchCombo_->setCurrentIndex(iA);
    if (iB >= 0) captureCombo_->setCurrentIndex(iB);
    quiet_ = false;
    canvas_->setDomainPair(domainA, domainB);
    updateSummary();
}

void ClockLcmView::setShowLatency(bool show) {
    latencyCheck_->setChecked(show);
    canvas_->setShowLatency(show);
    updateSummary();
}

void ClockLcmView::updateSummary() {
    const auto r = canvas_->ratio();
    const auto al = canvas_->alignment();
    summary_->setText(QStringLiteral("%1 | %2").arg(r.reason, al.summary));
}

QJsonObject ClockLcmView::stateJson() const {
    return QJsonObject{
        {QStringLiteral("launch"), launchCombo_->currentText()},
        {QStringLiteral("capture"), captureCombo_->currentText()},
        {QStringLiteral("span_ns"), canvas_->spanNs()},
        {QStringLiteral("asynchronous"), canvas_->ratio().isAsynchronous},
        {QStringLiteral("setup_window_ns"), canvas_->alignment().setupWindow_ns},
        {QStringLiteral("show_latency"), canvas_->showLatency()},
    };
}

}  // namespace app
