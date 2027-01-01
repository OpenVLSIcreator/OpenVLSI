// The app's session for a page (web/core-worker.js): the desktop's commands, checks and results as calls that take and return JSON text, and what its
// schematic and layout editors draw, from the same code (app/scene, layout/flatten).
#include "acutesim_engine/engine_api/engine_callbacks.h"
#include "app/scene.h"
#include "app/session.h"
#include "layout/flatten.h"
#include "web/core/window.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>

#include <emscripten/emscripten.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <atomic>
#include <future>
#include <thread>
#include <vector>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>

#ifdef OPENVLSI_WEB_MODELS
extern "C" const char* ov_model_files();
#endif

namespace {
std::unique_ptr<app::Session> session;
std::map<QString, app::Scene> scenes;       // "library/cell/view": what each open editor draws
std::map<QString, layout::Flat> layouts;

// Valid until the next call: the page copies it at once
const char* reply(const QJsonObject& o) {
    static std::string text;
    text = QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString();
    return text.c_str();
}
const char* failed(const QString& why) { return reply({{"ok", false}, {"error", why}}); }

template <class F>
const char* guarded(F f) {
    if (!session) return failed("no workspace is open");
    try {
        return reply({{"ok", true}, {"value", f()}});
    } catch (const std::exception& e) {
        return failed(QString::fromStdString(e.what()));
    }
}

QString keyOf(const char* lib, const char* cell, const char* view) { return QString::fromUtf8(lib) + "/" + cell + "/" + view; }

QJsonObject drawn(const app::Display& g, size_t firstDot = 0) {  // flat lists: [x0, y0, x1, y1, role, ...], [x, y, half, role, ...]
    QJsonArray segs, dots, texts;
    for (const auto& s : g.segs) segs << s.a.x() << s.a.y() << s.b.x() << s.b.y() << (int)s.role;
    for (size_t k = firstDot; k < g.dots.size(); ++k) dots << g.dots[k].at.x() << g.dots[k].at.y() << g.dots[k].half << (int)g.dots[k].role;
    for (const auto& t : g.texts) texts << QJsonArray{t.at.x(), t.at.y(), t.text, t.justify, (int)t.role};
    return {{"segs", segs}, {"dots", dots}, {"texts", texts}};
}
QJsonArray boxOf(const QRectF& b) { return {b.left(), b.top(), b.right(), b.bottom()}; }
QJsonObject itemOf(const app::Item& i) {
    QJsonObject o = drawn(i.geometry);
    o["kind"] = i.kind, o["key"] = i.key, o["box"] = boxOf(i.box);
    return o;
}
}  // namespace

