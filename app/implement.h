#pragma once
// The Implement stage: Verilog to GDS. A panel lists the design's runs and starts new ones; a run opens as a tab with its
// pipeline, every stage's metrics, its log and whether it is clean. Everything here reads and starts through flow_* commands.
#include "app/session.h"

#include <QJsonObject>
#include <QMainWindow>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTimer;
class QTreeWidget;

namespace app {

// The stages as a line of nodes: each one's state by colour and shape, its time beneath
class StagePipeline : public QWidget {
    Q_OBJECT
public:
    explicit StagePipeline(QWidget* parent = nullptr);
    void setStages(const QJsonArray& stages);  // from flow_status
    QString stateOf(const QString& stage) const;
    QString selected() const { return selected_; }
    void select(const QString& stage);
    QPoint nodeAt(const QString& stage) const;  // where its node is drawn
    QSize sizeHint() const override;

signals:
    void stageClicked(const QString& stage);   // chosen: what Run to Here and Run This Stage go by
    void stageOpened(const QString& stage);    // a finished one double-clicked

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;

private:
    int at(const QPointF& pos) const;
    QString selected_;
    struct Node { QString name, state; double elapsed = -1; };
    std::vector<Node> nodes_;
};

class FlowRunView : public QMainWindow {
    Q_OBJECT
public:
    FlowRunView(Session& session, const QString& run, QWidget* parent = nullptr);
    QString run() const { return run_; }
    QString design() const { return run_.section('/', 0, 0); }
    void refresh();  // status, log and, when anything finished, the report
    StagePipeline* pipeline() const { return pipeline_; }
    QTableWidget* metrics() const { return metrics_; }
    QString verdict() const;
    QString logText() const;
    QString reasons() const;
    QString stageText() const;  // what the chosen stage's line says

signals:
    void openLayoutRequested(const QString& run);
    void showMarkersRequested(const QString& run, const QString& check);  // drc or lvs
    void equivalenceRequested(const QString& run);
    void patternsRequested(const QString& run, const QString& faults);  // stuck or transition
    void ecoRequested(const QString& run);
    void floorplanRequested(const QString& run);
    void shipRequested(const QString& run);
    void signoffRequested(const QString& run, bool timing);
    void stageRequested(const QString& run, const QString& stage);

private:
    void fillReport(const QJsonObject& report);
    Session& session_;
    QString run_, lastFingerprint_;
    StagePipeline* pipeline_;
    QTableWidget* metrics_;
    QPlainTextEdit* log_;
    QLabel* title_;
    QLabel* verdict_;
    QLabel* reasons_;
    void showStage(const QString& stage);
    void act(const char* command, const QJsonObject& args);
    QJsonObject status_;
    QPushButton* stop_;
    QPushButton* layout_;
    QPushButton* markers_;
    QPushButton* lvs_;
    QPushButton* timing_;
    QPushButton* power_;
    QPushButton* inspect_;
    QAction* equivalence_;
    QAction* eco_;
    QAction* floorplan_;
    QAction* patterns_;
    QAction* macro_;
    QPushButton* ship_;
    QLabel* stage_;
    QPushButton* runTo_;
    QPushButton* runStage_;
    QPushButton* runOn_;
    QPushButton* stageLayout_;
    QPushButton* again_;
    QLabel* core_;
    QTimer* poll_;
};

class ImplementPanel : public QWidget {
    Q_OBJECT
public:
    struct Actions {
        std::function<void(const QString& run)> open;
        std::function<QString()> current = {};  // the run whose tab is in front, "" none
    };
    ImplementPanel(Session& session, Actions actions, QWidget* parent = nullptr);
    void refresh();
    QTreeWidget* runs() const { return tree_; }
    QString toolsText() const;
    void newRun();

private:
    Session& session_;
    Actions actions_;
    QTreeWidget* tree_;
    QLabel* empty_;
    QLabel* tools_;
    QTimer* poll_;
};

}  // namespace app
