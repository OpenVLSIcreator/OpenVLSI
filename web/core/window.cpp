// The window's own commands, for a page: the lessons (app/lessons), and what a lesson does in the desktop's window. Each of those tells the page, which opens the
// view or draws the curve; the plots there are kept here too, as a lesson looks at them.
#include "web/core/window.h"

#include "app/lessons.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <emscripten/em_asm.h>

#include <memory>
#include <stdexcept>
#include <tuple>

namespace {
std::unique_ptr<app::Lessons> lessons;
QJsonArray plots;  // [{run, traces: [{expression}]}]
QJsonArray tabs;   // their titles
QJsonObject benches;  // what can be tried, by name, where it is open: the transistor (device), a link's eye (eye)

void tell(const char* what, const QJsonObject& args) {
    const QByteArray json = QJsonDocument(args).toJson(QJsonDocument::Compact);
    MAIN_THREAD_EM_ASM({ if (typeof importScripts === 'function') postMessage({event: 'window', what: UTF8ToString($0), args: JSON.parse(UTF8ToString($1))}); }, what, json.constData());
}
}  // namespace

void windowIs(const QJsonObject& now) { plots = now["plots"].toArray(), tabs = now["tabs"].toArray(), benches = now["benches"].toObject(); }

void closeWindow() { lessons.reset(), plots = tabs = {}, benches = {}; }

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
    const QJsonObject number = param("number", "as device_physics and soc_budget have it");
    session.addCommand({"ui_physics_visualizer", "Opens the transistor to try, or sets it: its bias and size, the tab shown (0 the transistor, 1 its bands, 2 its curves, 3 how it is made, 4 a whole chip), the step of its making, and the chip's numbers.",
                        object({}, {{"arch", number}, {"vgs", number}, {"vds", number}, {"vbs", number}, {"lgNm", number}, {"toxNm", number}, {"naLog10", number}, {"tempK", number}, {"tab", number}, {"processStep", number},
                                    {"nodeIndex", number}, {"cpuCores", number}, {"npuDim", number}, {"gpuCores", number}, {"clockGhz", number}, {"memBwGbs", number}}),
                        [](cmd::Context&, const QJsonObject& a) { return tell("device", a), QJsonValue(true); }, true});
    session.addCommand({"physics_visualizer_state", "The transistor to try, as it is set, and what comes of it; open says whether it is.", object({}),
                        [](cmd::Context&, const QJsonObject&) { return QJsonValue(benches.contains("device") ? benches["device"].toObject() : QJsonObject{{"open", false}}); }, true});
    const QJsonObject link = param("number", "as channel_eye has it");
    session.addCommand({"ui_si_eye_analyzer", "Opens a link to try, or sets it, and the tab shown: 0 its eye, 1 before and after the wiring, 2 along the line, 3 what comes back.",
                        object({}, {{"bitRateGbps", link}, {"lossDb", link}, {"pexCapFf", link}, {"pexResOhm", link}, {"crosstalkPct", link}, {"zLoadOhm", link}, {"enablePostRc", param("boolean", "as channel_eye has it")}, {"tab", link}}),
                        [](cmd::Context&, const QJsonObject& a) { return tell("eye", a), QJsonValue(true); }, true});
    const QJsonObject wire = param("number", "see the description");
    session.addCommand({"ui_layout_3d", "Opens wires and the field about them, or sets them, and the tab shown: 0 from above, 1 the field where they are cut, 2 chips put together. preset or library and cell as wire_field has them; cutPos 0 to 1, excitedBar "
                                        "the conductor at 1 V, epsR the permittivity; pkgMode the kind of package, explode how far apart it is taken, 0 to 1.",
                        object({}, {{"preset", wire}, {"library", param("string", "of a layout")}, {"cell", param("string", "of a layout")}, {"view", param("string", "layout where not given")}, {"cutPos", wire}, {"excitedBar", wire}, {"epsR", wire}, {"pkgMode", wire}, {"explode", wire}, {"tab", wire}}),
                        [](cmd::Context&, const QJsonObject& a) { return tell("field", a), QJsonValue(true); }, true});
    session.addCommand({"layout_3d_state", "The wires and their field, as they are set, with the capacitance of the conductor at 1 V; open says whether they are there.", object({}),
                        [](cmd::Context&, const QJsonObject&) { return QJsonValue(benches.contains("field") ? benches["field"].toObject() : QJsonObject{{"open", false}}); }, true});
    session.addCommand({"ui_fpga_workbench", "Opens a board to try a design on, or sets it: demoProgram 0 a counter, 1 a write over a bus, 2 a triangle on a screen, each run gate by gate; its switches and buttons as numbers; reset; stepCycles clock edges to go on by; "
                                             "and the tab shown: 0 the board, 1 a processor's pipeline, 2 what its registers held.",
                        object({}, {{"demoProgram", wire}, {"switches", wire}, {"buttons", wire}, {"stepCycles", wire}, {"reset", param("boolean", "start again first")}, {"tab", wire}}),
                        [](cmd::Context&, const QJsonObject& a) { return tell("board", a), QJsonValue(true); }, true});
    session.addCommand({"fpga_workbench_state", "The board, as it is set: its clock edges so far, switches, lights (leds) and number (sevenSegHex), and how many gates it runs; open says whether it is there.", object({}),
                        [](cmd::Context&, const QJsonObject&) { return QJsonValue(benches.contains("board") ? benches["board"].toObject() : QJsonObject{{"open", false}}); }, true});
    session.addCommand({"ui_manual_soc_workbench", "Opens a chip put together by hand, or sets it: policy manual_only or hybrid (a tool may do some steps); moveBlock {name, x, y, rotDeg}; scaffold or commit to write it as library, with a cell for each block and soc_top; "
                                                   "and the tab shown: 0 the die, 1 which steps are by hand, 2 what was written.",
                        object({}, {{"policy", param("string", "manual_only or hybrid")}, {"library", param("string", "where it is written")}, {"moveBlock", param("object", "see the description")}, {"scaffold", param("boolean", "write it")}, {"commit", param("boolean", "write it")}, {"tab", wire}}),
                        [](cmd::Context&, const QJsonObject& a) { return tell("soc", a), QJsonValue(true); }, true});
    session.addCommand({"manual_soc_state", "The chip put together by hand, as it is: how many blocks, links joined, what lies wrong, how long its links are; open says whether it is there.", object({}),
                        [](cmd::Context&, const QJsonObject&) { return QJsonValue(benches.contains("soc") ? benches["soc"].toObject() : QJsonObject{{"open", false}}); }, true});
    session.addCommand({"si_eye_state", "The link to try, as it is set, and how open its eye is; open says whether it is there.", object({}),
                        [](cmd::Context&, const QJsonObject&) { return QJsonValue(benches.contains("eye") ? benches["eye"].toObject() : QJsonObject{{"open", false}}); }, true});
    session.addCommand({"ui_state", "The window's tabs, by their titles.", object({}), [](cmd::Context&, const QJsonObject&) { return QJsonValue(QJsonObject{{"tabs", tabs}}); }, true});
    const QJsonObject flowRun = param("string", "a run, as its command names it");
    for (const auto& [name, what, about] : {std::tuple{"test_view", "test", "Shows a test's signals once it has ended."}, {"flow_view", "flow", "Shows a build once it has ended."}, {"timing_view", "timing", "Shows a build's timing at every corner."}})
        session.addCommand({name, about, object({{"run", flowRun}}), [what = what](cmd::Context&, const QJsonObject& a) { return tell(what, a), QJsonValue(true); }, true});
    session.addCommand({"rtl_open", "Opens a Verilog file.", object({{"file", param("string", "its path")}}, {{"design", param("string", "the design it is of")}}), [](cmd::Context&, const QJsonObject& a) { return tell("rtl", a), QJsonValue(true); }, true});
    session.addCommand({"flow_open_layout", "Opens a build's layout.", object({{"run", flowRun}}),
                        [&session](cmd::Context&, const QJsonObject& a) {
                            const cmd::Result r = session.call("flow_import_layout", a);
                            if (!r.ok) throw std::runtime_error(r.error.toStdString());
                            tell("open", r.value.toObject());
                            return r.value;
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