extern "C" {

// A run's record names the process that builds it, and one that is gone was interrupted: each start of the engine is a process of its own
// (made when first asked for, which is before any constructor here has run: the C library numbers its threads by it, and with 0 for the first of them its lock on
// thread-local keys is never free again, so that no std::thread gets past its start)
pid_t getpid() {
    static pid_t self;
    if (!self) self = 2 + (pid_t)(emscripten_random() * 1e9f);
    return self;
}
int kill(pid_t of, int) { return of == getpid() ? 0 : (errno = ESRCH, -1); }

// Threads come from a pool made as the page loads (PTHREAD_POOL_SIZE in CMakeLists.txt). What asks how many cores there are, to start that many, hears of no more
// than it is enough for: 7 of its 24 are TreeSPICE's own, and every user of this number leaves it two
int __real_emscripten_num_logical_cores();
int __wrap_emscripten_num_logical_cores() { return std::min(12, __real_emscripten_num_logical_cores()); }

// Threads of the C++ library start, run and end (web/core/check.mjs), many more in one call than the module has (threads.cpp): how many of 1000 did
EMSCRIPTEN_KEEPALIVE int ov_threads() {
    std::atomic<int> ran{0};
    for (int round = 0; round < 100; ++round) {
        std::vector<std::thread> all;
        for (int k = 0; k < 5; ++k) all.emplace_back([&] { thread_local int mine = 1; ran += mine; });
        std::vector<std::future<void>> more;
        for (int k = 0; k < 5; ++k) more.push_back(std::async(std::launch::async, [&] { ++ran; }));
        for (auto& t : all) t.join();
    }
    return ran;
}

// Opens the workspace file, made when it is not there
EMSCRIPTEN_KEEPALIVE const char* ov_open(const char* file) {
    namespace fs = std::filesystem;
    try {
        scenes.clear(), layouts.clear();
        closeWindow();
        session.reset();
        // no application object lives here, which Qt remarks on each time a path beside the program is asked for
        qInstallMessageHandler([](QtMsgType, const QMessageLogContext&, const QString& said) {
            if (!said.startsWith("QCoreApplication::applicationDirPath") && !said.contains("Timers can only be used")) std::fprintf(stderr, "%s\n", said.toUtf8().constData());
        });
        const fs::path at(file);
        fs::create_directories(at.parent_path());
        // where the session looks for the simulator; flow/subprocess_web.cpp runs the one in the module
        std::ofstream(QCoreApplication::applicationDirPath().toStdString() + "/treespice") << "in the module\n";
#ifdef OPENVLSI_WEB_MODELS
        // The compiled transistor models are in the module; a file for each is what a path to one finds
        fs::create_directories("/osdi");
        std::istringstream models(ov_model_files());
        for (std::string f; models >> f;) std::ofstream("/osdi/" + f) << "in the module\n";
        setenv("TREESPICE_OSDI_PATH", "/osdi", 1);
#endif
        setenv("OPENVLSI_KIT_MODELS", "/packs", 1);  // the processes' own model files, which the page puts there
        setenv("ORFS_FLOW_HOME", "/flow", 1);        // and their rule decks, in platforms/<kit>
        setenv("KLAYOUT_CMD", "/tools/klayout", 1);  // these are there once the page has them (flow/subprocess_web.cpp)
        setenv("IVERILOG_EXE", "/tools/iverilog", 1);
        setenv("VVP_EXE", "/tools/vvp", 1);
        setenv("MAKE_EXE", "/tools/gmake", 1);  // (web/openroad/flow.js)
        setenv("YOSYS_EXE", "/tools/yosys", 1);
        setenv("OPENROAD_EXE", "/tools/openroad", 1);
        // how far each lesson has gone is a file of the project's
        QCoreApplication::setOrganizationName("OpenVLSI");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QString::fromStdString((at.parent_path() / ".settings").string()));
        session = std::make_unique<app::Session>(QString::fromStdString(at.string()));
        openWindow(*session);
        QJsonObject kits;  // the libraries that are a process kit's, and whose: their models are the page's to fetch
        for (const auto& name : session->workspace().libraries()) {
            try {
                if (const auto kit = session->workspace().library(name).libraryProp("kit")) kits[QString::fromStdString(name)] = QJsonDocument::fromJson("[" + QByteArray::fromStdString(*kit) + "]").array().at(0);
            } catch (const std::exception&) {}  // a library that does not open says so when it is asked for
        }
        return reply({{"ok", true}, {"value", kits}});
    } catch (const std::exception& e) {
        return failed(QString::fromStdString(e.what()));
    }
}

// Every command: [{name, description, params, readOnly}]
EMSCRIPTEN_KEEPALIVE const char* ov_commands() {
    return guarded([] {
        QJsonArray all;
        for (const cmd::Command* c : session->registry().commands()) all.append(QJsonObject{{"name", c->name}, {"description", c->description}, {"params", c->params}, {"readOnly", c->readOnly}});
        return QJsonValue(all);
    });
}

// Where the page sets a 1 to stop the simulations of the call that runs: it cannot ask, as the engine's thread is busy. The next call clears it
EMSCRIPTEN_KEEPALIVE void* ov_stop() {
    static_assert(sizeof(std::atomic<bool>) == 1);
    return &acutesim::stopAll();
}

// Runs a command on a JSON object of arguments
EMSCRIPTEN_KEEPALIVE const char* ov_call(const char* name, const char* args) {
    acutesim::stopAll() = false;
    if (!session) return failed("no workspace is open");
    QJsonParseError bad;
    const QJsonDocument doc = QJsonDocument::fromJson(args, &bad);
    if (bad.error != QJsonParseError::NoError || !doc.isObject()) return failed("the arguments are not a JSON object: " + bad.errorString());
    const cmd::Result r = session->call(QString::fromUtf8(name), doc.object());
    return r.ok ? reply({{"ok", true}, {"value", r.value}}) : failed(r.error);
}

// What the page shows: {tabs: [title], plots: [{run, traces: [{expression}]}]}
EMSCRIPTEN_KEEPALIVE const char* ov_window(const char* now) {
    windowIs(QJsonDocument::fromJson(now).object());
    return reply({{"ok", true}, {"value", true}});
}

