// The window's own commands, for a page: the lessons (app/lessons), and what a lesson does in the desktop's window. Each of those tells the page, which opens the
// view or draws the curve; the plots there are kept here too, as a lesson looks at them.
#include "web/core/window.h"

#include "app/lessons.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <emscripten/em_asm.h>

#include <memory>
#include <stdexcept>

namespace {
std::unique_ptr<app::Lessons> lessons;
QJsonArray plots;  // [{run, traces: [{expression}]}]

void tell(const char* what, const QJsonObject& args) {
    const QByteArray json = QJsonDocument(args).toJson(QJsonDocument::Compact);
    MAIN_THREAD_EM_ASM({ if (typeof importScripts === 'function') postMessage({event: 'window', what: UTF8ToString($0), args: JSON.parse(UTF8ToString($1))}); }, what, json.constData());
}
}  // namespace

void plotsAre(const QJsonArray& now) { plots = now; }

void closeWindow() { lessons.reset(), plots = {}; }

void openWindow(app::Session& session) {
    using cmd::object;
    using cmd::param;
    const QJsonObject library = param("string", "library name"), cell = param("string", "cell name"), view = param("string", "view name"), run = param("string", "the run directory"), expression = param("string", "a calculator expression");
    const QJsonObject where = object({{"library", library}, {"cell", cell}, {"view", view}});
    session.addCommand({"editor_open", "Opens a view in the window.", where, [](cmd::Context&, const QJsonObject& a) { return tell("open", a), QJsonValue(true); }, true});
    session.addCommand({"editor_fit", "Fits a view in its editor.", where, [](cmd::Context&, const QJsonObject& a) { return tell("fit", a), QJsonValue(true); }, true});
    session.addCommand({"ade_view_run", "Runs a simulation view's setup and shows it with its results.", where,
                        [&session](cmd::Context&, const QJsonObject& a) {
                            const cmd::Result r = session.call("ade_run", a);
                            if (!r.ok) throw std::runtime_error(r.error.toStdString());
                            tell("ran", a);
                            return r.value;
                        }, true});
    session.addCommand({"waveform_add", "Plots an expression's curve of a run in the window.", object({{"run", run}, {"expression", expression}}),
                        [](cmd::Context&, const QJsonObject& a) {
                            tell("plot", a);
                            for (qsizetype k = 0; k < plots.size(); ++k) {
                                QJsonObject p = plots[k].toObject();
                                if (p["run"] != a["run"]) continue;
                                QJsonArray traces = p["traces"].toArray();
                                traces.append(QJsonObject{{"expression", a["expression"]}});
                                p["traces"] = traces, plots[k] = p;
                                return QJsonValue(true);
                            }
                            plots.append(QJsonObject{{"run", a["run"]}, {"traces", QJsonArray{QJsonObject{{"expression", a["expression"]}}}}});
                            return QJsonValue(true);
                        }, true});
    session.addCommand({"waveform_list", "The plots in the window, of a run or all: each with its curves.", object({}, {{"run", run}}),
                        [](cmd::Context&, const QJsonObject& a) {
                            QJsonArray out;
                            for (const auto& p : plots) if (!a.contains("run") || p.toObject()["run"] == a["run"]) out.append(p);
                            return QJsonValue(out);
                        }, true});
    session.addCommand({"ui_stage", "Shows a stage of the work: verify, what the last check found.", object({}, {{"stage", param("string", "the stage")}}), [](cmd::Context&, const QJsonObject& a) { return tell("stage", a), QJsonValue(true); }, true});

    lessons = std::make_unique<app::Lessons>(session);
    const auto add = [&session](const char* name, const char* about, const QJsonObject& params, QJsonValue (*run)(const QJsonObject&), bool reads) {
        session.addCommand({name, about, params, [run](cmd::Context&, const QJsonObject& a) { return run(a); }, reads});
    };
    add("lesson_list", "The lessons there are, in order: each one's name, title, what it is about, how long it takes, how far it has gone, and what is wrong with its file.", object({}), [](const QJsonObject&) { return QJsonValue(lessons->list()); }, true);
    add("lesson_start", "Begins a lesson, or goes on with it where it was left. It works in a library of its own. again: from the first step, what was made in it thrown away.",
        object({{"lesson", param("string", "a lesson, as lesson_list names it")}}, {{"again", param("boolean", "from the first step (default false)")}}),
        [](const QJsonObject& a) { return lessons->start(a["lesson"].toString(), a["again"].toBool()), QJsonValue(lessons->state()); }, false);
    add("lesson_state", "The lesson being done: its steps, the one it is at, what to do, why, what to look for, and what is not done yet.", object({}), [](const QJsonObject&) { return QJsonValue(lessons->state()); }, true);
    add("lesson_check", "Looks at the design now, ticks the steps that are done and moves on. Returns the lesson's state.", object({}), [](const QJsonObject&) { return lessons->look(), QJsonValue(lessons->state()); }, true);
    add("lesson_do", "Does the current step of the lesson: runs its commands, in the lesson's own library.", object({}), [](const QJsonObject&) { return lessons->openStepsView(), QJsonValue(lessons->doStep()); }, false);
    add("lesson_show", "Brings the view the current step is done in to the front.", object({}), [](const QJsonObject&) { return QJsonValue(lessons->openStepsView()); }, true);
    add("lesson_step", "Shows a step of the lesson, to read it again; -1 is the one being done.", object({{"step", param("integer", "from 0")}}), [](const QJsonObject& a) { return lessons->read(a["step"].toInt()), QJsonValue(lessons->state()); }, true);
    add("lesson_stop", "Leaves the lesson. What was made in it stays, and lesson_start goes on where it was.", object({}), [](const QJsonObject&) { return lessons->stop(), QJsonValue(true); }, true);
}
