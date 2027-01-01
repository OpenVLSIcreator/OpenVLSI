#pragma once
// Tiny Tapeout's own check before a design is handed in (tt-support-tools, precheck.py), as a pipeline: this computer, the project, the shuttle's checks;
// each step with its state, its time and what it said. The program is theirs, run as they run it; its verdicts are read from the file it writes.
#include "app/session.h"
#include "flow/tinytapeout.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace app {

class TtCheck : public QWidget {
    Q_OBJECT
public:
    // of: library, cell and view, or run: what is checked when no project folder is given
    TtCheck(Session& session, const QJsonObject& of, QWidget* parent = nullptr);
    ~TtCheck() override;
    void setShuttle(const QString& shuttle);
    void look();                               // what is there and what is missing, without running anything
    bool start(const QJsonObject& places);     // project_dir, tt_tools_dir, python, pdk_root, programs; what is not given stays as it is. False: it cannot run, and the steps say why
    void stop();
    bool running() const { return process_ != nullptr; }
    QJsonObject shown() const;                 // state, verdict, steps with their items, log

private:
    enum State { Waiting, Running, Passed, Failed, Skipped };
    struct Place { QString key; QLineEdit* line; };
    QString place(const QString& key) const;
    QString written(QString* error);           // the chip as Ship It writes it, laid out as the check wants it; its folder
    flow::TtPrecheck plan(const QString& project);
    void fill(QTreeWidgetItem* step, const QList<flow::TtCheckItem>& items);
    void mark(QTreeWidgetItem* item, State state, double seconds = -1);
    void paint();                              // every mark in the theme's colours
    void verdict(const QString& text, State state);
    void finished(bool stopped);
    void read();                               // what the program has said since
    void show(QTreeWidgetItem* item);

    Session& session_;
    QJsonObject of_;
    QString shuttle_, log_, whose_;
    QList<Place> places_;
    QWidget* where_;
    QToolButton* whereButton_;
    QPushButton* run_;
    QLabel *verdict_, *now_, *title_;
    QPlainTextEdit* said_;
    QTreeWidget* steps_;
    QTreeWidgetItem *computer_, *project_, *checks_;
    QProcess* process_ = nullptr;
    QTimer* tick_;
    QElapsedTimer since_;
    QDateTime began_;
    QString results_;
    State state_ = Waiting;
    int turn_ = 0;
    bool stopping_ = false;
};

}  // namespace app
