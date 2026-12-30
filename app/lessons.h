#pragma once
// Lessons (docs/lessons.md): short steps a person does in the app itself. A lesson is a file, <name>.json, looked for as process kits are: lessons/ beside the
// workspace, the person's own (OPENVLSI_LESSONS, else ~/OpenVLSI/lessons), and those built in; the first that has a name wins. words.json and needs.json beside
// them hold what lessons share: words explained, and what must be installed, with how to get it.
//
// A step is done when its checks hold, and they look at the design, not at what was clicked: whoever got there another way got there. "Do it for me" is a step's
// own commands. A lesson works in a library (and a digital design) of its own, marked as the lesson's; nothing else is ever written or taken away.
#include "app/session.h"

#include <QJsonArray>
#include <QStringList>

class QTimer;

namespace app {

struct Lesson {
    QString id, where, file;  // where: "workspace", "yours" or "built in"
    QJsonObject json;
    QStringList problems;     // each with its place in the file; a lesson with one is not started
};

class Lessons : public QObject {
    Q_OBJECT
public:
    explicit Lessons(Session& session, QObject* parent = nullptr);

    std::vector<Lesson> all() const;           // in their order, the files as they now are
    Lesson read(const QString& file) const;    // one file, wherever it is, with everything wrong with it
    QJsonObject words(QStringList* problems = nullptr) const;  // word to what it means
    QJsonArray list() const;                   // [{lesson, title, about, minutes, where, steps, step, done, problems}]

    // Throws what is in the way. again: from the first step, what the lesson made before thrown away
    void start(const QString& id, bool again);
    void stop();                               // what was made and how far it went stay
    bool look();                               // ticks what is done and moves on; whether it did
    QJsonArray doStep();                       // the step's own commands; throws when one is refused. What they returned
    void read(int step);                       // the step shown, to read one again; -1 the one being done
    bool running() const { return !now_.id.isEmpty(); }
    QJsonObject state() const;
    QJsonArray places() const;                 // where the step is done, ui_locate's words, in order
    bool openStepsView();                      // the view the step is done in, brought to the front; false: it has none yet
    QJsonObject exportProgress() const;        // portable progress snapshot for this workspace
    QJsonObject importProgress(const QJsonObject& snapshot);  // restores portable progress snapshot

signals:
    void changed();                            // the state is another
    void discarding(const QString& name);      // a library or design about to be thrown away: close what shows it

private:
    QJsonObject step(int k) const { return now_.json.value("steps").toArray().at(k).toObject(); }
    int steps() const { return now_.json.value("steps").toArray().size(); }
    QJsonValue filled(const QJsonValue& v, QString* why = nullptr) const;   // its {library}, {design} and names put in; why: a name that is nowhere yet
    QJsonValue found(const QJsonObject& reading, QString* why) const;       // what a read finds at its place; undefined when there is none
    QString unmet(const QJsonArray& checks) const;                          // what the first check that does not hold says; "" when all do
    bool circuitHolds(const QJsonObject& c) const;
    QJsonArray needs() const;                                               // those not met: [{title, how, button, command, arguments}]
    QJsonValue run(const QJsonObject& r);
    void clear(const QString& cell, const QString& view);
    void discard();
    void open();                                                            // the library made and what the lesson starts from
    int kept() const;                                                       // how far it had gone, in this workspace; -1 never begun
    void keep(int step);

    Session& session_;
    Lesson now_;
    int step_ = 0, shown_ = -1;
    bool open_ = false;       // its library is there: nothing it needs was missing
    bool busy_ = false;       // it is running commands of its own
    QString not_;             // what is still to do
    QTimer* watch_;
};

}  // namespace app
