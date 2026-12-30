#pragma once
// ADE Explorer (Cadence's) on a maestro view: the setup's tests, variables and corners in tables, the outputs with
// their specs and each run's results beside them. It works only through commands: an edit is ade_setup_set (one undo
// step; refused, it reverts), Run is ade_run in the background, the results are ade_history_get polled until done.
//
// A Monte Carlo history shows each output's statistics over its samples (n, mean, σ, min, max, yield) instead of a
// column per point. The tables' text forms: an analysis list "op; tran step=1n stop=100n"; models "models.lib:tt; other.lib" (file,
// then its section); variables, options "reltol=1e-4 gmin=1e-12". A blank last row adds; clearing a name removes.
#include "app/session.h"

#include <QJsonArray>
#include <QMainWindow>

#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTableWidget;
class QTabWidget;
class QTimer;

namespace app {

class AnalysisDialog;

class AdeExplorer : public QMainWindow {
    Q_OBJECT
public:
    AdeExplorer(Session& session, const QString& lib, const QString& cell, const QString& view, QWidget* parent = nullptr);

    QString library() const { return lib_; }
    QString cell() const { return cell_; }
    QString view() const { return view_; }
    QTableWidget* tests() const { return tests_; }        // On, Name, Design, Analyses, Models, Options
    QTableWidget* variables() const { return vars_; }     // Name, Value
    QTableWidget* corners() const { return corners_; }    // On, Name, Temperature, Variables, Models
    QTableWidget* outputs() const { return outputs_; }    // Test, Name, Expression, Min, Max, then one column per point
    QString status() const;
    bool running() const { return !running_.isEmpty(); }
    QStringList histories() const;
    // The curves a result was read from in the waveform viewer, by its expression, a marker where it was read (a double-click); false when there is
    // none, as of an operating point, and status says why. curves: which they are
    bool openResult(int row, int column, QStringList* curves = nullptr);
    // a result's derivation: the output's equation and value, every parameter its point ran with, the calculator's
    // steps, the spec's verdict (the Derivation pane shows the selected result's)
    QString derivation(int row, int column) const;

    QTableWidget* montecarlo() const { return mc_; }      // Samples, Seed, Temperature, Variables, Models (one row)
    // Assembler's views of the shown history: its summary (Test, Output, Spec, n, Min, Max, Pass, Worst point, Margin;
    // the worst point's derivation as its tooltip), and its comparison with another (Point, Output, This, Other, Change,
    // Relative, Spec)
    QTableWidget* summary() const { return summary_; }
    QString yield() const;  // a Monte Carlo history's overall yield and its derivation
    QTableWidget* comparison() const { return compare_; }
    // Shows the shown history beside another; with test and against, one of its tests beside another's of `history`. false: there is no such
    bool compareWith(const QString& history, const QString& test = "", const QString& against = "");
    void select(const QString& history);  // the history the results show (the History box)

public slots:
    // corners and sweeps, or montecarlo. false: not started, and status says why. A row not saved yet is left out and named; one that no longer shows what is saved stops it
    bool run(const QString& mode = "corners");
    bool highSigma(const QString& output = "");  // how often this output (the selected one) misses its spec, however rarely: ade_high_sigma, its answer in the Derivation pane
    bool runPlan();                             // corners, then Monte Carlo when the setup has it
    void stop();
    void load();  // the setup, from the database
    // The analysis forms of a test ("" : the selected row's, or a new test), opened on one analysis
    AnalysisDialog* editAnalyses(QString test = "", const QString& type = "");
    void follow(const QString& history, const QString& without = "");  // a run under way: its results as they come
    void rowAction(const QString& what);  // on the current row of the table last used: copy, delete, enable (on or off), up, down, revert
    QString revert(const QString& table, int row);  // a row back to what is saved, or gone if it never was; why not

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    // The setup the tables show: each row that is whole. A row that is not (or is refused) stays as typed, and why says what it lacks; its last saved
    // form, if it has one, stands in for it
    struct Reason { QTableWidget* table; int row; QString why; bool standsIn = false; };  // standsIn: a run would take that saved form
    QJsonObject collect(std::vector<Reason>& why);
    void mark(const std::vector<Reason>& why);  // the unfinished rows, on the tables and above them
    bool commit(bool always = false);  // false: the setup was not saved
    void chooseFor(QTableWidget* table);  // a list to pick from where a cell names something of the design
    QStringList choices(const QTableWidget* table, int row, int column) const;
    void say(const QString& notice);
    QString called(const Reason& r);  // "Tests row 2 (amp)"
    bool ready(bool monteCarlo, QString& without);
    void step(const char* command);  // edit_undo, edit_redo
    void fillComparison();
    // Why the shown history's run failed (or what in it means nothing), with a button for each setting to try (run_hints)
    void showHints(const QJsonArray& points);
    QWidget* hints_;
    void poll();
    void showHistory(const QString& name);
    void followHighSigma();
    QJsonObject args() const;

    Session& session_;
    QString lib_, cell_, view_;
    QTableWidget *tests_, *vars_, *corners_, *outputs_, *mc_, *summary_, *compare_;
    QLabel* yield_;
    QComboBox* against_;
    QLabel* changeIs_;
    QTabWidget *results_, *about_;
    QTableWidget* active_;  // the table last used
    QString without_;       // what the run under way was started without
    void showSummary(const QString& history);
    QLineEdit* temperature_;
    QComboBox* accuracy_;
    QCheckBox* nominal_;
    QComboBox* history_;
    QLabel* status_;
    QPlainTextEdit* derivation_;
    QTimer* poll_;
    QString running_;
    QString rare_;  // the high-sigma run being followed
    QTimer* rarePoll_;
    QStringList queue_;  // a run plan's runs still to start
    QJsonArray shownPoints_;  // the history the outputs table shows
    QJsonObject shownSetup_;  // and the setup it ran with
    QJsonObject shownStats_;  // a Monte Carlo history's statistics (its columns), else empty
    QString shownMode_;
    bool loading_ = false;
    bool proposed_ = false;  // the tables show a starting setup that is not written yet
    QString adopting_;       // the test whose analysis forms are open
    QJsonObject baseline_;   // the setup the tables showed when last loaded or saved
    QLabel* notice_;
};

}  // namespace app
