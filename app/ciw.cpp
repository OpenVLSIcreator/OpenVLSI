#include "app/ciw.h"

#include "app/library_manager.h"
#include "app/ade_explorer.h"
#include "app/explore.h"
#include "app/formal_view.h"
#include "app/implement.h"
#include "app/coverage_view.h"
#include "app/floorplan_view.h"
#include "app/palette.h"
#include "app/patterns_view.h"
#include "app/layout_viewer.h"
#include "app/rtl_stage.h"
#include "app/test_stage.h"
#include "app/ui_commands.h"
#include "app/kit_view.h"
#include "app/netlist_view.h"
#include "app/verifier.h"
#include "app/ship_view.h"
#include "app/tt_check.h"
#include "flow/tinytapeout.h"
#include "app/view_editor.h"
#include "app/waveform_viewer.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCompleter>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStringListModel>
#include <QVBoxLayout>

namespace app {

namespace {
QString compact(const QJsonValue& v) {
    const QByteArray a = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(a.mid(1, a.size() - 2));
}

bool writeScriptFile(const QString& path, const QString& text, QString* error) {
    const QString clean = path.trimmed();
    if (clean.isEmpty()) {
        if (error) *error = "path must not be empty";
        return false;
    }
    const QFileInfo info(clean);
    if (info.exists() && info.isDir()) {
        if (error) *error = "path is a directory, not a file: " + clean;
        return false;
    }
    const QFileInfo parent(info.dir().path());
    if (!parent.exists() || !parent.isDir()) {
        if (error) *error = "parent directory does not exist: " + info.dir().path();
        return false;
    }
    QSaveFile file(clean);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = "could not open " + clean + " for writing: " + file.errorString();
        return false;
    }
    const QByteArray bytes = text.toUtf8();
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        if (error) *error = "could not write " + clean + ": " + file.errorString();
        return false;
    }
    if (!file.commit()) {
        if (error) *error = "could not save " + clean + ": " + file.errorString();
        return false;
    }
    return true;
}

QString scriptFilterFor(EchoFormat format) {
    switch (format) {
    case EchoFormat::Tcl: return "Tcl scripts (*.tcl);;All files (*)";
    case EchoFormat::Python: return "Python scripts (*.py);;All files (*)";
    case EchoFormat::Json: return "JSON Lines (*.jsonl);;All files (*)";
    }
    return "All files (*)";
}
}  // namespace

