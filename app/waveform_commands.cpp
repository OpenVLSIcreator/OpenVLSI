// The waveform viewer's commands, one for each of its controls, and calc_output.
#include "app/waveform_viewer.h"

#include "app/ciw.h"
#include "cmd/registry.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QTableWidget>

#include <algorithm>
#include <stdexcept>

namespace app {

namespace {
[[noreturn]] void refuse(const QString& why) { throw std::runtime_error(why.toStdString()); }
QJsonArray strings(const QStringList& list) {
    QJsonArray out;
    for (const QString& s : list) out.append(s);
    return out;
}
QJsonObject oneOf(const QStringList& values, const QString& what) {
    return {{"type", "string"}, {"enum", strings(values)}, {"description", what}};
}
}  // namespace

void addWaveformCommands(Session& session, Ciw& ciw) {
    Session* s = &session;
    Ciw* cw = &ciw;
    const auto add = [s](cmd::Command c) {
        c.readOnly = true;  // they change the window and files beside the run, not the database
        s->addCommand(std::move(c));
    };
    const QJsonObject kRun = cmd::param("string", "a run directory");
    using Required = std::initializer_list<std::pair<const char*, QJsonObject>>;
    // a command on a run's viewer: the viewer (opened and in front) and the arguments
    const auto viewer = [add, cw, kRun](const QString& name, const QString& what, Required required, Required optional,
                                        std::function<QJsonValue(WaveformViewer*, const QJsonObject&)> run) {
        QJsonObject schema = cmd::object({{"run", kRun}}, optional);
        QJsonObject props = schema.value("properties").toObject();
        QJsonArray need = schema.value("required").toArray();
        for (const auto& [n, p] : required) props[n] = p, need.append(n);
        schema["properties"] = props, schema["required"] = need;
        add({name, what, schema, [cw, run](cmd::Context& c, const QJsonObject& a) { return run(cw->openViewer(c, a.value("run").toString()), a); }});
    };
    const QJsonObject kTrace = cmd::param("integer", "a trace, by its position from 0"), kX = cmd::param("number", "a time, frequency or sweep value"),
                      kY = cmd::param("number", "a level, in the trace's unit"), kStrip = cmd::param("integer", "a strip, from 0 at the top"),
                      kName = cmd::param("string", "the marker's name");

    add({"waveform_list", "The waveform viewers that are open: each one's run and its traces. It brings none to the front, as waveform_state does.", cmd::object({}, {{"run", cmd::param("string", "only this run directory's")}}),
         [cw](cmd::Context& c, const QJsonObject& a) {
             const QString run = a.contains("run") ? QString::fromStdString(cmd::runDirectory(c, a["run"].toString().toStdString())) : QString();
             QJsonArray out;
             for (const auto* w : cw->viewers()) if (run.isEmpty() || w->run() == run) out.append(QJsonObject{{"run", w->run()}, {"traces", strings(w->expressions())}});
             return QJsonValue(out);
         }});
    viewer("waveform_state",
           "A waveform viewer's traces, the readout of its cursors (a row for x and for each trace, as [name, at A, at B, B - A]), its strips (where each is drawn in the plot, "
           "its traces and limits), its markers, log axes and runs.",
           {}, {}, [](WaveformViewer* w, const QJsonObject&) {
               QJsonArray readout;
               for (int r = 0; r < w->readout()->rowCount(); ++r) {
                   QJsonArray row;
                   for (int c = 0; c < 4; ++c) row.append(w->readout()->item(r, c) ? w->readout()->item(r, c)->text() : "");
                   readout.append(row);
               }
               QJsonObject o = w->state();
               o["traces"] = strings(w->expressions()), o["status"] = w->status(), o["derivation"] = w->derivation(), o["design"] = w->design();
               o["smith"] = w->plot()->smith(), o["readout"] = readout;
               return QJsonValue(o);
           });
    viewer("waveform_remove", "Removes a trace from a waveform viewer, by its position.", {{"index", kTrace}}, {}, [](WaveformViewer* w, const QJsonObject& a) {
        if (!w->removeTrace(a.value("index").toInt())) refuse("no such trace");
        return QJsonValue(strings(w->expressions()));
    });
    viewer("waveform_fit", "Fits a waveform viewer's traces.", {}, {}, [](WaveformViewer* w, const QJsonObject&) {
        w->plot()->remember();
        w->plot()->fit();
        return QJsonValue(true);
    });
    viewer("waveform_cursor", "Places a waveform viewer's cursor A or B at x (a click, or a shift-click, on the plot); waveform_state reads it.",
           {{"cursor", oneOf({"A", "B"}, "which")}, {"x", kX}}, {}, [](WaveformViewer* w, const QJsonObject& a) {
               w->plot()->setCursor(a.value("cursor").toString() == "B" ? 1 : 0, a.value("x").toDouble());
               return QJsonValue(true);
           });
    viewer("waveform_smith", "Shows a waveform viewer's traces on a Smith chart (reflections, as SP(1, 1)), or against their scale again.",
           {{"on", cmd::param("boolean", "true: the Smith chart")}}, {}, [](WaveformViewer* w, const QJsonObject& a) {
               w->setSmith(a.value("on").toBool());
               return QJsonValue(true);
           });
    viewer("waveform_calculate", "The viewer's calculator line: a number's text, or it plots a waveform.", {{"expression", cmd::param("string", "a calculator expression")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) { return QJsonValue(w->calculate(a.value("expression").toString())); });
    viewer("waveform_select", "Selects a trace, cross-probing its net in the schematic.", {{"index", kTrace}}, {}, [](WaveformViewer* w, const QJsonObject& a) {
        w->selectTrace(a.value("index").toInt());
        return QJsonValue(true);
    });
    viewer("waveform_plot", "Plots a waveform in a strip, from the viewer's run or from another laid over it (as a double click or a drag in the results' tree does).",
           {{"expression", cmd::param("string", "a waveform: VT(out), dB20(VF(out)), ...")}},
           {{"from", cmd::param("string", "the run it is read from (default: the viewer's own)")}, {"strip", kStrip}}, [](WaveformViewer* w, const QJsonObject& a) {
               int from = 0;
               if (a.contains("from")) {
                   const QString dir = QFileInfo(a.value("from").toString()).canonicalFilePath();
                   from = (int)w->state().value("runs").toArray().toVariantList().indexOf(dir);
                   if (from < 0) refuse("that run is not in the viewer: waveform_run_add puts it there");
               }
               QString error;
               if (!w->add(a.value("expression").toString(), &error, from, a.value("strip").toInt())) refuse(error);
               return QJsonValue(strings(w->expressions()));
           });
    viewer("waveform_run_add", "Lays another run over the plot: its signals in the tree and, unless overlay is false, the plotted expressions from it too, in one colour family a run.",
           {{"other", cmd::param("string", "the other run's directory")}}, {{"overlay", cmd::param("boolean", "plot the same expressions from it (default true)")}},
           [](WaveformViewer* w, const QJsonObject& a) {
               w->addRun(a.value("other").toString(), a.value("overlay").toBool(true));
               return QJsonValue(strings(w->expressions()));
           });
    viewer("waveform_filter", "Narrows the results' tree to the signals holding a text; returns them.", {{"text", cmd::param("string", "\"\" shows all")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) { return QJsonValue(strings(w->filter(a.value("text").toString()))); });
    viewer("waveform_trace_move", "Moves a trace into a strip (a drag of its curve there); the number of strips is a new one below.", {{"index", kTrace}, {"strip", kStrip}}, {},
           [](WaveformViewer* w, const QJsonObject& a) {
               w->moveTrace(a.value("index").toInt(), a.value("strip").toInt());
               return QJsonValue(w->state().value("strips"));
           });
    viewer("waveform_strips", "Splits the plot into a strip a trace, or joins the strips into one.", {{"mode", oneOf({"split", "join"}, "which")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) {
               w->splitStrips(a.value("mode").toString() == "split");
               return QJsonValue(w->state().value("strips"));
           });
    viewer("waveform_log", "Makes the x or y axis logarithmic, or linear again.", {{"axis", oneOf({"x", "y"}, "which")}, {"on", cmd::param("boolean", "logarithmic")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) {
               const bool x = a.value("axis").toString() == "x", on = a.value("on").toBool();
               w->setLog(x ? on : w->plot()->logX(), x ? w->plot()->logY() : on);
               return QJsonValue(true);
           });
    viewer("waveform_limits", "Sets the limits of the x axis, or of a strip's y axis (both ends of each).", {},
           {{"x_from", kX}, {"x_to", kX}, {"y_from", kY}, {"y_to", kY}, {"strip", kStrip}, {"axis", cmd::param("integer", "0 the left y axis (default), 1 the right")}},
           [](WaveformViewer* w, const QJsonObject& a) {
               const bool x = a.contains("x_from") || a.contains("x_to"), y = a.contains("y_from") || a.contains("y_to");
               if ((!x && !y) || (x && !(a.contains("x_from") && a.contains("x_to"))) || (y && !(a.contains("y_from") && a.contains("y_to"))))
                   refuse("give both x_from and x_to, both y_from and y_to, or all four");
               const int strip = a.value("strip").toInt(), axis = a.value("axis").toInt();
               if (strip < 0 || strip >= w->plot()->strips() || axis < 0 || axis > 1) refuse("no such strip or axis");
               if (x && !(a.value("x_from").toDouble() < a.value("x_to").toDouble())) refuse("x_from must be under x_to");
               if (y && !(a.value("y_from").toDouble() < a.value("y_to").toDouble())) refuse("y_from must be under y_to");
               if (x && w->plot()->logX() && a.value("x_from").toDouble() <= 0) refuse("a log axis has no 0 or negative values");
               w->plot()->remember();
               if (x) w->plot()->setXRange(a.value("x_from").toDouble(), a.value("x_to").toDouble());
               if (y) w->plot()->setYRange(strip, axis, a.value("y_from").toDouble(), a.value("y_to").toDouble());
               return QJsonValue(w->state().value("strips"));
           });
    viewer("waveform_zoom_undo", "Goes back to the view before the last zoom or change of limits.", {}, {}, [](WaveformViewer* w, const QJsonObject&) {
        if (!w->plot()->undoZoom()) refuse("no zoom to undo");
        return QJsonValue(w->state().value("x"));
    });
    viewer("waveform_xy", "Plots the other traces against one of them (x-y); without a trace, against their scale again.", {}, {{"index", kTrace}},
           [](WaveformViewer* w, const QJsonObject& a) {
               if (a.contains("index") && a.value("index").toInt() < 0) refuse("no such trace");
               w->setXY(a.contains("index") ? a.value("index").toInt() : -1);
               return QJsonValue(strings(w->expressions()));
           });

    viewer("waveform_marker_add",
           "Adds a marker: point (trace, x), vertical (x), horizontal (y, strip), delta (trace, x, x2), edge (trace, y the level, n, edge) or spec (trace, y the limit, sense). "
           "Returns what it reads.",
           {{"kind", oneOf({"point", "vertical", "horizontal", "delta", "edge", "spec"}, "which")}},
           {{"trace", kTrace}, {"x", kX}, {"x2", kX}, {"y", kY}, {"strip", kStrip}, {"n", cmd::param("integer", "edge: which crossing, from 1")},
            {"edge", oneOf({"rising", "falling", "either"}, "edge: which way (default either)")}, {"sense", oneOf({"max", "min"}, "spec: the trace stays under (max) or over (min) the limit")},
            {"name", kName}},
           [](WaveformViewer* w, const QJsonObject& a) {
               const QString kind = a.value("kind").toString();
               auto need = [&](const char* key) {
                   if (!a.contains(key)) refuse("a " + kind + " marker needs " + key);
               };
               if (kind == "point" || kind == "vertical" || kind == "delta") need("x");
               if (kind == "delta") need("x2");
               if (kind == "horizontal" || kind == "edge" || kind == "spec") need("y");
               if (kind != "vertical" && kind != "horizontal") need("trace");
               const Marker m{a.value("name").toString(), kind, a.value("trace").toInt(-1), a.value("x").toDouble(), a.value("x2").toDouble(), a.value("y").toDouble(),
                              a.value("n").toInt(1), a.value("strip").toInt(), 0, a.value("edge").toString("either"), a.value("sense").toString("max")};
               const QString name = w->plot()->addMarker(m);
               return QJsonValue(w->plot()->markerInfo(*w->plot()->marker(name)));
           });
    viewer("waveform_marker_set", "Moves or renames a marker (as dragging it, or typing over its name, does); returns what it reads.", {{"name", kName}},
           {{"x", kX}, {"x2", kX}, {"y", kY}, {"new_name", cmd::param("string", "its new name")}}, [](WaveformViewer* w, const QJsonObject& a) {
               const Marker* m = w->plot()->marker(a.value("name").toString());
               if (!m) refuse("no marker " + a.value("name").toString());
               Marker to = *m;
               if (a.contains("x")) to.x = a.value("x").toDouble();
               if (a.contains("x2")) to.x2 = a.value("x2").toDouble();
               if (a.contains("y")) to.y = a.value("y").toDouble();
               if (a.contains("new_name")) to.name = a.value("new_name").toString();
               w->plot()->changeMarker(a.value("name").toString(), to);
               return QJsonValue(w->plot()->markerInfo(*w->plot()->marker(to.name)));
           });
    viewer("waveform_marker_remove", "Removes a marker by name, or all of them.", {}, {{"name", kName}}, [](WaveformViewer* w, const QJsonObject& a) {
        const QString name = a.value("name").toString();
        const bool removedLegacy = w->plot()->removeMarker(name);
        const bool removedExtra = w->markerStore().remove(name);
        if (!removedLegacy && !removedExtra && !name.isEmpty()) refuse("no marker " + name);
        return QJsonValue(w->state().value("markers"));
    });
    viewer("waveform_marker_intercepts", "Returns every trace's value at vertical markers and crossing(s) at horizontal markers.", {}, {},
           [](WaveformViewer* w, const QJsonObject&) { return QJsonValue(w->markerIntercepts()); });
    viewer("waveform_strip_by_family", "Groups traces into contiguous strips by signal, corner, sweep_var, or run.",
           {{"by", oneOf({"signal", "corner", "sweep_var", "run"}, "family grouping key")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) {
               const FamilyGroupBy by = groupByFromString(a.value("by").toString());
               const int strips = w->stripByFamily(by);
               return QJsonValue(QJsonObject{{"strip_count", strips}, {"strips", w->state().value("strips")}});
           });
    viewer("waveform_select_family", "Selects traces matching a family filter (signal, corner, sweep_var, sweep_value, or run).",
           {}, {{"signal", cmd::param("string", "signal expression")}, {"corner", cmd::param("string", "corner label")},
                {"sweep_var", cmd::param("string", "sweep variable name")}, {"sweep_value", cmd::param("number", "sweep value")},
                {"run", cmd::param("string", "run label")}, {"selected", cmd::param("boolean", "select (default true) or deselect")},
                {"exclusive", cmd::param("boolean", "deselect non-matching traces (default false)")}},
           [](WaveformViewer* w, const QJsonObject& a) {
               FamilyFilter f;
               if (a.contains("signal")) f.signal = a.value("signal").toString();
               if (a.contains("corner")) f.corner = a.value("corner").toString();
               if (a.contains("sweep_var")) f.sweepVar = a.value("sweep_var").toString();
               if (a.contains("sweep_value")) f.sweepValue = a.value("sweep_value").toDouble();
               if (a.contains("run")) f.run = a.value("run").toString();
               const int matched = w->selectFamily(f, a.value("selected").toBool(true), a.value("exclusive").toBool(false));
               return QJsonValue(QJsonObject{{"matched", matched}});
           });
    viewer("waveform_combine_strips", "Moves selected traces (or given indices) into target_strip and compacts empty strips.",
           {}, {{"indices", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", "trace indices to combine"}}},
                {"target_strip", kStrip}},
           [](WaveformViewer* w, const QJsonObject& a) {
               if (a.contains("indices")) {
                   FamilyIndex idx = w->familyPanel()->index();
                   idx.clearSelection();
                   for (const auto& v : a.value("indices").toArray()) idx.setTraceSelected(v.toInt(), true);
                   w->familyPanel()->setIndex(std::move(idx));
               }
               const int strips = w->combineSelectedStrips(a.contains("target_strip") ? a.value("target_strip").toInt() : -1);
               return QJsonValue(QJsonObject{{"strip_count", strips}, {"strips", w->state().value("strips")}});
           });
    viewer("waveform_assign_y_axis", "Assigns a trace's Y axis preference (auto, left, or right) in its family layout.",
           {{"index", kTrace}, {"axis", oneOf({"auto", "left", "right"}, "Y axis side")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) {
               w->assignYAxis(a.value("index").toInt(), yAxisFromString(a.value("axis").toString()));
               return QJsonValue(QJsonObject{{"index", a.value("index").toInt()}, {"axis", a.value("axis").toString()}});
           });
    viewer("waveform_swap_sweep_axis", "Transposes trace families over an outer sweep variable sliced at x0.",
           {{"sweep_var", cmd::param("string", "outer sweep variable name")}, {"x0", kX}},
           {{"log_x", cmd::param("boolean", "interpolate along log10(x) (default false)")}},
           [](WaveformViewer* w, const QJsonObject& a) {
               SweepSliceOptions opts;
               opts.sweepVar = a.value("sweep_var").toString();
               opts.x0 = a.value("x0").toDouble();
               opts.logX = a.value("log_x").toBool(false);
               return QJsonValue(w->swapSweepAxis(opts));
           });
    viewer("waveform_search", "Searches an analog trace for threshold crossings, comparisons, or local extrema, or steps/marks/clears search hits.",
           {}, {{"mode", cmd::param("string", "search mode: ==, !=, <, <=, >, >=, rising_edge, falling_edge, any_edge, local_min, local_max")},
                {"threshold", cmd::param("string", "value/threshold expression (supports SI suffixes)")},
                {"tolerance", cmd::param("number", "equality tolerance (>= 0)")},
                {"trace", kTrace},
                {"action", oneOf({"search", "next", "prev", "mark_all", "clear"}, "action to perform (default search)")}},
           [](WaveformViewer* w, const QJsonObject& a) {
               const QString action = a.value("action").toString("search");
               if (action == "clear") { w->clearSearch(); return QJsonValue(QJsonObject{{"count", 0}}); }
               if (action == "next") return QJsonValue(QJsonObject{{"active", w->stepSearchHit(1)}});
               if (action == "prev") return QJsonValue(QJsonObject{{"active", w->stepSearchHit(-1)}});
               if (action == "mark_all") return QJsonValue(QJsonObject{{"marked", w->markAllSearchHits()}});
               return QJsonValue(w->runSearch(a.value("mode").toString("rising_edge"), a.value("threshold").toString(), a.value("tolerance").toDouble(0.0), a.value("trace").toInt(-1)));
           });
    viewer("waveform_snap", "Enables or disables snapping cursor A to the nearest transition of the selected trace.",
           {{"enabled", cmd::param("boolean", "true to enable snap-to-transition")}}, {{"trace", kTrace}},
           [](WaveformViewer* w, const QJsonObject& a) {
               w->setSnapEnabled(a.value("enabled").toBool(), a.value("trace").toInt(-1));
               return QJsonValue(w->snapEnabled());
           });
    viewer("waveform_step", "Steps cursor A forward or backward by a fixed positive delta, clamped to the current X range.",
           {{"delta", cmd::param("number", "step size (> 0)")}, {"direction", cmd::param("integer", "-1 backward or +1 forward")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) {
               const double x = w->stepCursor(a.value("direction").toInt(), a.value("delta").toDouble());
               return QJsonValue(x);
           });

    viewer("waveform_panel", "Brings a panel under the plot to the front.", {{"panel", oneOf({"cursors", "markers", "table", "steps"}, "which")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) {
               w->showPanel(a.value("panel").toString());
               return QJsonValue(true);
           });
    viewer("waveform_table", "The traces as a table: {columns, rows, points}, a row for each x any trace has.", {}, {{"rows", cmd::param("integer", "at most so many (default 200)")}},
           [](WaveformViewer* w, const QJsonObject& a) { return QJsonValue(w->table(a.value("rows").toInt(200))); });
    viewer("waveform_calculator", "Opens or closes the calculator window, or puts text into its expression; returns its state.", {},
           {{"visible", cmd::param("boolean", "shown or not")}, {"text", cmd::param("string", "put in at the expression's cursor")}}, [](WaveformViewer* w, const QJsonObject& a) {
               if (a.contains("visible")) w->showCalculator(a.value("visible").toBool());
               if (a.contains("text")) w->insert(a.value("text").toString());
               return QJsonValue(w->calculatorState());
           });
    viewer("waveform_export", "Writes the plot out: the numbers to a .csv file, the picture to .png or .svg, by the file's ending.", {{"file", cmd::param("string", "where")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) {
               if (!QFileInfo(a.value("file").toString()).isAbsolute()) refuse("give the file's full path");
               w->exportTo(a.value("file").toString());
               return QJsonValue(a.value("file"));
           });
    viewer("waveform_setup_save", "Saves the plot's setup (traces, strips, markers, axes, limits) as <name>.json in the run's plots folder.", {{"name", cmd::param("string", "a name")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) { return QJsonValue(w->setupSave(a.value("name").toString())); });
    viewer("waveform_setup_load", "Opens a saved plot setup of the run.", {{"name", cmd::param("string", "its name (waveform_setups)")}}, {},
           [](WaveformViewer* w, const QJsonObject& a) {
               w->setupLoad(a.value("name").toString());
               return QJsonValue(strings(w->expressions()));
           });
    viewer("waveform_setups", "The names of a run's saved plot setups.", {}, {}, [](WaveformViewer* w, const QJsonObject&) { return QJsonValue(strings(w->setups())); });

    add({"calc_output", "Makes a calculator expression an output of an ADE view's test (replacing one of the same name), with its specification if given.",
         cmd::object({{"library", cmd::param("string", "library name")}, {"cell", cmd::param("string", "cell name")}, {"view", cmd::param("string", "the ADE view")},
                      {"test", cmd::param("string", "the test")}, {"name", cmd::param("string", "the output's name")}, {"expression", cmd::param("string", "a calculator expression")}},
                     {{"min", cmd::param("string", "spec: at least")}, {"max", cmd::param("string", "spec: at most")}}),
         [s](cmd::Context&, const QJsonObject& a) {
             const QJsonObject where{{"library", a.value("library")}, {"cell", a.value("cell")}, {"view", a.value("view")}};
             if (a.value("name").toString().trimmed().isEmpty() || a.value("expression").toString().trimmed().isEmpty()) refuse("an output needs a name and an expression");
             const cmd::Result got = s->call("ade_setup_get", where);
             if (!got.ok) refuse(got.error);
             QJsonObject setup = got.value.toObject();
             QJsonArray outputs = setup.value("outputs").toArray();
             QJsonObject output{{"test", a.value("test")}, {"name", a.value("name")}, {"expression", a.value("expression")}};
             for (const char* k : {"min", "max"})
                 if (a.contains(k)) output[k] = a.value(k);
             int at = 0;
             while (at < outputs.size() && !(outputs[at].toObject().value("name") == a.value("name") && outputs[at].toObject().value("test") == a.value("test"))) ++at;
             if (at < outputs.size()) outputs[at] = output;
             else outputs.append(output);
             setup["outputs"] = outputs;
             QJsonObject set = where;
             set["setup"] = setup;
             const cmd::Result r = s->call("ade_setup_set", set);
             if (!r.ok) refuse(r.error);
             return QJsonValue(output);
         }});
}

}  // namespace app
