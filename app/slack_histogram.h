#pragma once
// Linked endpoint slack histogram (P1 gap T2): extracted and upgraded from RunDock.
// Guarantees 0.0 is always a bin boundary (never mixing failing and passing endpoints),
// paints failing bins red, passing bins green, and the selected bin yellow with a dark
// outline, supports click + Left/Right arrow navigation, emits contained endpoints + boxes
// immediately on selection, and computes a local-vs-global slack-skew guidance summary.
#include "app/theme.h"

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QWidget>

namespace app {

struct SlackEndpoint {
    QString name;
    double slackNs = 0.0;
    QString clock;
    QString group;
    QRectF boxUm;  // empty/invalid when layout bounds are unavailable
};

struct SlackBin {
    double fromNs = 0.0;
    double toNs = 0.0;
    bool failing = false;  // toNs <= 0.0 (never mixed with passing endpoints)
    QList<int> endpointIndices;

    int count() const { return (int)endpointIndices.size(); }
    QJsonObject toJson() const;
};

struct SlackSummary {
    int globalCount = 0;
    int globalFailing = 0;
    double globalFailPct = 0.0;
    double globalWorstNs = 0.0;
    double globalBestNs = 0.0;
    double globalSpreadNs = 0.0;
    QString globalTopClock;
    QString globalTopGroup;

    bool hasLocal = false;
    int localBin = -1;
    double localFromNs = 0.0;
    double localToNs = 0.0;
    int localCount = 0;
    int localFailing = 0;
    double localFailPct = 0.0;
    double localSpreadNs = 0.0;
    QString localTopClock;
    QString localTopGroup;

    QString scope = "none";  // "none", "clean", "local", or "global"
    QString text;
};

// Computes round bin edges (1/2/5 * 10^k) ensuring 0.0 is always a bin boundary (never straddling negative and non-negative).
// Returns empty list when endpoints is empty; fails closed (sets *ok=false, *error) on invalid targetBins or non-finite slack.
QList<SlackBin> buildSlackBins(const QList<SlackEndpoint>& endpoints,
                               int targetBins = 20,
                               QString* error = nullptr,
                               bool* ok = nullptr);

SlackSummary summarizeSlackSkew(const QList<SlackEndpoint>& endpoints,
                                const QList<SlackBin>& bins,
                                int selectedBin);

class SlackHistogram : public QWidget {
    Q_OBJECT
public:
    explicit SlackHistogram(QWidget* parent = nullptr);

    // Rich endpoint API (computes round 0.0-aligned bins, enables immediate endpoint/box emission and local-vs-global guidance).
    bool setEndpoints(const QList<SlackEndpoint>& endpoints, int targetBins = 20, QString* error = nullptr);
    const QList<SlackEndpoint>& endpoints() const { return endpoints_; }
    const QList<SlackBin>& slackBins() const { return slackBins_; }

    // Legacy RunDock-compatible JSON bin API (accepts [{from_ns, to_ns, count, ...}]).
    void setBins(const QJsonArray& bins);
    const QJsonArray& binsJson() const { return bins_; }
    int binCount() const { return (int)slackBins_.size(); }

    void choose(int bin);
    void clearSelection();
    int chosen() const { return chosen_; }

    QStringList selectedEndpointNames() const;
    QList<QRectF> selectedEndpointBoxes() const;

    SlackSummary summary() const { return summary_; }
    QString guidanceText() const { return summary_.text; }
    QString lastError() const { return lastError_; }

    QRect barRect(int bin) const;
    QRect slotRect(int bin) const;

    static QColor failingColor(const Theme& theme = Theme::current());
    static QColor passingColor(const Theme& theme = Theme::current());
    static QColor selectedColor(const Theme& theme = Theme::current());
    static QColor selectedOutlineColor(const Theme& theme = Theme::current());

    QSize sizeHint() const override { return {360, 172}; }
    QSize minimumSizeHint() const override { return {200, 128}; }

signals:
    void binChosen(int bin);
    void binEndpointsSelected(int bin, const QStringList& endpointNames, const QList<QRectF>& boxes);
    void guidanceChanged(const QString& summary);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void refreshSummary();
    int plotBottom() const;
    int plotHeight() const;
    int binAtX(double x) const;

    QList<SlackEndpoint> endpoints_;
    QList<SlackBin> slackBins_;
    QJsonArray bins_;
    SlackSummary summary_;
    QString lastError_;
    int chosen_ = -1;
};

}  // namespace app