Ciw::Ciw(Session& session, QWidget* parent) : QMainWindow(parent), session_(session) {
    qRegisterMetaType<app::EchoFormat>("app::EchoFormat");
    setWindowTitle("OpenVLSI — " + session.workspaceFile());
    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(6);
    auto* formatLabel = new QLabel("Format", central);
    formatLabel->setProperty("role", "muted");
    formatBox_ = new QComboBox(central);
    formatBox_->addItem(ActionEcho::formatLabel(EchoFormat::Json), static_cast<int>(EchoFormat::Json));
    formatBox_->addItem(ActionEcho::formatLabel(EchoFormat::Tcl), static_cast<int>(EchoFormat::Tcl));
    formatBox_->addItem(ActionEcho::formatLabel(EchoFormat::Python), static_cast<int>(EchoFormat::Python));
    formatBox_->setAccessibleName("Log format");
    formatBox_->setToolTip("Format used when echoing and exporting commands");
    recordUiBox_ = new QCheckBox("Record UI actions", central);
    recordUiBox_->setAccessibleName("Record UI actions");
    recordUiBox_->setToolTip("Also echo and export read-only view and UI commands");
    copyButton_ = new QPushButton("Copy", central);
    copyButton_->setAccessibleName("Copy command log");
    copyButton_->setToolTip("Copy the recorded commands as a script in the selected format");
    copyButton_->setProperty("api", "ciw_copy_log");
    saveButton_ = new QPushButton("Save Script…", central);
    saveButton_->setAccessibleName("Save command script");
    saveButton_->setToolTip("Save the recorded commands as a Tcl, Python, or JSONL script");
    saveButton_->setProperty("api", "ciw_save_script");
    bar->addWidget(formatLabel);
    bar->addWidget(formatBox_);
    bar->addWidget(recordUiBox_);
    bar->addStretch(1);
    bar->addWidget(copyButton_);
    bar->addWidget(saveButton_);
    log_ = new QPlainTextEdit(central);
    log_->setReadOnly(true);
    log_->setFont(QFont("Menlo"));
    log_->setAccessibleName("Command log");
    input_ = new QLineEdit(central);
    input_->setPlaceholderText("command {json arguments}, e.g. cell_list {\"library\": \"analog\"}  (Up/Down for history)");
    completerModel_ = new QStringListModel(this);
    completer_ = new QCompleter(completerModel_, this);
    completer_->setCaseSensitivity(Qt::CaseInsensitive);
    completer_->setFilterMode(Qt::MatchContains);
    completer_->setCompletionMode(QCompleter::PopupCompletion);
    input_->setCompleter(completer_);
    input_->installEventFilter(this);
    layout->addLayout(bar);
    layout->addWidget(log_);
    layout->addWidget(input_);
    setCentralWidget(central);
    connect(formatBox_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        setEchoFormat(static_cast<EchoFormat>(formatBox_->itemData(index).toInt()));
    });
    connect(recordUiBox_, &QCheckBox::toggled, this, [this](bool on) { setRecordUiActions(on); });
    connect(copyButton_, &QPushButton::clicked, this, [this] {
        QString error;
        if (!copyScript(echoFormat_, recordUiActions_, &error)) note(error, true);
    });
    connect(saveButton_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, "Save Command Script", QString(), scriptFilterFor(echoFormat_));
        if (path.isEmpty()) return;
        QString error;
        if (!saveScript(path, echoFormat_, recordUiActions_, &error)) note(error, true);
        else note("saved script: " + path);
    });
    connect(input_, &QLineEdit::returnPressed, this, [this] {
        const QString raw = input_->text().trimmed();
        if (!raw.isEmpty() && (history_.isEmpty() || history_.back() != raw)) history_.append(raw);
        historyIndex_ = -1;
        historyDraft_.clear();
        if (runLine(raw)) input_->clear();
    });
    refreshCompleter();

    // every command any window runs, echoed with its outcome
    connect(&session_, &Session::called, this, [this](const QString& name, const QJsonObject& args, const cmd::Result& r, bool readOnly) {
        if (readOnly && ((!typed_ && !recordUiActions_) || session_.depth() > 0)) return;  // a window's browsing is not echoed unless opted in; its changes and anything typed are
        const QString line = ActionEcho::format(name, args, echoFormat_);
        append("<span style='white-space:pre'>" + line.toHtmlEscaped() + "</span>");
        append(r.ok ? "<span style='color:gray'>⇒ " + compact(r.value).toHtmlEscaped() + "</span>"
                    : "<span style='color:#c0392b'>✗ " + r.error.toHtmlEscaped() + "</span>");
        if (!journal_) {
            JournalEntry entry;
            entry.seq = ++localSeq_;
            entry.timestampMs = QDateTime::currentMSecsSinceEpoch();
            entry.command = name;
            entry.args = args;
            entry.ok = r.ok;
            entry.error = r.error;
            entry.readOnly = readOnly;
            localEntries_.append(entry);
        }
    });

    const QJsonObject kEchoFormat{{"type", "string"}, {"enum", QJsonArray{"json", "tcl", "python"}}, {"description", "command format: json, tcl, or python"}};
    session_.addCommand({"ciw_set_format", "Sets the command window's echo and export format (json, tcl, or python); returns the active format.",
                         cmd::object({{"format", kEchoFormat}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             EchoFormat fmt = EchoFormat::Json;
                             if (!ActionEcho::parseFormat(a.value("format").toString(), &fmt))
                                 throw std::runtime_error("unknown format (expected json, tcl, or python)");
                             setEchoFormat(fmt);
                             return QJsonValue(ActionEcho::formatName(echoFormat_));
                         },
                         true});
    session_.addCommand({"ciw_record_ui", "Enables or disables echoing and exporting read-only view and UI commands in the command window.",
                         cmd::object({{"enabled", cmd::param("boolean", "true to capture read-only UI commands")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             setRecordUiActions(a.value("enabled").toBool());
                             return QJsonValue(recordUiActions_);
                         },
                         true});
    session_.addCommand({"ciw_copy_log", "Copies the command window's recorded commands to the clipboard in the chosen format.",
                         cmd::object({}, {{"format", kEchoFormat}, {"include_read_only", cmd::param("boolean", "include read-only commands (defaults to Record UI actions)")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             EchoFormat fmt = echoFormat_;
                             if (a.contains("format") && !ActionEcho::parseFormat(a.value("format").toString(), &fmt))
                                 throw std::runtime_error("unknown format (expected json, tcl, or python)");
                             const bool includeRo = a.contains("include_read_only") ? a.value("include_read_only").toBool() : recordUiActions_;
                             QString error;
                             const QString text = exportScript(fmt, includeRo, &error);
                             if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
                             if (text.isEmpty()) throw std::runtime_error("no commands recorded yet");
                             QClipboard* clipboard = QGuiApplication::clipboard();
                             if (!clipboard) throw std::runtime_error("clipboard is unavailable");
                             clipboard->setText(text);
                             return QJsonValue(QJsonObject{{"format", ActionEcho::formatName(fmt)}, {"text", text}});
                         },
                         true});
    session_.addCommand({"ciw_save_script", "Exports the command window's recorded commands to a Tcl, Python, or JSONL script file.",
                         cmd::object({{"path", cmd::param("string", "destination script file path")}},
                                     {{"format", kEchoFormat}, {"include_read_only", cmd::param("boolean", "include read-only commands (defaults to Record UI actions)")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             EchoFormat fmt = echoFormat_;
                             if (a.contains("format") && !ActionEcho::parseFormat(a.value("format").toString(), &fmt))
                                 throw std::runtime_error("unknown format (expected json, tcl, or python)");
                             const bool includeRo = a.contains("include_read_only") ? a.value("include_read_only").toBool() : recordUiActions_;
                             const QString path = a.value("path").toString().trimmed();
                             QString error;
                             if (!saveScript(path, fmt, includeRo, &error)) throw std::runtime_error(error.toStdString());
                             return QJsonValue(QJsonObject{{"path", path}, {"format", ActionEcho::formatName(fmt)}});
                         },
                         false});

    session_.addCommand({"editor_open", "Opens a view's tool (the GUI's command): the schematic or symbol editor, the layout editor, ADE Explorer on a maestro view, "
                                        "the Verifier, the hierarchy editor on a config view, an extracted view's netlist, or a veriloga view's text; returns the view's type.",
                         cmd::object({{"library", cmd::param("string", "library name")}, {"cell", cmd::param("string", "cell name")},
                                      {"view", cmd::param("string", "view name")}}),
                         [this](cmd::Context& c, const QJsonObject& a) {
                             const QString lib = a["library"].toString(), cell = a["cell"].toString(), view = a["view"].toString();
                             const std::string type = c.workspace.library(lib.toStdString()).viewType(cell.toStdString(), view.toStdString());
                             if (type != "schematic" && type != "symbol" && type != "maestro" && type != "layout" && type != "verifier" && type != "config" && type != "extracted" && type != "veriloga")
                                 throw std::runtime_error("no tool for a " + type + " view yet (schematic, symbol, maestro, layout, verifier, config, extracted and veriloga)");
                             QPointer<QWidget>& e = editors_[lib + "/" + cell + "/" + view];
                             if (!e && type == "maestro") e = new AdeExplorer(session_, lib, cell, view, this);
                             else if (!e && type == "layout") e = new LayoutViewer(session_, lib, cell, view, this);
                             else if (!e && type == "verifier") e = new Verifier(session_, lib, cell, view, this);
                             else if (!e && (type == "config" || type == "extracted" || type == "veriloga")) e = new NetlistView(session_, lib, cell, view, this);
                             else if (!e) e = new ViewEditor(session_, lib, cell, view, this);
                             present(e);
                             return QJsonValue(QString::fromStdString(type));
                         },
                         true});

    const QJsonObject kRun = cmd::param("string", "a run directory (simulate's run, an ADE point's dir)");
    session_.addCommand({"waveform_open", "Opens the waveform viewer on a run (the GUI's command); returns the run's top schematic.",
                         cmd::object({{"run", kRun}}),
                         [this](cmd::Context& c, const QJsonObject& a) { return QJsonValue(openViewer(c, a["run"].toString())->design()); }, true});
    session_.addCommand({"waveform_add", "Plots a calculator expression's waveform in a run's viewer (opened if need be).",
                         cmd::object({{"run", kRun}, {"expression", cmd::param("string", "a waveform: VT(out), dB20(VF(out)), ...")}}),
                         [this](cmd::Context& c, const QJsonObject& a) {
                             QString error;
                             if (!openViewer(c, a["run"].toString())->add(a["expression"].toString(), &error)) throw std::runtime_error(error.toStdString());
                             return a["expression"];
                         },
                         true});
    session_.addCommand({"waveform_clear", "Removes every trace from a run's viewer.", cmd::object({{"run", kRun}}),
                         [this](cmd::Context& c, const QJsonObject& a) {
                             openViewer(c, a["run"].toString())->clear();
                             return QJsonValue(true);
                         },
                         true});
    addWaveformCommands(session_, *this);
    session_.addCommand({"waveform_probe", "Plots a net of a schematic in the newest viewer showing a run of it (the schematic's Plot Net).",
                         cmd::object({{"library", cmd::param("string", "library name")}, {"cell", cmd::param("string", "cell name")},
                                      {"view", cmd::param("string", "the schematic view")}, {"net", cmd::param("string", "net name")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString design = a["library"].toString() + "/" + a["cell"].toString() + "/" + a["view"].toString();
                             for (auto it = viewers_.rbegin(); it != viewers_.rend(); ++it) {
                                 if (!*it || (*it)->design() != design) continue;
                                 const QString e = (*it)->defaultAccess() + "(" + a["net"].toString() + ")";
                                 QString error;
                                 if ((*it)->picking() && !(*it)->defaultAccess().isEmpty()) {  // the calculator is open: the net goes into its expression
                                     (*it)->insert(e);
                                     return QJsonValue(e);
                                 }
                                 if ((*it)->defaultAccess().isEmpty() || !(*it)->add(e, &error))
                                     throw std::runtime_error(error.isEmpty() ? "the run has no waveform analysis" : error.toStdString());
                                 present(*it);
                                 return QJsonValue(e);
                             }
                             throw std::runtime_error("no waveform viewer shows a run of " + design.toStdString() + "; open one (waveform_open)");
                         },
                         true});
    session_.addCommand({"editor_select_net", "Selects a net's wires and labels in a schematic's editor (opened if need be); returns how many.",
                         cmd::object({{"library", cmd::param("string", "library name")}, {"cell", cmd::param("string", "cell name")},
                                      {"view", cmd::param("string", "the schematic view")}, {"net", cmd::param("string", "net name")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const cmd::Result r = session_.call("editor_open", {{"library", a["library"]}, {"cell", a["cell"]}, {"view", a["view"]}});
                             ViewEditor* e = editor(a["library"].toString(), a["cell"].toString(), a["view"].toString());
                             if (!r.ok || !e || !e->isSchematic()) throw std::runtime_error(r.ok ? "not a schematic" : r.error.toStdString());
                             const int n = e->selectNet(a["net"].toString());
                             if (n == 0) throw std::runtime_error("no wire or label of net " + a["net"].toString().toStdString() + " in " +
                                                                  a["cell"].toString().toStdString());
                             return QJsonValue(n);
                         },
                         true});

    session_.addCommand({"editor_select_instance", "Selects an instance in a schematic's editor (opened if need be), its name matched in any case, as LVS reports devices; "
                                                   "returns its name.",
                         cmd::object({{"library", cmd::param("string", "library name")}, {"cell", cmd::param("string", "cell name")},
                                      {"view", cmd::param("string", "the schematic view")}, {"instance", cmd::param("string", "instance name")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const cmd::Result r = session_.call("editor_open", {{"library", a["library"]}, {"cell", a["cell"]}, {"view", a["view"]}});
                             ViewEditor* e = editor(a["library"].toString(), a["cell"].toString(), a["view"].toString());
                             if (!r.ok || !e || !e->isSchematic()) throw std::runtime_error(r.ok ? "not a schematic" : r.error.toStdString());
                             if (!e->selectInstance(a["instance"].toString()))
                                 throw std::runtime_error("no instance " + a["instance"].toString().toStdString() + " in " + a["cell"].toString().toStdString());
                             return QJsonValue(e->selection().begin()->second);
                         },
                         true});

    session_.addCommand({"cross_probe", "Highlights a net or device simultaneously across Schematic, Layout, and Waveforms (live 3-way cross-probing). "
                                        "Without open=true, updates already-open views in place (ideal for side-by-side split view).",
                         cmd::object({{"library", cmd::param("string", "library name")}, {"cell", cmd::param("string", "cell name")}},
                                     {{"net", cmd::param("string", "net name to highlight across schematic, layout, and waveforms")},
                                      {"instance", cmd::param("string", "device/instance name to highlight across schematic and layout")},
                                      {"schematic_view", cmd::param("string", "schematic view name (default schematic)")},
                                      {"layout_view", cmd::param("string", "layout view name (default layout)")},
                                      {"open", cmd::param("boolean", "open schematic/layout views if not already open (default false)")},
                                      {"probe", cmd::param("boolean", "add trace to open waveform viewer if net is not yet plotted (default false)")},
                                      {"zoom", cmd::param("boolean", "zoom layout viewer to the highlighted net/device (default true)")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString lib = a["library"].toString(), cell = a["cell"].toString();
                             const QString net = a["net"].toString().trimmed(), inst = a["instance"].toString().trimmed();
                             if (net.isEmpty() && inst.isEmpty()) throw std::invalid_argument("give net or instance to cross-probe");
                             const QString schView = a.value("schematic_view").toString("schematic");
                             const QString layView = a.value("layout_view").toString("layout");
                             const bool openMissing = a.value("open").toBool(false);
                             const bool probeWave = a.value("probe").toBool(false);
                             const bool zoom = a.value("zoom").toBool(true);

                             bool schHit = false, layHit = false, waveHit = false;
                             ViewEditor* ve = editor(lib, cell, schView);
                             if (!ve && openMissing) {
                                 if (session_.call("editor_open", {{"library", lib}, {"cell", cell}, {"view", schView}}).ok)
                                     ve = editor(lib, cell, schView);
                             }
                             if (ve && ve->isSchematic()) {
                                 if (!inst.isEmpty()) schHit = ve->selectInstance(inst);
                                 if (!schHit && !net.isEmpty()) schHit = ve->selectNet(net) > 0;
                             }

                             LayoutViewer* lv = this->layout(lib, cell, layView);
                             if (!lv && openMissing) {
                                 if (session_.call("editor_open", {{"library", lib}, {"cell", cell}, {"view", layView}}).ok)
                                     lv = this->layout(lib, cell, layView);
                             }
                             if (lv) {
                                 if (!inst.isEmpty()) layHit = lv->highlightInstanceByName(inst, zoom);
                                 if (!layHit && !net.isEmpty()) layHit = lv->highlightNetByName(net, zoom) > 0;
                             }

                             if (!net.isEmpty()) {
                                 const QString prefix = lib + "/" + cell + "/";
                                 for (auto it = viewers_.rbegin(); it != viewers_.rend(); ++it) {
                                     if (!*it) continue;
                                     if (!(*it)->design().isEmpty() && !(*it)->design().startsWith(prefix)) continue;
                                     if ((*it)->selectNetTrace(net)) {
                                         waveHit = true;
                                         break;
                                     }
                                     if (probeWave && !(*it)->defaultAccess().isEmpty()) {
                                         const QString expr = (*it)->defaultAccess() + "(\"" + net + "\")";
                                         QString err;
                                         if ((*it)->add(expr, &err)) {
                                             waveHit = true;
                                             break;
                                         }
                                     }
                                 }
                             }
                             return QJsonValue(QJsonObject{{"library", lib}, {"cell", cell}, {"net", net}, {"instance", inst},
                                                           {"schematic", schHit}, {"layout", layHit}, {"waveform", waveHit}});
                         },
                         true});

    session_.addCommand({"flow_explore_view", "Opens an exploration as a tab: its points on a chart and in a table (the GUI's command).",
                         cmd::object({{"explore", cmd::param("string", "an exploration: <design>/explore.N")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString name = a["explore"].toString();
                             const cmd::Result known = session_.call("flow_explore_report", {{"explore", name}});
                             if (!known.ok) throw std::runtime_error(known.error.toStdString());
                             auto& view = exploreViews_[name];
                             if (!view) {
                                 view = new ExploreView(session_, name, this);
                                 connect(view, &ExploreView::openRunRequested, this, [this](const QString& run) { session_.call("flow_view", {{"run", run}}); });
                             }
                             view->refresh();
                             present(view);
                             return QJsonValue(true);
                         },
                         true});

    session_.addCommand({"dft_view", "Opens a pattern run as a tab: its coverage, how it grows, and the faults it does not show (the GUI's command).",
                         cmd::object({{"run", cmd::param("string", "a pattern run: <design>/run.N, as dft_list names it")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString run = a["run"].toString();
                             const cmd::Result known = session_.call("dft_result", {{"run", run}});
                             if (!known.ok) throw std::runtime_error(known.error.toStdString());
                             auto& view = patternsViews_[run];
                             if (!view) view = new PatternsView(session_, run, this);
                             view->refresh();
                             present(view);
                             return QJsonValue(view->verdict());
                         },
                         true});

    const QJsonObject kKitName{{"type", "string"}, {"x-choices", true}, {"description", "the kit's name (kit_list)"}};
    session_.addCommand({"kit_view", "Opens a process kit's editor as a tab, at one of its parts (the GUI's command); every change in it is a kit_set. Returns what it shows: the part's fields (kit_fields says what each is) and value, whether the kit can be "
                                     "changed, its problems, and how many changes can be undone.",
                         cmd::object({{"kit", kKitName}}, {{"part", QJsonObject{{"type", "array"}, {"description", "the names from the top of kit.json down: [\"layout\", \"metals\"], or a device, [\"devices\", \"cells\", \"nmos\"]"}, {"items", QJsonObject{{"type", "string"}}}}}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString kit = a["kit"].toString();
                             const cmd::Result known = session_.call("kit_get", {{"kit", kit}});
                             if (!known.ok) throw std::runtime_error(known.error.toStdString());
                             auto& view = kitViews_[kit];
                             if (!view) view = new KitView(session_, kit, this);
                             QStringList part;
                             for (const auto& p : a["part"].toArray()) part << p.toString();
                             if (a.contains("part") && !view->showPart(part)) throw std::runtime_error("the kit " + kit.toStdString() + " has no part " + part.join(" > ").toStdString() + " (kit_fields)");
                             present(view);
                             return QJsonValue(view->shown());
                         },
                         true});
    session_.addCommand({"kit_view_undo", "Takes back the last change of a kit whose editor is open, by whatever way it was made; redo makes it again. Returns what the editor then shows.",
                         cmd::object({{"kit", kKitName}}, {{"redo", cmd::param("boolean", "make the change taken back again")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const auto it = kitViews_.find(a["kit"].toString());
                             if (it == kitViews_.end() || !it->second) throw std::runtime_error("no editor is open on the kit " + a["kit"].toString().toStdString() + " (kit_view)");
                             if (!(a["redo"].toBool() ? it->second->redo() : it->second->undo())) throw std::runtime_error(a["redo"].toBool() ? "nothing to redo" : "nothing to undo");
                             return QJsonValue(it->second->shown());
                         },
                         true});

    const QJsonObject kShipOf = cmd::object({}, {{"library", cmd::param("string", "library name, of a layout drawn here")}, {"cell", cmd::param("string", "its top cell")}, {"view", cmd::param("string", "its layout view (default \"layout\")")},
                                                 {"run", cmd::param("string", "or a finished run of the flow: <design>/run.N")}})["properties"].toObject();
    const auto ship = [this](const QJsonObject& a, bool open) -> ShipView* {
        QJsonObject of = a.contains("run") ? QJsonObject{{"run", a["run"]}} : QJsonObject{{"library", a["library"]}, {"cell", a["cell"]}, {"view", a.contains("view") ? a["view"] : QJsonValue("layout")}};
        if (a.contains("run") == a.contains("library") || a.contains("library") != a.contains("cell")) throw std::invalid_argument("give a layout's library and cell (and view), or a run of the flow");
        const QString key = a.contains("run") ? a["run"].toString() : a["library"].toString() + "/" + a["cell"].toString() + "/" + of["view"].toString();
        auto& view = shipViews_[key];
        if (!view) {
            if (!open) throw std::runtime_error("Ship It is not open on " + key.toStdString() + " (ship_view)");
            const cmd::Result takes = session_.call("shuttle_list", a.contains("run") ? QJsonObject{{"run", a["run"]}} : QJsonObject{{"library", a["library"]}});
            if (!takes.ok) throw std::runtime_error(takes.error.toStdString());
            if (!a.contains("run")) {
                const cmd::Result there = session_.call("layout_info", of);
                if (!there.ok) throw std::runtime_error(there.error.toStdString());
            }
            view = new ShipView(session_, of, this);
            view->setForm([this](const QString& command, const QJsonObject& prefill) { return forms_ ? forms_(command, prefill) : false; });
        }
        present(view);
        return view;
    };
    const auto shipWith = [kShipOf](QJsonObject more, const QJsonArray& required = {}) {
        for (auto it = kShipOf.begin(); it != kShipOf.end(); ++it) more[it.key()] = it.value();
        QJsonObject o{{"type", "object"}, {"properties", more}};
        if (!required.isEmpty()) o["required"] = required;
        return o;
    };
    session_.addCommand({"ship_view", "Opens Ship It as a tab on a layout or a run (the GUI's command): what a shuttle asks of it, line by line, the project's facts, and the folder to hand in. shuttle chooses which run it is to go on, page which side is seen. "
                                      "Returns what it shows: the shuttle, the verdict, each line's state and what was found.",
                         shipWith({{"shuttle", QJsonObject{{"type", "string"}, {"x-choices", true}, {"description", "the shuttle's name (shuttle_list)"}}}, {"page", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"checklist", "project", "check"}}, {"description", "the checklist, the project's facts, or Tiny Tapeout's own check"}}}}),
                         [ship](cmd::Context&, const QJsonObject& a) {
                             ShipView* view = ship(a, true);
                             if (a.contains("shuttle") && !view->chooseShuttle(a["shuttle"].toString())) throw std::runtime_error(view->shown()["message"].toString().toStdString());
                             if (a["page"] == "check") {
                                 if (!view->shuttleCheck()) throw std::invalid_argument("that check is for Tiny Tapeout's runs (shuttle)");
                                 return QJsonValue(view->shown());
                             }
                             if (a.contains("page")) view->showPage(a["page"] == "project");
                             if (a["page"] != "project") view->check();
                             return QJsonValue(view->shown());
                         },
                         true});
    session_.addCommand({"ship_view_mend", "Does what a line's button does in an open Ship It: runs the check, opens what is to be mended, or goes to the fact to fill in; explain goes to where a finding is explained. Returns what the tab then shows.",
                         shipWith({{"line", cmd::param("string", "the line's id")}, {"explain", cmd::param("boolean", "explain the finding instead (default false)")}}, {"line"}),
                         [ship](cmd::Context&, const QJsonObject& a) {
                             ShipView* view = ship(a, false);
                             if (!view->mend(a["line"].toString(), a["explain"].toBool())) throw std::runtime_error(view->shown()["message"].toString().toStdString());
                             return QJsonValue(view->shown());
                         },
                         true});
    session_.addCommand({"ship_view_check", "Runs Tiny Tapeout's own check (tt-support-tools, precheck.py) in the window, step by step: this computer, the project, the shuttle's checks. It goes on while this returns: "
                                            "ship_view with page check says how far it is, and each check's verdict. What is not given is looked for; stop ends it.",
                         shipWith({{"project_dir", cmd::param("string", "the project's folder, with info.yaml (default: the chip itself, as Ship It writes it)")},
                                   {"tt_tools_dir", cmd::param("string", "the tt-support-tools folder")},
                                   {"python", cmd::param("string", "a Python with precheck/requirements.txt installed")},
                                   {"pdk_root", cmd::param("string", "the folder that holds sky130A or ihp-sg13g2")},
                                   {"programs", cmd::param("string", "a folder with klayout and magic")},
                                   {"stop", cmd::param("boolean", "end the one that runs (default false)")}}),
                         [ship](cmd::Context&, const QJsonObject& a) {
                             ShipView* view = ship(a, false);
                             TtCheck* check = view->shuttleCheck();
                             if (!check) throw std::invalid_argument("that check is for Tiny Tapeout's runs: choose one (ship_view, shuttle)");
                             if (a["stop"].toBool()) check->stop();
                             else check->start(a);
                             return QJsonValue(view->shown()["check"]);
                         },
                         true});
    session_.addCommand({"tt_env", "Detects external Tiny Tapeout-compatible tools (tt-support-tools, docker, git, python3). Returns paths and Apache-2.0 metadata.",
                         cmd::object({}, {
                             {"project_dir", cmd::param("string", "project directory containing info.yaml and optional tt/")},
                             {"tt_tools_dir", cmd::param("string", "optional path to TinyTapeout/tt-support-tools checkout")},
                             {"probe_docker", cmd::param("boolean", "probe whether Docker daemon is running (default true)")},
                         }),
                         [](cmd::Context&, const QJsonObject& a) {
                             const bool probe = !a.contains("probe_docker") || a["probe_docker"].toBool();
                             return QJsonValue(flow::detectTtEnvironment(a["project_dir"].toString(), a["tt_tools_dir"].toString(), probe).toJson());
                         },
                         true});
    session_.addCommand({"tt_precheck", "Validates info.yaml and runs (or dry-runs) an external Tiny Tapeout-compatible tt-support-tools pipeline (tt_tool.py + precheck.py). Not affiliated with or endorsed by Tiny Tapeout.",
                         cmd::object({{"project_dir", cmd::param("string", "project directory containing info.yaml")}}, {
                             {"pdk", cmd::param("string", "sky130A or ihp-sg13g2 (default sky130A)")},
                             {"tt_tools_dir", cmd::param("string", "optional path to tt-support-tools checkout")},
                             {"harden", cmd::param("boolean", "include tt_tool.py --harden step (default false)")},
                             {"docker", cmd::param("boolean", "run inside LibreLane Docker container (default false)")},
                             {"dry_run", cmd::param("boolean", "validate info.yaml and return command plan without running (default true)")},
                             {"docker_image", cmd::param("string", "optional Docker image override")},
                             {"python", cmd::param("string", "a Python with precheck/requirements.txt installed (default: looked for)")},
                             {"pdk_root", cmd::param("string", "the folder that holds sky130A or ihp-sg13g2 (default: looked for)")},
                             {"programs", cmd::param("string", "a folder with klayout and magic (default: the PATH)")},
                         }),
                         [](cmd::Context&, const QJsonObject& a) {
                             const bool dry = !a.contains("dry_run") || a["dry_run"].toBool();
                             const QString pdk = a["pdk"].toString().isEmpty() ? QStringLiteral("sky130A") : a["pdk"].toString();
                             return QJsonValue(flow::runTtPipeline(a["project_dir"].toString(), pdk, a["tt_tools_dir"].toString(),
                                                                   a["harden"].toBool(), a["docker"].toBool(), dry, a["docker_image"].toString(), 600000,
                                                                   {a["tt_tools_dir"].toString(), a["python"].toString(), a["pdk_root"].toString(), a["programs"].toString()}).toJson());
                         },
                         true});
    session_.addCommand({"tt_export_workflow", "Writes a free .github/workflows/gds.yaml referencing TinyTapeout/tt-gds-action (Apache-2.0) so public repos run GDS and precheck at $0.",
                         cmd::object({{"project_dir", cmd::param("string", "project directory")}}, {
                             {"shuttle_tag", cmd::param("string", "tt-gds-action tag (default ttsky27a or ttihp26a)")},
                             {"pdk", cmd::param("string", "sky130A or ihp-sg13g2 (default sky130A)")},
                         }),
                         [](cmd::Context&, const QJsonObject& a) {
                             QString path, err;
                             if (!flow::writeTtGdsWorkflow(a["project_dir"].toString(), a["shuttle_tag"].toString(), a["pdk"].toString(), &path, &err))
                                 throw std::runtime_error(err.toStdString());
                             return QJsonValue(QJsonObject{{"ok", true}, {"path", path}, {"license", "Apache-2.0"}});
                         },
                         true});

    const QJsonObject kFloorRun = cmd::param("string", "an implementation run: <design>/run.N");
    session_.addCommand({"floorplan_view", "Opens a run's floorplan as a tab, to change and build again: macros to drag, the die to size (the GUI's command). Returns it, as flow_floorplan does.",
                         cmd::object({{"run", kFloorRun}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString run = a["run"].toString();
                             const cmd::Result known = session_.call("flow_floorplan", {{"run", run}});
                             if (!known.ok) throw std::runtime_error(known.error.toStdString());
                             auto& view = floorplanViews_[run];
                             if (!view) view = new FloorplanView(session_, run, this);
                             present(view);
                             return QJsonValue(view->plan());
                         },
                         true});
    session_.addCommand({"floorplan_view_change", "Moves or turns a macro in an open floorplan tab, sizes its die, or changes its power straps, as the mouse and the fields do; returns the floorplan as it stands and what keeps it from being built.",
                         cmd::object({{"run", kFloorRun}}, {{"instance", cmd::param("string", "a macro's instance")}, {"x_um", cmd::param("number", "its lower left corner")}, {"y_um", cmd::param("number", "its lower left corner")},
                                                            {"orient", cmd::param("string", "R0, R180, MX or MY")}, {"power_grid", cmd::param("object", "its power straps, as flow_run's power_grid")}, {"die_um", QJsonObject{{"type", "array"}, {"description", "width and height"}, {"items", QJsonObject{{"type", "number"}}}}}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const auto it = floorplanViews_.find(a["run"].toString());
                             if (it == floorplanViews_.end() || !it->second) throw std::runtime_error("no floorplan tab is open for " + a["run"].toString().toStdString() + " (floorplan_view)");
                             FloorplanView& v = *it->second;
                             if (const QJsonArray die = a["die_um"].toArray(); die.size() == 2) v.setDie(die[0].toDouble(), die[1].toDouble());
                             if (a.contains("power_grid")) v.setStraps(a["power_grid"].toObject());
                             if (a.contains("instance")) {
                                 QJsonObject now;
                                 for (const auto& m : v.plan()["macros"].toArray()) if (m.toObject()["instance"] == a["instance"]) now = m.toObject();
                                 if (now.isEmpty()) throw std::runtime_error("the floorplan has no macro " + a["instance"].toString().toStdString());
                                 v.move(a["instance"].toString(), a["x_um"].toDouble(now["x_um"].toDouble()), a["y_um"].toDouble(now["y_um"].toDouble()), a["orient"].toString());
                             }
                             QJsonObject out = v.plan();
                             out["problem"] = v.problem();
                             return QJsonValue(out);
                         },
                         true});

    // A design has one coverage tab, whichever of its tests is asked for
    const QJsonObject kRuns{{"type", "array"}, {"description", "test runs of one design that counted coverage, each <name>/run.N"}, {"items", QJsonObject{{"type", "string"}}}};
    const auto coverageOf = [this](const QJsonArray& runs) -> QPointer<CoverageView>& {
        const cmd::Result r = session_.call("test_coverage", {{"runs", runs}, {"limit", 0}});
        if (!r.ok) throw std::runtime_error(r.error.toStdString());
        QStringList files;
        for (const auto& f : r.value.toObject()["files"].toArray()) files << f.toString();
        return coverageViews_[files.join('\n')];
    };
    session_.addCommand({"coverage_view", "Opens what these tests exercise of their design's Verilog as a tab: how much by module, the source with how often each line ran, what never happened (the GUI's command). "
                                          "Returns its summary.",
                         cmd::object({{"runs", kRuns}}),
                         [this, coverageOf](cmd::Context&, const QJsonObject& a) {
                             auto& view = coverageOf(a["runs"].toArray());
                             QStringList runs;
                             for (const auto& r : a["runs"].toArray()) runs << r.toString();
                             if (view) view->setRuns(runs);
                             else view = new CoverageView(session_, runs, this);
                             present(view);
                             return QJsonValue(view->summary());
                         },
                         true});
    session_.addCommand({"coverage_view_show", "Shows a line of one of the design's files in an open coverage tab, as a click on what never happened does; returns the tab's file and line.",
                         cmd::object({{"runs", kRuns}, {"file", cmd::param("string", "one of the design's files")}, {"line", cmd::param("integer", "the line")}}),
                         [coverageOf](cmd::Context&, const QJsonObject& a) {
                             auto& view = coverageOf(a["runs"].toArray());
                             if (!view) throw std::runtime_error("no coverage tab is open for these tests (coverage_view)");
                             if (!view->showLine(a["file"].toString(), a["line"].toInt())) throw std::runtime_error("the design has no file " + a["file"].toString().toStdString());
                             return QJsonValue(QJsonObject{{"file", view->file()}, {"line", view->line()}});
                         },
                         true});

    session_.addCommand({"formal_view", "Opens a formal run as a tab: its properties and the waveform of what breaks them, or what differs (the GUI's command).",
                         cmd::object({{"run", cmd::param("string", "a formal run: <design>/properties.N or <design>/equivalence.N")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString run = a["run"].toString();
                             const cmd::Result known = session_.call("formal_result", {{"run", run}});
                             if (!known.ok) throw std::runtime_error(known.error.toStdString());
                             auto& view = formalViews_[run];
                             if (!view) view = new FormalView(session_, run, this);
                             view->refresh();
                             present(view);
                             return QJsonValue(view->verdict());
                         },
                         true});

    session_.addCommand({"flow_view", "Opens an implementation run as a tab (the GUI's command).", cmd::object({{"run", cmd::param("string", "a run: <design>/run.N")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString run = a["run"].toString();
                             const cmd::Result status = session_.call("flow_status", {{"run", run}});
                             if (!status.ok) throw std::runtime_error(status.error.toStdString());
                             auto& view = flowViews_[run];
                             if (!view) {
                                 view = new FlowRunView(session_, run, this);
                                 connect(view, &FlowRunView::stageRequested, this, [this](const QString& r, const QString& stage) {
                                     if (stage == "drc" || stage == "lvs" || stage == "synth") return;  // nothing laid out there
                                     if (stage == "finish") {
                                         session_.call("flow_open_layout", {{"run", r}});
                                         return;
                                     }
                                     const QJsonObject args{{"run", r}, {"stage", stage}};
                                     const cmd::Result layout = session_.call("flow_stage_layout", args);
                                     if (layout.ok) session_.call("editor_open", layout.value.toObject());
                                     else runLine("flow_stage_layout " + QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact)));
                                 });
                                 connect(view, &FlowRunView::patternsRequested, this, [this](const QString& r, const QString& faults) {
                                     const cmd::Result p = session_.call("dft_patterns", {{"run", r}, {"faults", faults}, {"wait", false}});
                                     if (p.ok) session_.call("dft_view", {{"run", p.value.toObject()["run"]}});
                                     else note(p.error, true);
                                 });
                                 connect(view, &FlowRunView::floorplanRequested, this, [this](const QString& r) {
                                     const cmd::Result f = session_.call("floorplan_view", {{"run", r}});
                                     if (!f.ok) note(f.error, true);
                                 });
                                 connect(view, &FlowRunView::shipRequested, this, [this](const QString& r) {
                                     const cmd::Result s = session_.call("ship_view", {{"run", r}});
                                     if (!s.ok) note(s.error, true);
                                 });
                                 connect(view, &FlowRunView::ecoRequested, this, [this](const QString& r) { changeLayout(r, {}); });
                                 connect(view, &FlowRunView::equivalenceRequested, this, [this](const QString& r) {
                                     const cmd::Result e = session_.call("formal_equivalence", {{"flow_run", r}, {"wait", false}});
                                     if (e.ok) session_.call("formal_view", {{"run", e.value.toObject()["run"]}});
                                     else note(e.error, true);
                                 });
                                 connect(view, &FlowRunView::signoffRequested, this, [this](const QString& r, bool timing) {
                                     session_.call(timing ? "timing_view" : "power_view", {{"run", r}});
                                 });
                                 connect(view, &FlowRunView::showMarkersRequested, this, [this](const QString& r, const QString& check) {
                                     const cmd::Result layout = session_.call("flow_open_layout", {{"run", r}});
                                     if (!layout.ok) return;
                                     QJsonObject a = layout.value.toObject();
                                     a["flow_run"] = r;
                                     a["check"] = check;
                                     session_.call("layout_view_markers", a);
                                 });
                                 connect(view, &FlowRunView::openLayoutRequested, this, [this](const QString& r) {
                                     const cmd::Result opened = session_.call("flow_open_layout", {{"run", r}});
                                     if (!opened.ok) runLine("flow_open_layout {\"run\": \"" + r + "\"}");
                                 });
                             }
                             present(view);
                             return QJsonValue(run);
                         },
                         true});
    session_.addCommand({"test_view", "Opens a test's run as a tab, with its waveforms (the GUI's command).", cmd::object({{"run", cmd::param("string", "a test's run: <name>/run.N")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString run = a["run"].toString();
                             const cmd::Result status = session_.call("test_status", {{"run", run}});
                             if (!status.ok) throw std::runtime_error(status.error.toStdString());
                             auto& view = testViews_[run];
                             if (!view) {
                                 view = new TestRunView(session_, run, this);
                                 connect(view, &TestRunView::opened, this, [this](const QString& r) { session_.call("test_view", {{"run", r}}); });
                             }
                             present(view);
                             return QJsonValue(run);
                         },
                         true});
    session_.addCommand({"flow_open_layout", "Imports a run's GDS if need be and opens its layout (the GUI's command); returns the library, cell and view.",
                         cmd::object({{"run", cmd::param("string", "a run: <design>/run.N")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const cmd::Result imported = session_.call("flow_import_layout", {{"run", a["run"]}});
                             if (!imported.ok) throw std::runtime_error(imported.error.toStdString());
                             const QJsonObject o = imported.value.toObject();
                             const cmd::Result opened = session_.call("editor_open", {{"library", o["library"]}, {"cell", o["cell"]}, {"view", o["view"]}});
                             if (!opened.ok) throw std::runtime_error(opened.error.toStdString());
                             return QJsonValue(o);
                         }});

    // The layout viewer's state, for a script
    const QJsonObject kLib = cmd::param("string", "library name"), kCell = cmd::param("string", "cell name"), kView = cmd::param("string", "the layout view");
    auto openLayout = [this](const QJsonObject& a) {
        const cmd::Result r = session_.call("editor_open", {{"library", a["library"]}, {"cell", a["cell"]}, {"view", a["view"]}});
        LayoutViewer* v = r.ok ? this->layout(a["library"].toString(), a["cell"].toString(), a["view"].toString()) : nullptr;
        if (!v) throw std::runtime_error(r.ok ? "not a layout view" : r.error.toStdString());
        return v;
    };
    session_.addCommand({"layout_view_layer", "Shows or hides a layer in a layout's viewer (opened if need be).",
                         cmd::object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"layer", cmd::param("integer", "layer number")},
                                      {"datatype", cmd::param("integer", "datatype number")}, {"visible", cmd::param("boolean", "shown or not")}}),
                         [openLayout](cmd::Context&, const QJsonObject& a) {
                             if (!openLayout(a)->setLayerVisible(a["layer"].toInt(), a["datatype"].toInt(), a["visible"].toBool()))
                                 throw std::runtime_error("the design has no shapes on that layer");
                             return QJsonValue(a["visible"]);
                         },
                         true});
    session_.addCommand({"layout_view_levels", "Sets how deep a layout's viewer draws shapes: 0 is the top cell, its instances as boxes.",
                         cmd::object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"levels", cmd::param("integer", "hierarchy levels")}}),
                         [openLayout](cmd::Context&, const QJsonObject& a) {
                             openLayout(a)->setLevels(a["levels"].toInt());
                             return QJsonValue(a["levels"]);
                         },
                         true});
    session_.addCommand({"layout_view_window", "Shows a window of a layout in its viewer, in microns (opened if need be).",
                         cmd::object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"x0", cmd::param("number", "left, microns")}, {"y0", cmd::param("number", "bottom, microns")},
                                      {"x1", cmd::param("number", "right, microns")}, {"y1", cmd::param("number", "top, microns")}}),
                         [openLayout](cmd::Context&, const QJsonObject& a) {
                             if (a["x1"].toDouble() <= a["x0"].toDouble() || a["y1"].toDouble() <= a["y0"].toDouble()) throw std::runtime_error("the window is empty");
                             openLayout(a)->zoomToMicrons(a["x0"].toDouble(), a["y0"].toDouble(), a["x1"].toDouble(), a["y1"].toDouble());
                             return QJsonValue(true);
                         },
                         true});
    session_.addCommand({"layout_view_markers", "Shows what a check found in a layout's viewer (opened if need be): the run of verify_drc or verify_lvs, or flow_run for an "
                                                "implementation's, with check drc (default) or lvs. An LVS's markers name what differs. Returns how many landed.",
                         cmd::object({{"library", kLib}, {"cell", kCell}, {"view", kView}}, {{"run", cmd::param("string", "a verification run")}, {"flow_run", cmd::param("string", "an implementation run")},
                                                                                         {"check", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"drc", "lvs"}}, {"description", "for flow_run: which check's (default drc)"}}}}),
                         [this, openLayout](cmd::Context&, const QJsonObject& a) {
                             QJsonObject which;
                             if (a.contains("run")) which["run"] = a["run"];
                             if (a.contains("flow_run")) which["flow_run"] = a["flow_run"];
                             if (a.contains("check")) which["check"] = a["check"];
                             const cmd::Result markers = session_.call("verify_markers", which);
                             if (!markers.ok) throw std::runtime_error(markers.error.toStdString());
                             return QJsonValue(openLayout(a)->setMarkers(markers.value.toObject()));
                         },
                         true});
    session_.addCommand({"layout_view_marker", "Shows one marker of a layout's viewer: zooms to it and marks it.",
                         cmd::object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"index", cmd::param("integer", "which, from 0")}}),
                         [openLayout](cmd::Context&, const QJsonObject& a) {
                             auto* viewer = openLayout(a);
                             const QRectF w = viewer->markerWindow(a["index"].toInt());
                             if (w.isEmpty()) throw std::runtime_error("no such marker");
                             viewer->showMarker(a["index"].toInt());
                             return QJsonValue(a["index"]);
                         },
                         true});
    session_.addCommand({"layout_view_select", "Selects the smallest visible shape at a point of a layout's viewer; returns its layer, master and size.",
                         cmd::object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"x", cmd::param("number", "x, database units")}, {"y", cmd::param("number", "y, database units")}}),
                         [openLayout](cmd::Context&, const QJsonObject& a) {
                             const QJsonObject s = openLayout(a)->selectAtDbu(a["x"].toDouble(), a["y"].toDouble());
                             if (s.isEmpty()) throw std::runtime_error("no visible shape there");
                             return QJsonValue(s);
                         },
                         true});

    QMenu* file = menuBar()->addMenu("&File");
    file->addAction("&Quit", QKeySequence::Quit, qApp, &QApplication::quit);
    QMenu* tools = menuBar()->addMenu("&Tools");
    tools->addAction("&Library Manager", QKeySequence("Ctrl+L"), this, [this] {
        libraryManager()->show();
        libraryManager()->raise();
    });
    bindActions(this, {{"Quit", "ui_quit"}, {"Library Manager", "ui_library_manager"}});
    resize(820, 420);
}

LibraryManager* Ciw::libraryManager() {
    if (!libraryManager_) libraryManager_ = new LibraryManager(session_, this);
    return libraryManager_;
}

void Ciw::append(const QString& html) { log_->appendHtml(html); }

void Ciw::present(QWidget* tool) {
    if (host_) {
        host_(tool);
        return;
    }
    tool->show();
    tool->raise();
}

void Ciw::note(const QString& text, bool bad) { append("<span style='color:" + QString(bad ? "#c0392b" : "#2e8b57") + "'>● " + text.toHtmlEscaped() + "</span>"); }

QString Ciw::logText() const { return log_->toPlainText(); }

void Ciw::setJournal(CommandJournal* journal) { journal_ = journal; }

void Ciw::setEchoFormat(EchoFormat format) {
    if (echoFormat_ == format) return;
    echoFormat_ = format;
    if (formatBox_) {
        const int idx = formatBox_->findData(static_cast<int>(echoFormat_));
        if (idx >= 0) {
            const QSignalBlocker blocker(formatBox_);
            formatBox_->setCurrentIndex(idx);
        }
    }
    emit echoFormatChanged(echoFormat_);
}

void Ciw::setRecordUiActions(bool enabled) {
    if (recordUiActions_ == enabled) return;
    recordUiActions_ = enabled;
    if (recordUiBox_) {
        const QSignalBlocker blocker(recordUiBox_);
        recordUiBox_->setChecked(recordUiActions_);
    }
    emit recordUiActionsChanged(recordUiActions_);
}

QList<JournalEntry> Ciw::scriptEntries() const {
    if (journal_) {
        const std::vector<JournalEntry> snap = journal_->entries(true);
        return QList<JournalEntry>(snap.begin(), snap.end());
    }
    return localEntries_;
}

QString Ciw::exportScript(EchoFormat format, bool includeReadOnly, QString* error) const {
    return exportJournalScript(scriptEntries(), format, includeReadOnly, error);
}

QString Ciw::exportScript(QString* error) const {
    return exportScript(echoFormat_, recordUiActions_, error);
}

bool Ciw::copyScript(EchoFormat format, bool includeReadOnly, QString* error) const {
    QString exportErr;
    const QString text = exportScript(format, includeReadOnly, &exportErr);
    if (!exportErr.isEmpty()) {
        if (error) *error = exportErr;
        return false;
    }
    if (text.isEmpty()) {
        if (error) *error = "no commands recorded yet";
        return false;
    }
    QClipboard* clipboard = QGuiApplication::clipboard();
    if (!clipboard) {
        if (error) *error = "clipboard is unavailable";
        return false;
    }
    clipboard->setText(text);
    return true;
}

bool Ciw::saveScript(const QString& path, EchoFormat format, bool includeReadOnly, QString* error) {
    QString exportErr;
    const QString text = exportScript(format, includeReadOnly, &exportErr);
    if (!exportErr.isEmpty()) {
        if (error) *error = exportErr;
        return false;
    }
    return writeScriptFile(path, text, error);
}

ViewEditor* Ciw::editor(const QString& lib, const QString& cell, const QString& view) const {
    const auto it = editors_.find(lib + "/" + cell + "/" + view);
    return it == editors_.end() ? nullptr : qobject_cast<ViewEditor*>(it->second.data());
}

WaveformViewer* Ciw::openViewer(cmd::Context& c, const QString& run) {
    const QString dir = QString::fromStdString(cmd::runDirectory(c, run.toStdString()));
    WaveformViewer* v = viewer(dir);
    if (!v) {
        v = new WaveformViewer(session_, dir, this);
        viewers_.push_back(v);
    }
    present(v);
    return v;
}

std::vector<WaveformViewer*> Ciw::viewers() const {
    std::vector<WaveformViewer*> out;
    for (const auto& v : viewers_) if (v) out.push_back(v);
    return out;
}

WaveformViewer* Ciw::viewer(const QString& run) const {
    for (const auto& v : viewers_) if (v && v->run() == run) return v;
    return nullptr;
}

AdeExplorer* Ciw::explorer(const QString& lib, const QString& cell, const QString& view) const {
    const auto it = editors_.find(lib + "/" + cell + "/" + view);
    return it == editors_.end() ? nullptr : qobject_cast<AdeExplorer*>(it->second.data());
}

RtlEditor* Ciw::rtlEditor(const QString& file, const QString& design) {
    auto& view = rtlEditors_[file];
    if (!view) {
        view = new RtlEditor(session_, file, design, this);
        // From source to GDS: the design's record says how
        connect(view, &RtlEditor::implementRequested, this, [this](const QString& name) {
            const cmd::Result d = session_.call("rtl_design_get", {{"design", name}});
            if (!d.ok) return;
            const QJsonObject o = d.value.toObject();
            QJsonObject args{{"design", name}, {"verilog", o["verilog"]}, {"top", o["top"]}, {"platform", o["platform"]}, {"clock_period_ns", o["clock_period_ns"]}, {"clock_port", o["clock_port"]}, {"wait", false}};
            if (o.contains("core_utilization")) args["core_utilization"] = o["core_utilization"];
            const cmd::Result run = session_.call("flow_run", args);
            if (run.ok) session_.call("flow_view", {{"run", run.value.toObject()["run"]}});
            else runLine("flow_run " + QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact)));
        });
        connect(view, &RtlEditor::proveRequested, this, [this, view = view.data()](const QString& name) {
            const cmd::Result run = session_.call("formal_prove", {{"design", name}, {"wait", false}});
            if (run.ok) session_.call("formal_view", {{"run", run.value.toObject()["run"]}});
            else view->say(run.error);
        });
        connect(view, &RtlEditor::simulateRequested, this, [this](const QString& name) {
            const cmd::Result d = session_.call("rtl_design_get", {{"design", name}});
            if (!d.ok) return;
            const QJsonObject o = d.value.toObject();
            if (o["testbenches"].toArray().isEmpty()) return;
            const QString bench = o["testbenches"].toArray()[0].toString();
            const cmd::Result run = session_.call("test_run", {{"name", name + "_rtl"}, {"testbench", o["testbenches"]}, {"top", QFileInfo(bench).baseName()}, {"level", "rtl"}, {"verilog", o["verilog"]}, {"wait", false}});
            if (run.ok) session_.call("test_view", {{"run", run.value.toObject()["run"]}});
        });
    }
    present(view);
    return view;
}

void Ciw::changeLayout(const QString& run, const QJsonObject& change) {
    QJsonObject prefill = change;
    prefill["run"] = run, prefill["wait"] = false;  // in the background: its tab follows it
    CommandForm form(*session_.registry().find("flow_eco"), prefill, this);
    if (form.exec() != QDialog::Accepted) return;
    QJsonObject args;
    QString error;
    if (!form.arguments(&args, &error)) return note(error, true);
    const cmd::Result r = session_.call("flow_eco", args);
    if (r.ok) session_.call("flow_view", {{"run", r.value.toObject()["run"]}});
    else note(r.error, true);
}

SignoffView* Ciw::signoffView(const QString& run, SignoffView::Kind kind) {
    auto& view = signoffViews_[run + (kind == SignoffView::Kind::Timing ? "/timing" : "/power")];
    if (!view) {
        view = new SignoffView(session_, run, kind, this);
        connect(view, &SignoffView::changeRequested, this, &Ciw::changeLayout);
    }
    present(view);
    return view;
}

TestRunView* Ciw::testView(const QString& run) const {
    const auto it = testViews_.find(run);
    return it == testViews_.end() ? nullptr : it->second.data();
}

FlowRunView* Ciw::flowView(const QString& run) const {
    const auto it = flowViews_.find(run);
    return it == flowViews_.end() ? nullptr : it->second.data();
}

NetlistView* Ciw::netlistView(const QString& lib, const QString& cell, const QString& view) const {
    const auto it = editors_.find(lib + "/" + cell + "/" + view);
    return it == editors_.end() ? nullptr : qobject_cast<NetlistView*>(it->second.data());
}

Verifier* Ciw::verifier(const QString& lib, const QString& cell, const QString& view) const {
    const auto it = editors_.find(lib + "/" + cell + "/" + view);
    return it == editors_.end() ? nullptr : qobject_cast<Verifier*>(it->second.data());
}

LayoutViewer* Ciw::layout(const QString& lib, const QString& cell, const QString& view) const {
    const auto it = editors_.find(lib + "/" + cell + "/" + view);
    return it == editors_.end() ? nullptr : qobject_cast<LayoutViewer*>(it->second.data());
}

void Ciw::refreshCompleter() {
    if (!completerModel_) return;
    QStringList names;
    for (const cmd::Command* c : session_.registry().commands()) names << c->name;
    names.sort(Qt::CaseInsensitive);
    if (completerModel_->stringList() != names) completerModel_->setStringList(names);
}

bool Ciw::eventFilter(QObject* obj, QEvent* event) {
    if (obj == input_) {
        if (event->type() == QEvent::FocusIn) {
            refreshCompleter();
        } else if (event->type() == QEvent::KeyPress) {
            auto* ke = static_cast<QKeyEvent*>(event);
            if ((ke->key() == Qt::Key_Up || ke->key() == Qt::Key_Down) && !history_.isEmpty()) {
                if (ke->key() == Qt::Key_Up) {
                    if (historyIndex_ < 0) {
                        historyDraft_ = input_->text();
                        historyIndex_ = history_.size() - 1;
                    } else if (historyIndex_ > 0) {
                        --historyIndex_;
                    }
                    input_->setText(history_[historyIndex_]);
                    return true;
                }
                if (historyIndex_ >= 0) {
                    if (historyIndex_ + 1 < history_.size()) {
                        ++historyIndex_;
                        input_->setText(history_[historyIndex_]);
                    } else {
                        historyIndex_ = -1;
                        input_->setText(historyDraft_);
                    }
                    return true;
                }
            }
        }
    }
    return QMainWindow::eventFilter(obj, event);
}

bool Ciw::runLine(const QString& line) {
    const QString t = line.trimmed();
    if (t.isEmpty()) return false;
    const int brace = t.indexOf('{');
    const QString name = (brace < 0 ? t : t.left(brace)).trimmed();
    QJsonObject args;
    if (brace >= 0) {
        QJsonParseError e;
        const QJsonDocument d = QJsonDocument::fromJson(t.mid(brace).toUtf8(), &e);
        if (e.error != QJsonParseError::NoError || !d.isObject()) {
            append("<span style='color:#c0392b'>✗ the arguments are not a JSON object: " + e.errorString().toHtmlEscaped() + "</span>");
            return false;
        }
        args = d.object();
    }
    typed_ = true;
    const bool ok = session_.call(name, args).ok;
    typed_ = false;
    return ok;
}

}  // namespace app