// What a schematic or symbol view draws, object by object: {type, bounds, items: [{kind, key, box, segs, dots, texts}], junctions, pins}
EMSCRIPTEN_KEEPALIVE const char* ov_scene(const char* lib, const char* cell, const char* view) {
    return guarded([&] {
        app::Scene& s = scenes[keyOf(lib, cell, view)];
        if (const QString why = s.load(*session, lib, cell, view); !why.isEmpty()) throw std::runtime_error(why.toStdString());
        QJsonArray items;
        size_t dots = 0;
        for (const auto& i : s.items()) items.append(itemOf(i)), dots += i.geometry.dots.size();
        app::Display all;
        s.draw(all, {});
        QJsonArray pins;
        for (const QPointF p : s.pins()) pins << p.x() << p.y();
        return QJsonValue(QJsonObject{{"type", s.type()}, {"pins", pins}, {"bounds", boxOf(s.bounds())}, {"items", items}, {"junctions", drawn(all, dots)["dots"]}});
    });
}

// The object under a point within a tolerance (-1: none), and whether a wire ends there: {item, connects}
EMSCRIPTEN_KEEPALIVE const char* ov_hit(const char* lib, const char* cell, const char* view, double x, double y, double tolerance) {
    return guarded([&] {
        const app::Scene& s = scenes[keyOf(lib, cell, view)];
        return QJsonValue(QJsonObject{{"item", s.hit({x, y}, tolerance)}, {"connects", s.connects({x, y})}});
    });
}

// A master's symbol as it would be placed: an item
EMSCRIPTEN_KEEPALIVE const char* ov_placed(const char* lib, const char* cell, const char* view, double x, double y, const char* orient) {
    return guarded([&] {
        app::Scene s;
        return QJsonValue(itemOf(s.placed(*session, lib, cell, view, {x, y}, orient, "")));
    });
}

// A layout through its hierarchy, as the desktop's viewer tessellates it. Coordinates are floats about an origin; tri and line are addresses of
// x, y pairs in the module's memory, good until this layout is asked for again: copy them. shapes: x0 y0 x1 y1, then layer and object as numbers
EMSCRIPTEN_KEEPALIVE const char* ov_layout(const char* lib, const char* cell, const char* view, int levels) {
    return guarded([&] {
        layout::Flat& f = layouts[keyOf(lib, cell, view)];
        f = layout::Hierarchy(session->workspace(), lib, cell, view).flatten(levels < 0 ? 1 << 30 : levels);
        const auto at = [](const std::vector<float>& v) { return (double)reinterpret_cast<uintptr_t>(v.data()); };
        QJsonArray layers, labels;
        for (const auto& l : f.layers)
            layers.append(QJsonObject{{"layer", l.key.first}, {"datatype", l.key.second}, {"shapes", (qint64)l.shapes}, {"tri", at(l.tri)}, {"triFloats", (qint64)l.tri.size()},
                                      {"line", at(l.line)}, {"lineFloats", (qint64)l.line.size()}});
        for (const auto& t : f.labels) labels.append(QJsonArray{t.x, t.y, (int)t.layer, QString::fromStdString(t.text)});
        return QJsonValue(QJsonObject{{"origin", QJsonArray{f.originX, f.originY}}, {"box", f.box.empty() ? QJsonArray() : QJsonArray{f.box.x0, f.box.y0, f.box.x1, f.box.y1}},
                                      {"layers", layers}, {"labels", labels}, {"shapes", (qint64)f.shapes.size()}, {"instances", (qint64)f.instances},
                                      {"unit_m", layout::unitOf(session->workspace().library(lib), cell, view)}});
    });
}

// The shapes under a point (database units), smallest first, up to 32: [{box, layer, datatype, object, cell}]
EMSCRIPTEN_KEEPALIVE const char* ov_layout_hit(const char* lib, const char* cell, const char* view, double x, double y, double tolerance) {
    return guarded([&] {
        const layout::Flat& f = layouts[keyOf(lib, cell, view)];
        const double px = x - f.originX, py = y - f.originY;
        std::multimap<double, const layout::FlatShape*> under;
        for (const auto& s : f.shapes)
            if (px >= s.x0 - tolerance && px <= s.x1 + tolerance && py >= s.y0 - tolerance && py <= s.y1 + tolerance) under.emplace(double(s.x1 - s.x0) * (s.y1 - s.y0), &s);
        QJsonArray out;
        for (const auto& [area, s] : under) {
            if (out.size() == 32) break;
            const auto& key = f.layers[s->layer].key;
            out.append(QJsonObject{{"box", QJsonArray{s->x0 + f.originX, s->y0 + f.originY, s->x1 + f.originX, s->y1 + f.originY}}, {"layer", key.first}, {"datatype", key.second},
                                   {"object", (qint64)s->object}, {"cell", QString::fromStdString(f.masters[s->master])}});
        }
        return QJsonValue(out);
    });
}
}
