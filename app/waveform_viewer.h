#pragma once
// The waveform viewer and its calculator: the traces of a simulation run (and of further runs laid over it) as calculator
// expressions (VT(out), dB20(VF(out)), riseTime(VT(out)) on the calculator line), plotted over time or frequency in strips,
// with two cursors, markers, the run's signals as a tree, a table and files out. It cross-probes with the run's schematic: a
// trace selected here selects its net there, and the schematic's Plot Net adds traces here.
#include "app/plot.h"
#include "app/session.h"
#include "app/wave_markers.h"
#include "app/wave_search.h"
#include "app/wave_strips.h"
#include "sim/run.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QMainWindow>

#include <optional>

class QDockWidget;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QTableWidget;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace app {

class WaveformViewer : public QMainWindow {
    Q_OBJECT
public:
    // run: a run directory (out.raw, input.cir); throws when it has no results
    WaveformViewer(Session& session, const QString& run, QWidget* parent = nullptr);

    QString run() const { return runs_[0].dir; }
    QString label() const;
    QString design() const { return design_; }  // lib/cell/view from the deck's title, or ""
    QStringList expressions() const;
    bool add(const QString& expression, QString* error = nullptr, int run = 0, int strip = 0);  // to the plot
    bool removeTrace(int index);
    void clear();
    void selectTrace(int index);  // as a click in the list: cross-probes its net
    bool selectNetTrace(const QString& net);  // selects a trace matching net without re-emitting cross_probe
    QString calculate(const QString& expression);  // the result's text (a number) or "" (plotted), or the error
    QString derivation() const;                    // the steps behind the last one
    QString status() const;
    QString defaultAccess() const;                 // VT, VF, VDC: what a probed net plots as
    void setSmith(bool on);
    Plot* plot() const { return plot_; }
    QTableWidget* readout() const { return readout_; }
    WaveSearchBar* searchBar() const { return searchBar_; }
    FamilyPanel* familyPanel() const { return familyPanel_; }
    MarkerStore& markerStore() { return markerStore_; }
    const MarkerStore& markerStore() const { return markerStore_; }
    QJsonArray markerIntercepts() const;
    QJsonObject runSearch(const QString& mode, const QString& query = {}, double tolerance = 0.0, int traceIndex = -1);
    int stepSearchHit(int direction);
    int markAllSearchHits();
    void clearSearch();
    void setSnapEnabled(bool on, int traceIndex = -1);
    bool snapEnabled() const { return snapEnabled_; }
    double stepCursor(int direction, double delta);
    int stripByFamily(FamilyGroupBy by);
    int selectFamily(const FamilyFilter& filter, bool selected = true, bool exclusive = false);
    int combineSelectedStrips(int targetStrip = -1);
    void assignYAxis(int index, YAxis axis);
    QJsonArray swapSweepAxis(const SweepSliceOptions& opts);
    void openMarkerDialog(MarkerKind initialKind = MarkerKind::Point);

    // Each throws with a sentence saying what is wrong
    void addRun(const QString& dir, bool overlay);  // overlay: the traces there are, from it too
    void moveTrace(int index, int strip);
    void splitStrips(bool split);  // each trace in a strip of its own, or all in one
    void setLog(bool x, bool y);
    void setXY(int index);         // the trace at index as the x axis of the others; -1: back to their own
    QJsonObject setupSave(const QString& name);
    void setupLoad(const QString& name);
    QStringList setups() const;
    void exportTo(const QString& file);  // .csv, .png or .svg
    QJsonObject table(int rows) const;   // {columns, rows}
    QStringList filter(const QString& text);  // the signals shown, as expressions
    void showPanel(const QString& name);
    void showCalculator(bool on);
    bool picking() const;                  // the calculator is open: a click on a trace or a net puts it in
    void insert(const QString& text);      // into the calculator's line, at its cursor
    QJsonObject calculatorState() const;
    QJsonObject state() const;             // strips, markers, log axes, runs


protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Run {
        QString dir, label;
        std::vector<sim::Plot> results;
    };
    struct Trace {
        QString expression;
        int run = 0, slot = 0;
        PlotTrace data;  // as evaluated (x is the run's own, whatever is plotted against)
        QString scale = {};
    };
    void redraw(bool fitView);
    void updateReadout();
    void fillMarkers();
    void fillTable();
    void fillTree();
    void compactStrips();
    void buildMenus();
    void buildCalculator();
    Trace evaluate(const QString& expression, int run) const;  // throws
    QColor colorOf(size_t trace) const;
    int traceForMarker() const;  // the trace under the pointer, else the list's, else the only one
    void markerHere(const QString& kind);
    void syncFamilyPanel();
    void applyFamilyLayout();
    void report(const std::function<void()>& work);  // what it throws goes to the status line

    Session& session_;
    std::vector<Run> runs_;
    QString design_, scale_;
    std::vector<Trace> traces_;
    std::optional<Trace> xyTrace_;
    int xyAt_ = 0;  // where it was among the traces
    Plot* plot_;
    QListWidget* list_;
    WaveSearchBar* searchBar_ = nullptr;
    FamilyPanel* familyPanel_ = nullptr;
    MarkerStore markerStore_;
    std::vector<WaveHit> searchHits_;
    int activeSearchHit_ = -1;
    bool snapEnabled_ = false;
    int snapTrace_ = -1;
    bool syncingFamily_ = false;
    bool crossProbing_ = false;
    QTableWidget* readout_;
    QTableWidget* markerTable_;
    QTableWidget* valueTable_;
    QTabWidget* panels_;
    QLineEdit* filter_;
    QTreeWidget* tree_;
    QLineEdit* calc_;
    QLabel* status_;
    QPlainTextEdit* derivation_;
    QDockWidget* calcDock_ = nullptr;
    QTreeWidget* functions_ = nullptr;
    QLabel* sentence_ = nullptr;
    QListWidget* history_ = nullptr;
    QAction* smith_ = nullptr;
    QAction* logX_ = nullptr;
    QAction* logY_ = nullptr;
    QAction* against_ = nullptr;
    QAction* calculator_ = nullptr;
    std::optional<QPointF> dragStart_;  // a signal pressed in the tree or the list
    QString dragExpression_;
    int dragRun_ = 0, dragIndex_ = -1;
};

// The viewer's commands (waveform_*), and calc_output, which makes a calculator expression an ADE output
class Ciw;
void addWaveformCommands(Session& session, Ciw& ciw);

}  // namespace app
