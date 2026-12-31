// test_layout_edit: layout editing, offscreen. Every tool in the viewer ends in a command; commands refuse what they must;
// generators keep their rules by arithmetic (the PDK's own decks are tools/m3_gate.py's); connectivity tracks the wiring.
#include "app/ciw.h"
#include "app/layout_viewer.h"
#include "app/property_panel.h"
#include "app/shell.h"
#include "app/tool_options.h"
#include "layout/connectivity.h"
#include "layout/flatten.h"
#include "layout/pcell.h"
#include "layout/region.h"
#include "sch/schematic.h"

#include <QAction>
#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QTreeWidget>

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <random>
#include <set>
#include <string>
#include <unistd.h>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

using layout::Rect;

static Rect boxOf(const oadb::LayoutShape& s) {
    Rect r{INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN};
    for (const auto& p : s.points) {
        r.x0 = std::min(r.x0, p.x);
        r.y0 = std::min(r.y0, p.y);
        r.x1 = std::max(r.x1, p.x);
        r.y1 = std::max(r.y1, p.y);
    }
    return r;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    QApplication::setOrganizationName("OpenVLSI-test");
    QSettings().clear();
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("layout edit " + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);

    {   // Areas, against a count of every square of a small board
        constexpr int N = 24, M = 6;  // the board, and the room around it for what grows
        using Board = std::array<std::array<bool, N + 2 * M>, N + 2 * M>;
        const auto draw = [](const layout::Region& r, bool* overlap) {
            Board b{};
            for (const Rect& q : r)
                for (int64_t y = q.y0; y < q.y1; ++y)
                    for (int64_t x = q.x0; x < q.x1; ++x) {
                        if (overlap && b[y + M][x + M]) *overlap = true;
                        b[y + M][x + M] = true;
                    }
            return b;
        };
        std::mt19937 any(7);
        const auto some = [&](int most) {
            layout::Region r;
            for (int k = any() % (most + 1); k > 0; --k) {
                const int x = any() % (N - 1), y = any() % (N - 1);
                r.push_back({x, y, x + 1 + (int)(any() % std::min(7, N - x - 1 ? N - x - 1 : 1)), y + 1 + (int)(any() % std::min(7, N - y - 1 ? N - y - 1 : 1))});
            }
            return r;
        };
        int wrong = 0, holes = 0, polygons = 0;
        for (int round = 0; round < 3000; ++round) {
            const layout::Region a = some(24), b = some(10);
            const Board ba = draw(a, nullptr), bb = draw(b, nullptr);
            for (const layout::Op op : {layout::Op::And, layout::Op::Or, layout::Op::Not, layout::Op::Xor}) {
                Board want{};
                for (size_t y = 0; y < want.size(); ++y)
                    for (size_t x = 0; x < want.size(); ++x)
                        want[y][x] = op == layout::Op::And ? ba[y][x] && bb[y][x] : op == layout::Op::Or ? ba[y][x] || bb[y][x] : op == layout::Op::Not ? ba[y][x] && !bb[y][x] : ba[y][x] != bb[y][x];
                bool overlap = false;
                const layout::Region got = layout::combine(a, b, op);
                wrong += draw(got, &overlap) != want || overlap;
                // Drawn as polygons and read again: the same area, none of it twice, no polygon that passes a point twice
                layout::Region back;
                for (const auto& s : layout::shapesOf(got, {1, 0})) {
                    std::set<std::pair<int64_t, int64_t>> seen;
                    for (size_t k = 0; k + 1 < s.points.size(); ++k) wrong += !seen.insert({s.points[k].x, s.points[k].y}).second;
                    std::vector<double> tri;
                    wrong += !layout::triangulate(s.points, tri);
                    const auto r = layout::regionOf(s);
                    if (!r) { ++wrong; continue; }
                    polygons += s.points.size() > 5;
                    back.insert(back.end(), r->begin(), r->end());
                }
                overlap = false;
                wrong += draw(back, &overlap) != want || overlap;
            }
            const layout::Region whole = layout::combine(a, {}, layout::Op::Or);
            for (const int by : {-2, -1, 0, 1, 3}) {
                Board want{};
                const int d = std::abs(by), size = N + 2 * M;
                for (int y = 0; y < size; ++y)
                    for (int x = 0; x < size; ++x) {
                        bool every = true, one = false;
                        for (int v = y - d; v <= y + d; ++v)
                            for (int u = x - d; u <= x + d; ++u) {
                                const bool in = v >= 0 && u >= 0 && v < size && u < size && ba[v][u];
                                every = every && in, one = one || in;
                            }
                        want[y][x] = by < 0 ? every : one;
                    }
                wrong += draw(layout::sized(whole, by), nullptr) != want;
            }
            holes += layout::shapesOf(whole, {1, 0}).size() > 1;
        }
        check(wrong == 0 && polygons > 10000 && holes > 100, "3000 random pairs of areas joined, cut, grown, shrunk and drawn again: " + std::to_string(wrong) + " wrong, " + std::to_string(polygons) + " polygons");
        const auto ring = layout::shapesOf(layout::combine({{0, 0, 100, 100}}, {{40, 40, 60, 60}}, layout::Op::Not), {1, 0});
        check(ring.size() == 2, "a frame is two shapes: GDS has no holes");
        oadb::LayoutShape bend;
        bend.kind = "path", bend.width = 200, bend.points = {{0, 0}, {1000, 0}, {1000, 1000}};
        const auto area = [](const layout::Region& r) { double a = 0; for (const Rect& b : r) a += double(b.x1 - b.x0) * double(b.y1 - b.y0); return a; };
        check(layout::regionOf(bend) && area(*layout::regionOf(bend)) == 200 * 1100 + 200 * 900, "a bent path's area, its corner whole and once");
        bend.width = 201;
        const bool odd = layout::regionOf(bend).has_value();
        bend.width = 200, bend.points[2] = {2000, 1000};
        check(!odd && !layout::regionOf(bend), "a slanted path, or one whose sides lie between two units, is none");
    }
    {   // Units about one centre: the order reads the same from both ends, each device has its count, and the many are spread between the few
        bool balanced = true;
        for (const auto& count : std::vector<std::vector<int>>{{2, 2}, {1, 2}, {1, 2, 2}, {4, 1, 6}, {2, 8, 4, 12}}) {
            const std::vector<int> order = layout::commonCentroid(count);
            std::vector<int> have(count.size(), 0), back(order.rbegin(), order.rend());
            for (const int d : order) ++have[(size_t)d];
            balanced = balanced && have == count && back == order;
        }
        check(balanced && layout::commonCentroid({2, 2}) == std::vector<int>{0, 1, 1, 0} && layout::commonCentroid({1, 2}) == std::vector<int>{1, 0, 1} && layout::commonCentroid({2, 4}) == std::vector<int>{1, 0, 1, 1, 0, 1},
              "commonCentroid: A B B A, B A B, B A B B A B, and mixes of four");
        int refused = 0;
        for (const auto& bad : std::vector<std::vector<int>>{{1, 1}, {3, 2, 1}, {0, 2}})
            try { layout::commonCentroid(bad); } catch (const std::invalid_argument&) { ++refused; }
        check(refused == 3, "two devices that each need the middle, or one of no units, are refused");
    }
    {   // Generators, by arithmetic on what they drew
        const layout::Tech& t = *layout::findTech("sg13g2");
        for (const auto& [w, l, ng] : {std::tuple{300, 130, 1}, {1000, 130, 1}, {4000, 200, 4}}) {
            const layout::Generated g = layout::mosCell(t, layout::transistorOf(t, "pmos"), w, l, ng);
            int64_t activ = 0, gates = 0, cont = 0;
            bool onGrid = true;
            for (const auto& s : g.shapes) {
                const Rect r = boxOf(s);
                if (s.layer == 1) activ = r.y1 - r.y0;
                if (s.layer == 5 && r.x1 - r.x0 == l) ++gates;
                if (s.layer == 6) ++cont;
                for (const auto& p : s.points) onGrid = onGrid && p.x % t.grid == 0 && p.y % t.grid == 0;
            }
            check(onGrid && activ == w / ng && gates == ng && cont > 0 && g.terminals.count("D") && g.terminals.count("G") && g.terminals.count("S"),
                  "a transistor draws its fingers and declares its terminals: w=" + std::to_string(w) + " ng=" + std::to_string(ng));
        }
        const auto via = layout::viaShapes(t, 0, 1000, 1000);
        check(via.size() == 3 && via[0].layer == 19 && boxOf(via[0]).x1 - boxOf(via[0]).x0 == 190, "a via is a cut and its two metals");
    }

    {
        app::Theme::apply(qapp, app::Theme::Mode::Dark);
        app::Session session(QString::fromStdString((dir / "openvlsi.libs").string()));
        app::Shell shell(session);
        const auto call = [&](const QString& c, QJsonObject a = {}) { return session.call(c, a); };
        check(call("library_create", {{"library", "edit"}, {"path", QString::fromStdString((dir / "edit.oalib").string())}}).ok, "library_create");
        check(call("cell_create", {{"library", "edit"}, {"cell", "top"}}).ok, "cell_create");
        check(call("view_create", {{"library", "edit"}, {"cell", "top"}, {"view", "layout"}, {"type", "layout"}}).ok, "view_create");
        const QJsonObject where{{"library", "edit"}, {"cell", "top"}, {"view", "layout"}};
        const auto with = [&](QJsonObject a) {
            for (auto it = where.begin(); it != where.end(); ++it) a[it.key()] = it.value();
            return a;
        };
        const auto rect = QJsonArray{QJsonArray{0, 0}, QJsonArray{100, 100}};

        // A MIM capacitor's plates are two nets, in a process that has a cut of its own for its contacts and in one that uses a via's layer; and a via beside it joins
        for (const char* process : {"sg13g2", "sky130"}) {
            const layout::Tech& t = layout::needTechNamed(process);
            const auto cap = std::find_if(t.devices.begin(), t.devices.end(), [](const layout::DeviceSpec& d) { return d.make == "capacitor"; });
            const std::string lib = std::string("mim_") + process;
            check(call("library_create", {{"library", QString::fromStdString(lib)}, {"process", process}}).ok && call("cell_create", {{"library", QString::fromStdString(lib)}, {"cell", "c"}}).ok &&
                      call("view_create", {{"library", QString::fromStdString(lib)}, {"cell", "c"}, {"view", "layout"}, {"type", "layout"}}).ok, "a library to draw it in");
            oadb::Library& l = session.workspace().library(lib);
            const layout::Generated g = layout::capCell(t, *cap, cap->minW * 2, cap->minL * 2);
            for (const auto& s : g.shapes) l.addLayoutShape("c", "layout", s);
            const auto apart = [&] {
                const auto metal = layout::metalOf(session.workspace(), t, lib, "c", "layout");
                const auto joined = layout::joinedMetal(t, metal);
                std::set<size_t> pieces;
                for (size_t k = 0; k < metal.size(); ++k) if (!metal[k].cut) pieces.insert(joined[k]);
                return pieces.size();
            };
            check(apart() == 2, std::string("a capacitor of ") + process + " is no short: its two plates' metals are " + std::to_string(apart()) + " nets");
            const int64_t far = cap->minW * 4;
            for (const auto& s : layout::viaShapes(t, cap->bottom, far, 0, 1, 1)) l.addLayoutShape("c", "layout", s);
            check(apart() == 3, "and a via beside it joins its own two metals");
        }

        // Refusals
        check(!call("layout_shape_add", with({{"layer", "Metal1"}, {"kind", "rect"}, {"points", rect}})).ok, "a layer name needs a process");
        check(call("layout_shape_add", with({{"layer", "8/0"}, {"kind", "rect"}, {"points", rect}})).ok, "numbers do not");
        check(!call("layout_tech_set", {{"library", "edit"}, {"tech", "nope"}}).ok, "an unknown process is refused");
        check(call("layout_tech_set", {{"library", "edit"}, {"tech", "sg13g2"}}).ok, "layout_tech_set");
        check(!call("layout_shape_add", with({{"layer", "Nope"}, {"kind", "rect"}, {"points", rect}})).ok, "an unknown layer is refused");
        check(!call("layout_shape_add", with({{"layer", "Metal1"}, {"kind", "blob"}, {"points", rect}})).ok, "an unknown kind is refused");
        check(!call("layout_shape_add", with({{"layer", "Metal1"}, {"kind", "rect"}, {"points", QJsonArray{QJsonArray{0, 0}, QJsonArray{0, 100}}}})).ok, "a rect with no area is refused");
        check(!call("layout_shape_add", with({{"layer", "Metal1"}, {"kind", "path"}, {"points", rect}})).ok, "a path with no width is refused");
        check(!call("layout_objects_delete", with({{"shapes", QJsonArray{99999}}})).ok, "deleting a missing object is refused");
        check(!call("layout_objects_move", with({{"dx", 1}, {"dy", 1}})).ok, "moving nothing is refused");
        check(!call("layout_instance_add", with({{"master", "top"}, {"at", QJsonArray{0, 0}}})).ok, "a cell placing itself is refused");
        check(!call("layout_instance_add", with({{"master", "absent"}, {"at", QJsonArray{0, 0}}})).ok, "a missing master is refused");
        check(call("layout_objects_get", where).value.toObject()["instances"].toArray().isEmpty(), "and a refused placement leaves nothing");
        check(!call("layout_generate", {{"library", "edit"}, {"cell", "top"}}).ok, "generating over a layout view is refused");
        check(!call("layout_connectivity", where).ok, "connectivity needs a generated layout");

        // The viewer's tools
        check(call("editor_open", where).ok, "editor_open");
        app::LayoutViewer* v = shell.ciw()->layout("edit", "top", "layout");
        check(v != nullptr, "the viewer opens");
        const auto shapes = [&] { return call("layout_objects_get", where).value.toObject()["shapes"].toArray(); };
        const qsizetype start = shapes().size();
        check(v->layerTree()->topLevelItemCount() > 20, "the panel offers the process's layers, used or not");

        // The view stays on the design while edits move the scene's origin
        session.call("layout_view_window", with({{"x0", 0}, {"y0", 0}, {"x1", 10}, {"y1", 10}}));
        const QJsonArray windowBefore = v->state()["window"].toArray();
        v->setCurrentLayer(10, 0);  // Metal2
        v->startTool(app::LayoutViewer::Tool::Rect);
        v->clickDbu(1000, 1000);
        v->clickDbu(1502, 1203);    // snaps to the 5 nm grid
        check(shapes().size() == start + 1, "Rectangle draws on two clicks");
        const QJsonArray windowAfter = v->state()["window"].toArray();
        check(std::abs(windowAfter[0].toDouble() - windowBefore[0].toDouble()) < 1 && std::abs(windowAfter[1].toDouble() - windowBefore[1].toDouble()) < 1, "an edit that moves the box leaves the view where it was");
        QJsonObject added = shapes().last().toObject();
        check(added["layer"].toInt() == 10 && added["points"].toArray()[2].toArray()[0].toInt() == 1500 && added["points"].toArray()[2].toArray()[1].toInt() == 1205, "on the current layer, on the grid");

        v->startTool(app::LayoutViewer::Tool::Path);
        v->clickDbu(2000, 2000);
        v->clickDbu(3000, 2000);
        v->clickDbu(3000, 2500);
        v->finishTool();
        added = shapes().last().toObject();
        check(added["kind"] == "path" && added["points"].toArray().size() == 3 && added["width"].toInt() == 200, "Path ends on Enter, at the metal's minimum width");

        v->startTool(app::LayoutViewer::Tool::Polygon);
        v->clickDbu(4000, 0);
        v->clickDbu(4500, 0);
        v->finishTool();
        check(shapes().last().toObject()["kind"] == "path", "a polygon of two points does not draw");
        v->startTool(app::LayoutViewer::Tool::Polygon);
        v->clickDbu(4000, 0);
        v->clickDbu(4500, 0);
        v->clickDbu(4500, 500);
        v->finishTool();
        check(shapes().last().toObject()["kind"] == "polygon", "three do");

        const qsizetype beforeVia = shapes().size();
        v->setCurrentLayer(8, 0);
        v->startTool(app::LayoutViewer::Tool::Via);
        v->clickDbu(6000, 6000);
        check(shapes().size() == beforeVia + 3, "Via draws its cut and two metals");
        v->setCurrentLayer(19, 0);
        v->startTool(app::LayoutViewer::Tool::Via);
        check(v->tool() != app::LayoutViewer::Tool::Via, "a via needs a metal as its lower layer");

        v->setCurrentLayer(8, 0);
        v->setToolText("vdd");
        v->startTool(app::LayoutViewer::Tool::Pin);
        v->clickDbu(7000, 7000);
        v->clickDbu(7300, 7300);
        check(shapes().last().toObject()["text"] == "vdd" && shapes().last().toObject()["datatype"].toInt() == 25, "Pin draws its metal, pin shape and label");
        v->cancelTool();

        // Selection and what acts on it
        v->setCurrentLayer(10, 0);
        QJsonObject hit = v->selectAtDbu(1200, 1100);
        check(hit["layer"].toInt() == 10 && v->selection().size() == 1, "a click selects the shape");
        const double rectId = hit["object"].toDouble();
        v->startTool(app::LayoutViewer::Tool::Move);
        v->clickDbu(1000, 1000);
        v->clickDbu(1100, 1200);
        const auto find = [&](double id) {
            for (const auto& s : shapes()) if (s.toObject()["id"].toDouble() == id) return s.toObject();
            return QJsonObject{};
        };
        check(find(rectId)["points"].toArray()[0].toArray()[0].toInt() == 1100 && find(rectId)["points"].toArray()[0].toArray()[1].toInt() == 1200, "Move moves it by the two clicks");
        check(v->tool() == app::LayoutViewer::Tool::Select && v->selection().count((int64_t)rectId), "and keeps it selected, back in Select");
        check(v->canvas()->selectedBoxes.size() == 1, "the selection is drawn from the reloaded geometry");

        const qsizetype beforeCopy = shapes().size();
        v->startTool(app::LayoutViewer::Tool::Copy);
        v->clickDbu(0, 0);
        v->clickDbu(0, 2000);
        check(shapes().size() == beforeCopy + 1, "Copy adds one");

        // Stretch the top edge up by 100: only that edge's vertices move
        v->selectAtDbu(1200, 1200);
        check(!v->selection().empty(), "reselected");
        v->startTool(app::LayoutViewer::Tool::Stretch);
        v->clickDbu(1300, 1405);   // its top edge, y = 1405
        v->clickDbu(1900, 1505);   // sideways motion is ignored: a level edge moves up and down
        const QJsonArray stretched = find(rectId)["points"].toArray();
        check(stretched[0].toArray()[1].toInt() == 1200 && stretched[2].toArray()[1].toInt() == 1505 && stretched[2].toArray()[0].toInt() == 1600, "Stretch moves one edge, along its normal");
        check(!call("layout_stretch", with({{"shapes", QJsonArray{rectId}}, {"window", QJsonArray{-9, -9, -8, -8}}, {"dx", 1}, {"dy", 1}})).ok, "a window with no vertex is refused");

        const qsizetype beforeDelete = shapes().size();
        v->deleteSelection();
        check(shapes().size() == beforeDelete - 1 && v->selection().empty(), "Delete removes the selection");
        v->undo();
        check(shapes().size() == beforeDelete && find(rectId).size() > 0, "Undo brings it back");
        v->redo();
        check(shapes().size() == beforeDelete - 1, "Redo removes it again");
        v->undo();

        // Instances: selected as one, moved as one
        QJsonObject pc{{"library", "edit"}, {"type", "nmos"}, {"w", 1000}, {"l", 130}};
        const QString master = call("layout_pcell_mos", pc).value.toString();
        check(master == "nmos_w1000_l130_ng1", "layout_pcell_mos names a master by its size: " + master.toStdString());
        check(call("layout_pcell_mos", pc).value.toString() == master, "and generates it once");
        v->setInstanceMaster(master);
        v->startTool(app::LayoutViewer::Tool::Instance);
        v->clickDbu(20000, 0);
        v->cancelTool();
        const QJsonArray insts = call("layout_objects_get", where).value.toObject()["instances"].toArray();
        check(insts.size() == 1 && insts[0].toObject()["cell"] == master, "Instance places the master on a click");
        v->clickDbu(20150, 300);    // a source contact's area
        check(v->selection() == std::set<int64_t>{-(int64_t)insts[0].toObject()["id"].toDouble()} && v->canvas()->selectedBoxes.size() == 1, "a click on what it draws selects the instance");
        v->startTool(app::LayoutViewer::Tool::Move);
        v->clickDbu(0, 0);
        v->clickDbu(500, 0);
        check(call("layout_objects_get", where).value.toObject()["instances"].toArray()[0].toObject()["at"].toArray()[0].toInt() == 20500, "Move moves it");
        check(v->status().size() > 0, "the status line says something");

        // Copying, turning and setting
        check(call("cell_create", {{"library", "edit"}, {"cell", "parts"}}).ok && call("view_create", {{"library", "edit"}, {"cell", "parts"}, {"view", "layout"}, {"type", "layout"}}).ok, "a cell of parts");
        const QJsonObject parts{{"library", "edit"}, {"cell", "parts"}, {"view", "layout"}};
        const auto in = [&](QJsonObject a) {
            for (auto it = parts.begin(); it != parts.end(); ++it) a[it.key()] = it.value();
            return a;
        };
        const auto objects = [&] { return call("layout_objects_get", parts).value.toObject(); };
        const auto text = [](const QJsonValue& x) { return QJsonDocument(QJsonArray{x}).toJson(QJsonDocument::Compact).toStdString(); };
        const double bar = call("layout_shape_add", in({{"layer", "Metal1"}, {"kind", "rect"}, {"points", QJsonArray{QJsonArray{0, 0}, QJsonArray{2000, 500}}}})).value.toDouble();
        const double wire = call("layout_shape_add", in({{"layer", "Metal2"}, {"kind", "path"}, {"width", 200}, {"points", QJsonArray{QJsonArray{0, 1000}, QJsonArray{3000, 1000}, QJsonArray{3000, 2000}}}})).value.toDouble();
        const double name = call("layout_shape_add", in({{"layer", "Metal1.text"}, {"kind", "text"}, {"points", QJsonArray{QJsonArray{100, 100}}}, {"text", "vdd"}})).value.toDouble();
        const double nmos = call("layout_instance_add", in({{"master", master}, {"at", QJsonArray{5000, 0}}, {"angle", 90}, {"cols", 3}, {"rows", 2}, {"colStep", QJsonArray{2000, 0}}, {"rowStep", QJsonArray{0, 3000}}})).value.toDouble();
        check(bar && wire && name && nmos, "a rectangle, a path, a text and an array");
        const QJsonObject ids{{"shapes", QJsonArray{bar, wire, name}}, {"instances", QJsonArray{nmos}}};
        const auto given = [&](QJsonObject a) {
            a["shapes"] = ids["shapes"], a["instances"] = ids["instances"];
            return in(a);
        };
        // The drawing, flattened: what any turn must do to it is known, whatever the instances' own numbers become
        const auto drawn = [&] {
            const layout::Flat f = layout::Hierarchy(session.workspace(), "edit", "parts", "layout").flatten();
            std::multiset<std::array<int64_t, 5>> out;
            for (const auto& s : f.shapes) out.insert({f.layers[s.layer].key.first, std::llround(s.x0 + f.originX), std::llround(s.y0 + f.originY), std::llround(s.x1 + f.originX), std::llround(s.y1 + f.originY)});
            return out;
        };
        const auto drawnAtFirst = drawn();
        for (const char* by : {"R90", "R180", "R270", "MX", "MY", "MXR90", "MYR90"}) {
            check(call("layout_objects_turn", given({{"orient", by}, {"x", 1000}, {"y", 500}})).ok, std::string("turned by ") + by);
            std::multiset<std::array<int64_t, 5>> want;
            for (const auto& s : drawnAtFirst) {
                const oadb::Point p = sch::transform(by, {s[1] - 1000, s[2] - 500}), q = sch::transform(by, {s[3] - 1000, s[4] - 500});
                want.insert({s[0], std::min(p.x, q.x) + 1000, std::min(p.y, q.y) + 500, std::max(p.x, q.x) + 1000, std::max(p.y, q.y) + 500});
            }
            check(drawn() == want, "every shape of it, an array's too, is where a turn puts it");
            call("edit_undo", {{"library", "edit"}});
        }
        check(drawn() == drawnAtFirst, "and an undo each puts it back");

        const auto shape = [&](double id) {
            for (const auto& s : objects()["shapes"].toArray()) if (s.toObject()["id"].toDouble() == id) return s.toObject();
            return QJsonObject{};
        };
        const auto set = [&](double id, QJsonObject values) { return call("layout_objects_set", in({{"shapes", QJsonArray{id}}, {"values", values}})).ok; };
        check(set(bar, {{"w", 3000}, {"x", 100}, {"layer", "Metal3"}}) && shape(bar)["points"].toArray()[2].toArray() == QJsonArray{3100, 500} && shape(bar)["layer"].toInt() == 30, "a rectangle's width, place and layer: " + text(shape(bar)));
        check(set(wire, {{"width", 400}, {"pathType", 2}, {"y", 0}}) && shape(wire)["width"].toInt() == 400 && shape(wire)["points"].toArray()[0].toArray()[1].toInt() == 0, "a path's width, ends and place");
        check(set(name, {{"text", "vss"}}) && shape(name)["text"] == "vss", "a text's string");
        const auto place = [&](QJsonObject values) { return call("layout_objects_set", in({{"instances", QJsonArray{nmos}}, {"values", values}})); };
        check(place({{"cols", 1}, {"rows", 1}, {"mirrorX", true}, {"angle", 0}, {"x", 9000}}).ok && objects()["instances"].toArray()[0].toObject()["mirrorX"].toBool(), "an instance's place, angle, mirror and array");
        check(place({{"colStep", QJsonArray{0, 0}}, {"cols", 2}}).ok && objects()["instances"].toArray()[0].toObject()["colStep"].toArray()[0].toInt() > 100, "an array with no step gets its cell's width");
        const std::string held = text(objects());
        check(!set(bar, {{"width", 5}}) && !set(bar, {{"w", 0}}) && !set(wire, {{"w", 5}}) && !set(name, {{"text", ""}}) && !set(bar, {{"layer", "Nope"}}) && !set(bar, {{"x", 0.5}}) && !place({{"angle", 45}}).ok && !place({{"master", "absent"}}).ok && !place({{"master", "parts"}}).ok && text(objects()) == held,
              "what a kind does not have, a size of nothing, a cell in itself: refused, and nothing changed");

        // Joined, combined and sized; cells made and taken apart. What is on the mask is known each time
        const auto area = [&](const char* layer) {  // of the view's own shapes on a layer, what overlaps counted once
            layout::Region r;
            const auto key = *layout::layerNamed(layout::findTech("sg13g2"), layer);
            for (const auto& s : session.workspace().library("edit").layoutShapes("parts", "layout"))
                if (layout::LayerKey{s.layer, s.datatype} == key && s.kind != "text") {
                    const layout::Region one = layout::regionOf(s).value();
                    r.insert(r.end(), one.begin(), one.end());
                }
            double a = 0;
            for (const Rect& b : layout::combine(r, {}, layout::Op::Or)) a += double(b.x1 - b.x0) * double(b.y1 - b.y0);
            return a;
        };
        const auto draw = [&](const char* layer, int x0, int y0, int x1, int y1) {
            return call("layout_shape_add", in({{"layer", layer}, {"kind", "rect"}, {"points", QJsonArray{QJsonArray{x0, y0}, QJsonArray{x1, y1}}}})).value.toDouble();
        };
        const auto undo = [&](int n) { while (n--) call("edit_undo", {{"library", "edit"}}); };
        const double m1 = draw("Metal4", 0, 0, 1000, 200), m2 = draw("Metal4", 1000, 0, 1200, 900), m3 = draw("Metal5", 0, 0, 500, 500), m4 = draw("Metal4", 5000, 0, 5100, 100);
        const cmd::Result joined = call("layout_merge", in({{"shapes", QJsonArray{m1, m2, m3, m4, name}}}));
        check(joined.ok && joined.value.toArray().size() == 3 && area("Metal4") == 1000 * 200 + 200 * 900 + 100 * 100 && shape(name)["text"] == "vss" && shape(m1).isEmpty(), "two that touch become one, each layer's alone, a text left: " + joined.error.toStdString());
        undo(1);
        check(!shape(m1).isEmpty() && !shape(m4).isEmpty(), "in one undo step");
        check(call("layout_layers_combine", in({{"op", "and"}, {"a", "Metal4"}, {"b", "Metal5"}, {"to", "TopMetal1"}})).value.toArray().size() == 1 && area("TopMetal1") == 500 * 200, "where both layers are");
        check(call("layout_layers_combine", in({{"op", "not"}, {"a", "Metal4"}, {"b", "Metal5"}, {"to", "TopMetal1"}, {"replace", true}})).ok && area("TopMetal1") == 500 * 200 + 200 * 900 + 100 * 100, "one without the other, in place of what was there");
        undo(2);
        check(call("layout_size", in({{"shapes", QJsonArray{m1, m2}}, {"by", 50}, {"to", "NWell"}})).ok && area("NWell") == 1100 * 300 + 300 * 1000 - 100 * 300 && area("Metal4") == 1000 * 200 + 200 * 900 + 100 * 100, "a well 50 around, beside them: " + std::to_string(area("NWell")));
        check(call("layout_size", in({{"shapes", QJsonArray{m4}}, {"by", -50}})).value.toArray().isEmpty() && shape(m4).isEmpty(), "a square of 100 shrunk by 50 a side is gone");
        undo(2);
        const double slanted = call("layout_shape_add", in({{"layer", "Metal4"}, {"kind", "polygon"}, {"points", QJsonArray{QJsonArray{0, 0}, QJsonArray{500, 0}, QJsonArray{0, 500}}}})).value.toDouble();
        const cmd::Result no = call("layout_merge", in({{"shapes", QJsonArray{m1, slanted}}}));
        check(!no.ok && no.error.contains("slanted") && !shape(m1).isEmpty(), "a slanted side is refused, and nothing changed: " + no.error.toStdString());
        undo(5);
        check(text(objects()) == held, "all of it undone");

        const auto asDrawn = drawn();
        const cmd::Result packed = call("layout_make_cell", in({{"name", "packed"}, {"shapes", QJsonArray{bar, wire, name}}, {"instances", QJsonArray{nmos}}}));
        check(packed.ok && objects()["shapes"].toArray().isEmpty() && objects()["instances"].toArray().size() == 1 && drawn() == asDrawn, "a cell of the selection, placed: the mask is the same: " + packed.error.toStdString());
        const layout::Box in0 = layout::Hierarchy(session.workspace(), "edit", "packed", "layout").box();
        check(in0.x0 == 0 && in0.y0 == 0, "its origin its lower left corner");
        check(!call("layout_make_cell", in({{"name", "packed"}, {"instances", QJsonArray{packed.value}}})).ok, "a cell with a layout is not drawn over");
        // turned, so that what comes out must turn as well
        check(call("layout_objects_set", in({{"instances", QJsonArray{packed.value}}, {"values", QJsonObject{{"angle", 270}, {"mirrorX", true}, {"cols", 2}, {"rows", 2}, {"colStep", QJsonArray{30000, 0}}, {"rowStep", QJsonArray{0, 40000}}}}})).ok, "turned, mirrored, an array");
        const auto four = drawn();
        const cmd::Result single = call("layout_flatten", in({{"instances", QJsonArray{packed.value}}, {"levels", 0}}));
        check(single.value.toObject()["instances"].toArray().size() == 4 && drawn() == four, "the array as four single ones: " + single.error.toStdString());
        const cmd::Result once = call("layout_flatten", in({{"instances", single.value.toObject()["instances"]}}));
        check(once.value.toObject()["shapes"].toArray().size() == 8 && once.value.toObject()["instances"].toArray().size() == 4 && drawn() == four, "one level: the shapes, and the transistors still placed; the texts left out: " + once.error.toStdString());
        const cmd::Result all = call("layout_flatten", in({{"instances", once.value.toObject()["instances"]}, {"levels", 100}}));
        check(all.ok && objects()["instances"].toArray().isEmpty() && drawn() == four, "all the way down, the mask still the same: " + all.error.toStdString());
        const size_t metal = objects()["shapes"].toArray().size();
        check(call("layout_layers_combine", in({{"op", "xor"}, {"a", "Metal1"}, {"b", "Metal1"}, {"to", "Metal5"}})).value.toArray().isEmpty() && (size_t)objects()["shapes"].toArray().size() == metal, "a layer differs from itself nowhere");
        for (int k = 0; k < 6 && text(objects()) != held; ++k) undo(1);
        check(text(objects()) == held && drawn() == asDrawn, "undone to the start, a step each");
        check(call("layout_layers_combine", in({{"op", "or"}, {"a", "Metal1"}, {"b", "Metal1"}, {"to", "Metal5"}, {"placed", true}})).ok && area("Metal5") > 0 && area("Metal1") == 0, "with placed: what the transistors draw, where this view has none of its own");
        undo(1);
        check(text(objects()) == held, "and undone");

        // Between cells, libraries and processes
        const QJsonValue content = call("layout_objects_get", given({})).value;
        check(call("library_create", {{"library", "edit2"}, {"path", QString::fromStdString((dir / "edit2.oalib").string())}}).ok && call("cell_create", {{"library", "edit2"}, {"cell", "to"}}).ok && call("view_create", {{"library", "edit2"}, {"cell", "to"}, {"view", "layout"}, {"type", "layout"}}).ok, "another library");
        const QJsonObject to{{"library", "edit2"}, {"cell", "to"}, {"view", "layout"}, {"content", content}, {"dx", 1000}};
        check(call("layout_tech_set", {{"library", "edit2"}, {"tech", "sky130"}}).ok && !call("layout_objects_add", to).ok, "another process's layers are refused");
        check(call("layout_tech_set", {{"library", "edit2"}, {"tech", "sg13g2"}}).ok, "its process, then");
        const cmd::Result pasted = call("layout_objects_add", to);
        const QJsonObject arrived = call("layout_objects_get", {{"library", "edit2"}, {"cell", "to"}}).value.toObject();
        check(pasted.ok && pasted.value.toObject()["shapes"].toArray().size() == 3 && arrived["instances"].toArray()[0].toObject()["library"] == "edit" && arrived["instances"].toArray()[0].toObject()["at"].toArray()[0].toInt() == 10000, "pasted there, a cell placed is still its own library's: " + pasted.error.toStdString());
        check(!call("layout_objects_add", in({{"content", QJsonObject{{"instances", QJsonArray{QJsonObject{{"cell", "parts"}, {"at", QJsonArray{0, 0}}}}}}}})).ok && text(objects()) == held, "a cell pasted into itself is refused");

        // The same by the window's hands
        check(call("editor_open", parts).ok, "the parts, opened");
        app::LayoutViewer* w = shell.ciw()->layout("edit", "parts", "layout");
        const auto selected = [&](double id) { return w->selection() == std::set<int64_t>{(int64_t)id}; };
        check(call("layout_view_choose", parts).value.toInt() == 4 && call("layout_view_choose", in({{"kind", "shape"}})).value.toInt() == 2 && call("layout_view_choose", in({{"name", "VS*"}})).value.toInt() == 1 && selected(name), "everything, a kind, a text by its name");
        check(call("layout_view_choose", in({{"name", "nmos*"}})).value.toInt() == 1 && selected(-nmos) && call("layout_view_choose", in({{"layer", 30}, {"mode", "add"}})).value.toInt() == 2, "a placed cell by its cell's, and a layer's shapes added");
        check(call("layout_view_choose", in({{"window", QJsonArray{50, -50, 3200, 550}}})).value.toInt() == 2, "what lies whole in a window: the bar and the text, not the path or the array");
        QStringList menu;
        const auto menuAt = [&](double x, double y) {
            menu.clear();
            for (const auto& i : call("layout_view_menu", in({{"x", x}, {"y", y}})).value.toArray()) menu << i.toObject()["text"].toString();
            return menu;
        };
        w->selectIds({});
        menuAt(2000, 450);
        check(selected(bar) && menu.contains("Stretch") && menu.contains("Draw on This Layer") && !menu.contains("Descend") && !menu.contains("Paste"), "a right click on the bar selects it and offers a shape's items: " + menu.join(", ").toStdString());
        check(menuAt(-50000, 0).contains("Paste") && w->selection().empty() && !menu.contains("Delete"), "and on nothing, what starts something");
        QJsonObject panel = call("layout_view_choose", in({{"shapes", QJsonArray{bar}}})).ok ? call("layout_view_properties", parts).value.toObject() : QJsonObject();
        const auto value = [&](const char* key) -> QJsonValue {
            for (const auto& p : panel["properties"].toArray()) if (p.toObject()["name"] == key) return p.toObject()["value"];
            return QJsonValue();
        };
        check(panel["of"] == "1 shape" && value("w") == "3" && value("x") == "0.1" && value("layer").toString().startsWith("Metal3"), "the panel has it in microns: " + text(panel));
        emit w->panel()->edited("h", "0.75");
        check(shape(bar)["points"].toArray()[2].toArray()[1].toInt() == 750, "a height typed there, in microns");
        emit w->panel()->edited("h", "0.7505");
        check(shape(bar)["points"].toArray()[2].toArray()[1].toInt() == 750 && w->status().contains("falls between"), "one between the drawing's steps is refused");
        const size_t before = (size_t)objects()["shapes"].toArray().size();
        check(call("layout_view_copy", parts).ok && call("layout_view_paste", in({{"x", 20000}, {"y", 20000}})).ok && (size_t)objects()["shapes"].toArray().size() == before + 1 && w->selection().size() == 1 && !selected(bar), "copied and pasted by commands, the new one selected");
        check(call("layout_view_paste", parts).ok && w->tool() == app::LayoutViewer::Tool::Paste && w->canvas()->ghost.size() == 1 && w->canvas()->ghost[0].width() == 3000, "on the cursor, its box follows");
        check(call("layout_view_turn", in({{"orient", "R90"}})).ok && w->canvas()->ghost[0].width() == 750, "turned, the box turns");
        w->clickDbu(30000, 30000);
        const QJsonArray turned = objects()["shapes"].toArray().last().toObject()["points"].toArray();
        check(std::abs(turned[0].toArray()[0].toDouble() - turned[2].toArray()[0].toDouble()) == 750 && w->tool() == app::LayoutViewer::Tool::Select, "and a click places it turned");
        w->setInstanceMaster(master);
        w->startTool(app::LayoutViewer::Tool::Instance);
        w->turn("R90");
        w->turn("MY");
        w->clickDbu(-20000, 0);
        w->cancelTool();
        const QJsonObject newest = objects()["instances"].toArray().last().toObject();
        check(newest["angle"].toDouble() == 90 && newest["mirrorX"].toBool(), "an instance turned and flipped before it is placed: " + text(newest));
        check(w->selectIds({-(int64_t)nmos}) == 1 && w->descend() && shell.ciw()->layout("edit", master, "layout")->goBack() && !w->goBack(), "Descend opens the placed cell, and Return comes back");

        // An item of one's own, in the right-click menu
        check(call("menu_item_set", {{"menu", "Right-click"}, {"text", "To Metal5"}, {"command", "layout_objects_set"}, {"arguments", QJsonObject{{"library", "{library}"}, {"cell", "{cell}"}, {"shapes", "{shapes}"}, {"values", QJsonObject{{"layer", "Metal5"}}}}}}).ok, "menu_item_set on Right-click");
        check(call("editor_open", parts).ok && menuAt(2000, 450).contains("To Metal5"), "shows there");
        for (QAction* a : shell.actions()) if (a->text() == "To Metal5") a->trigger();
        check(shape(bar)["layer"].toInt() == 67, "and works on what is selected: layer " + std::to_string(shape(bar)["layer"].toInt()));
        check(call("menu_item_remove", {{"menu", "Right-click"}, {"text", "To Metal5"}}).ok && !menuAt(2000, 450).contains("To Metal5"), "and goes");

        // Nets lit up: two metals and a via, a loop, a cell placed on the net, and a wire that only passes by
        const auto cellOf = [&](const char* name) {
            call("cell_create", {{"library", "edit"}, {"cell", name}});
            call("view_create", {{"library", "edit"}, {"cell", name}, {"view", "layout"}, {"type", "layout"}});
            return QJsonObject{{"library", "edit"}, {"cell", name}, {"view", "layout"}};
        };
        const auto of = [](QJsonObject where, const QJsonObject& a) {
            for (auto it = a.begin(); it != a.end(); ++it) where[it.key()] = it.value();
            return where;
        };
        const auto box = [&](const QJsonObject& where, const char* layer, int x0, int y0, int x1, int y1) {
            return call("layout_shape_add", of(where, {{"layer", layer}, {"kind", "rect"}, {"points", QJsonArray{QJsonArray{x0, y0}, QJsonArray{x1, y1}}}})).value.toDouble();
        };
        const QJsonObject stub = cellOf("stub"), net = cellOf("net");
        box(stub, "Metal2", 0, 0, 1000, 400);
        const double left = box(net, "Metal1", 0, 0, 400, 5000);
        box(net, "Metal1", 0, 0, 4000, 400), box(net, "Metal1", 3600, 0, 4000, 5000);
        box(net, "Metal1", 6000, 0, 6400, 5000);                                   // beside it
        const double top2 = box(net, "Metal2", 0, 4600, 4000, 5000);               // closes the loop on the next metal
        box(net, "Metal2", 5800, 1000, 6600, 1400);                                // over the other wire: no via, not joined
        call("layout_via_add", of(net, {{"from", "Metal1"}, {"at", QJsonArray{200, 4800}}}));
        call("layout_via_add", of(net, {{"from", "Metal1"}, {"at", QJsonArray{3800, 4800}}}));
        call("layout_shape_add", of(net, {{"layer", "Metal1.text"}, {"kind", "text"}, {"points", QJsonArray{QJsonArray{200, 200}}}, {"text", "sig"}}));
        const double placedStub = call("layout_instance_add", of(net, {{"master", "stub"}, {"at", QJsonArray{4000, 4600}}})).value.toDouble();
        const QJsonObject lit = call("layout_net", of(net, {{"at", QJsonArray{200, 1000}}})).value.toObject();
        check(lit["labels"].toArray() == QJsonArray{"sig"} && lit["cuts"].toInt() == 2 && std::abs(lit["area_um2"].toObject()["Metal1"].toDouble() - (0.4 * 5 * 2 + 3.2 * 0.4)) < 1e-9 && std::abs(lit["area_um2"].toObject()["Metal2"].toDouble() - 5 * 0.4) < 1e-9,
              "a net through its vias and a placed cell, and not what passes over: " + text(lit["area_um2"]) + ", " + std::to_string(lit["cuts"].toInt()) + " cuts");
        const QJsonObject named = call("layout_net", of(net, {{"net", "sig"}})).value.toObject();
        check(named["shapes"] == lit["shapes"] && named["area_um2"] == lit["area_um2"], "the same net by its label's name");
        check(!call("layout_net", of(net, {{"net", "gis"}})).ok && !call("layout_net", net).ok && !call("layout_net", of(net, {{"net", "sig"}, {"at", QJsonArray{200, 1000}}})).ok, "a name that is not there, neither, and both are refused");
        // From the foot of the left wire to the right one's: along the bottom, not over the top
        const QJsonObject way = call("layout_net", of(net, {{"at", QJsonArray{200, 1000}}, {"to", QJsonArray{3800, 1000}}})).value.toObject();
        check(way["path"].toArray().size() == 3 && way["length_um"].toDouble() > 3.6 && way["length_um"].toDouble() <= 5.2, "the short way round: " + text(way["path"]) + " " + text(way["length_um"]));
        const QJsonObject over = call("layout_net", of(net, {{"at", QJsonArray{200, 4500}}, {"to", QJsonArray{3800, 4500}}})).value.toObject();
        check(over["length_um"].toDouble() < 4.6 && text(over["path"]).find("Metal2") != std::string::npos, "and over the top where that is shorter: " + text(over["length_um"]));
        const cmd::Result apart = call("layout_net", of(net, {{"at", QJsonArray{200, 1000}}, {"to", QJsonArray{6200, 1000}}})), empty = call("layout_net", of(net, {{"at", QJsonArray{2000, 2000}}}));
        check(!apart.ok && apart.error.contains("not joined") && !empty.ok && empty.error.contains("no metal"), "two that are apart, and nowhere: " + apart.error.toStdString() + "; " + empty.error.toStdString());

        check(call("editor_open", net).ok, "that layout, opened");
        app::LayoutViewer* n = shell.ciw()->layout("edit", "net", "layout");
        n->startTool(app::LayoutViewer::Tool::MarkNet);
        n->clickDbu(200, 2500);
        n->clickDbu(6200, 4000);
        check(n->canvas()->marks.size() == 2 && n->canvas()->marks[0].boxes.size() == (size_t)lit["shapes"].toArray().size() && n->canvas()->marks[0].color != n->canvas()->marks[1].color && n->status().contains("no name"), "Mark Net lights up two nets, a colour each: " + n->status().toStdString());
        call("layout_objects_delete", of(net, {{"shapes", QJsonArray{top2}}}));
        check(n->canvas()->marks.size() == 2 && n->canvas()->marks[0].boxes.size() < (size_t)lit["shapes"].toArray().size(), "a wire deleted, the light goes with it");
        call("edit_undo", {{"library", "edit"}});
        n->cancelTool();
        n->startTool(app::LayoutViewer::Tool::MarkPath);
        n->clickDbu(200, 1000);
        n->clickDbu(3800, 1000);
        check(n->canvas()->marks.size() == 3 && n->canvas()->marks[2].boxes.size() == 3 && n->tool() == app::LayoutViewer::Tool::Select, "the way between two clicks: " + n->status().toStdString());
        check(call("layout_view_marks_clear", net).ok && n->canvas()->marks.empty(), "cleared");
        check(call("layout_view_mark_net", of(net, {{"x", 200}, {"y", 1000}})).ok && !call("layout_view_mark_net", of(net, {{"x", 2000}, {"y", 2000}})).ok && n->canvas()->marks.size() == 1, "the same by its command");
        n->clearMarks();

        // What a tool can be told
        const auto options = [&](const char* tool, QJsonObject o) { return call("layout_view_options", of(net, {{"tool", tool}, {"options", o}})); };
        const auto last = [&](const char* kind) { return call("layout_objects_get", net).value.toObject()[kind].toArray().last().toObject(); };
        n->setCurrentLayer(8, 0);
        n->startTool(app::LayoutViewer::Tool::Path);
        check(n->options()->isVisibleTo(n) && options("path", {{"width", 0.5}, {"ends", "flush"}}).ok, "Path shows what it can be told");
        n->clickDbu(10000, 0);
        n->clickDbu(13000, 700);   // right angles: level
        n->clickDbu(13400, 4000);  // and upright
        n->finishTool();
        QJsonObject drawnPath = last("shapes");
        check(drawnPath["width"].toInt() == 500 && drawnPath["pathType"].toInt() == 0 && drawnPath["points"].toArray() == QJsonArray{QJsonArray{10000, 0}, QJsonArray{13000, 0}, QJsonArray{13000, 4000}}, "half a micron wide, flush, at right angles: " + text(drawnPath));
        options("path", {{"angle", "diagonal"}, {"width", ""}, {"ends", "extended"}});
        n->clickDbu(20000, 0);
        n->clickDbu(22000, 1900);
        n->clickDbu(22100, 5000);
        n->finishTool();
        drawnPath = last("shapes");
        check(drawnPath["points"].toArray() == QJsonArray{QJsonArray{20000, 0}, QJsonArray{21950, 1950}, QJsonArray{21950, 5000}} && drawnPath["width"].toInt() == 160, "diagonals too, and the metal's least width again: " + text(drawnPath));
        options("path", {{"angle", "right"}});
        n->cancelTool();
        check(!n->options()->isVisibleTo(n), "put away with the tool");
        check(!options("path", {{"width", "wide"}}).ok && !options("path", {{"ends", "round"}}).ok && !options("via", {{"rows", 0}}).ok && !options("path", {{"height", 1}}).ok, "what is no width, no end, no count, no option is refused");
        const qsizetype beforeVias = call("layout_objects_get", net).value.toObject()["shapes"].toArray().size();
        options("via", {{"columns", 3}, {"rows", 2}});
        n->startTool(app::LayoutViewer::Tool::Via);
        n->clickDbu(30000, 0);
        n->cancelTool();
        check(call("layout_objects_get", net).value.toObject()["shapes"].toArray().size() == beforeVias + 6 + 2, "a via of three by two cuts");
        options("instance", {{"columns", 3}, {"rows", 2}, {"row_pitch", 2}});
        n->setInstanceMaster("stub");
        n->startTool(app::LayoutViewer::Tool::Instance);
        n->turn("R90");
        n->clickDbu(40000, 0);
        n->cancelTool();
        const QJsonObject array = last("instances");
        check(array["cols"].toInt() == 3 && array["rows"].toInt() == 2 && array["colStep"].toArray() == QJsonArray{0, 1000} && array["rowStep"].toArray() == QJsonArray{-2000, 0} && array["angle"].toInt() == 90, "an array, side by side by the cell's own width, turned whole: " + text(array));
        options("copy", {{"copies", 4}, {"angle", "right"}});
        const qsizetype beforeCopies = call("layout_objects_get", net).value.toObject()["shapes"].toArray().size();
        n->selectIds({(int64_t)left});
        n->startTool(app::LayoutViewer::Tool::Copy);
        n->clickDbu(0, 0);
        n->clickDbu(100, 10000);
        const QJsonObject fourth = last("shapes");
        check(call("layout_objects_get", net).value.toObject()["shapes"].toArray().size() == beforeCopies + 4 && n->selection().size() == 4 && fourth["points"].toArray()[0].toArray() == QJsonArray{0, 40000}, "four copies, each as far from the last: " + text(fourth));
        call("edit_undo", {{"library", "edit"}});
        check(call("layout_objects_get", net).value.toObject()["shapes"].toArray().size() == beforeCopies, "in one step");

        // In place: the cell and what is around it, put together, are the drawing it was entered from
        const QJsonObject outer = cellOf("outer");
        box(outer, "Metal3", -3000, -3000, 9000, -2000);
        const double inside = call("layout_instance_add", of(outer, {{"master", "net"}, {"at", QJsonArray{7000, 50000}}, {"angle", 270}, {"mirrorX", true}})).value.toDouble();
        call("layout_instance_add", of(outer, {{"master", "stub"}, {"at", QJsonArray{0, 0}}}));
        using Drawing = std::multiset<std::array<int64_t, 4>>;  // every line drawn on a layer: its number and its box, up to a unit of rounding
        const auto linesOf = [](Drawing& out, int layer, const std::vector<float>& xy, double ox, double oy, const layout::Xform& by) {
            for (size_t k = 0; k + 3 < xy.size(); k += 4) {
                double x0, y0, x1, y1;
                by.apply(xy[k] + ox, xy[k + 1] + oy, x0, y0), by.apply(xy[k + 2] + ox, xy[k + 3] + oy, x1, y1);
                out.insert({layer, std::llround((x0 + x1) / 20), std::llround((y0 + y1) / 20), std::llround(std::hypot(x1 - x0, y1 - y0) / 10)});
            }
        };
        const auto wholeOf = [&](const char* cell) {
            const layout::Flat f = layout::Hierarchy(session.workspace(), "edit", cell, "layout").flatten();
            Drawing out;
            for (const auto& l : f.layers) linesOf(out, l.key.first * 1000 + l.key.second, l.line, f.originX, f.originY, {});
            return out;
        };
        const auto seenFrom = [&](app::LayoutViewer* in, const layout::Xform& by) {  // all a window draws, in the coordinates of the outermost
            Drawing out;
            for (const auto& l : in->flat().layers) linesOf(out, l.key.first * 1000 + l.key.second, l.line, in->flat().originX, in->flat().originY, by);
            for (const auto& a : in->canvas()->around) linesOf(out, a.key.first * 1000 + a.key.second, a.line, in->flat().originX, in->flat().originY, by);
            return out;
        };
        check(call("editor_open", outer).ok, "the outer layout, opened");
        app::LayoutViewer* o = shell.ciw()->layout("edit", "outer", "layout");
        o->selectIds({-(int64_t)inside});
        const double zoom = o->canvas()->scale();
        check(call("layout_view_descend", of(outer, {{"in_place", true}})).ok && !n->canvas()->around.empty(), "Edit in Place opens the cell with its surroundings");
        oadb::LayoutInstance how;
        how.at = {7000, 50000}, how.angle = 270, how.mirrorX = true;
        const layout::Xform toOuter = layout::Xform::of(how);
        check(seenFrom(n, toOuter) == wholeOf("outer"), "the two together are the outer drawing, line for line");
        check(n->canvas()->scale() == zoom && n->canvas()->placeTitle.contains("net in place in outer"), "as near as it was, and it says where it is: " + n->canvas()->placeTitle.toStdString());
        // a cell in that cell, one of its array: the third column of the first row
        const layout::Xform toNet = [&] {
            oadb::LayoutInstance a;
            a.at = {40000, 0}, a.angle = 90, a.colStep = {0, 1000}, a.rowStep = {-2000, 0};
            return layout::Xform::of(a, 2, 0);
        }();
        n->selectAtDbu(40000 - 200, 2500);
        check(n->selection().size() == 1 && n->descend(true), "and into one of an array in it: " + n->status().toStdString());
        app::LayoutViewer* s = shell.ciw()->layout("edit", "stub", "layout");
        check(seenFrom(s, toNet.then(toOuter)) == wholeOf("outer"), "the whole drawing again, from two levels down");
        check(s->canvas()->placeTitle.contains("all 8 places"), "it says that the change shows wherever the cell is: " + s->canvas()->placeTitle.toStdString());
        check(call("layout_view_state", stub).value.toObject()["in_place"].toArray().size() == 2, "its state says through what");
        box(stub, "Metal1", 0, 0, 200, 200);
        check(seenFrom(s, toNet.then(toOuter)) == wholeOf("outer"), "a shape drawn there is in all of them, the ones around it too");
        call("edit_undo", {{"library", "edit"}});
        check(s->goBack() && s->canvas()->around.empty() && !n->canvas()->around.empty() && n->goBack() && n->canvas()->around.empty(), "Return, twice, and the surroundings go");
        check(o->selectIds({-(int64_t)inside}) == 1 && o->descend(true), "in again");
        call("layout_objects_delete", of(outer, {{"instances", QJsonArray{inside}}}));
        check(n->canvas()->around.empty() && n->status().contains("no longer placed"), "taken out of there, it stands alone: " + n->status().toStdString());
        (void)placedStub;

    }
    QSettings().clear();
    fs::remove_all(dir);
    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
