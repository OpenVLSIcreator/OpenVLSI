// test_path_inspector: tests T1 PathInspector model, anchored wildcard filtering (from/through/to/kind/clock),
// fail-closed invalid filter refusal, CRP detection, summary/clock/data tab population, follow-selection,
// JSON round-trip & malformed refusal, layout overlay segment emission, and offscreen QImage colour check.
#include "app/path_inspector.h"
#include "app/theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>

#include <cmath>
#include <cstdio>
#include <string>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static bool hasColorNear(const QImage& img, const QColor& target, int tol = 18) {
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (std::abs(c.red() - target.red()) <= tol &&
                std::abs(c.green() - target.green()) <= tol &&
                std::abs(c.blue() - target.blue()) <= tol) {
                return true;
            }
        }
    }
    return false;
}

static int countColorNear(const QImage& img, const QColor& target, int tol = 16) {
    int count = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (std::abs(c.red() - target.red()) <= tol &&
                std::abs(c.green() - target.green()) <= tol &&
                std::abs(c.blue() - target.blue()) <= tol) {
                ++count;
            }
        }
    }
    return count;
}

static app::TimingPath makeRichPath() {
    app::TimingPath p;
    p.id = "p1";
    p.kind = "setup";
    p.group = "reg2reg";
    p.startpoint = "u_core/ff_a/Q";
    p.endpoint = "u_core/ff_b/D";
    p.launchClock = "clk_main";
    p.captureClock = "clk_main";
    p.delayType = "max";
    p.slackNs = -0.245;
    p.arrivalNs = 2.145;
    p.requiredNs = 1.900;
    p.crpNs = 0.045;
    // Launch and capture share clk -> clk_buf0, then diverge (CRP should be detected at clk_buf0/Y).
    p.launchClockSegs = {
        {"clk", "clk_buf0/Y", "clk_net", {0, 0}, {10, 5}, 0.120, false, app::PathRole::LaunchClock},
        {"clk_buf0/Y", "clk_l1/Y", "clk_l", {10, 5}, {20, 10}, 0.080, false, app::PathRole::LaunchClock},
        {"clk_l1/Y", "u_core/ff_a/CLK", "clk_la", {20, 10}, {30, 12}, 0.050, true, app::PathRole::LaunchClock},
    };
    p.captureClockSegs = {
        {"clk", "clk_buf0/Y", "clk_net", {0, 0}, {10, 5}, 0.100, false, app::PathRole::CaptureClock},
        {"clk_buf0/Y", "clk_c1/Y", "clk_c", {10, 5}, {40, 25}, 0.065, false, app::PathRole::CaptureClock},
        {"clk_c1/Y", "u_core/ff_b/CLK", "clk_cb", {40, 25}, {60, 28}, 0.040, true, app::PathRole::CaptureClock},
    };
    p.dataSegs = {
        {"u_core/ff_a/Q", "u_core/g1/A", "n_data1", {30, 12}, {42, 16}, 0.210, true, app::PathRole::Data},
        {"u_core/g1/A", "u_core/g1/Y", "n_data2", {42, 16}, {50, 20}, 0.340, false, app::PathRole::Data},
        {"u_core/g1/Y", "u_core/ff_b/D", "n_data3", {50, 20}, {60, 28}, 0.180, true, app::PathRole::Data},
    };
    p.points = {
        {"u_core/ff_a", "dff_1", "Q", "n_data1", 30, 12, 0.250, 0.000, 0.040, -1.0, "r", app::PathRole::Data, false},
        {"u_core/g1", "nand2_1", "A", "n_data1", 42, 16, 0.460, 0.210, 0.055, 0.012, "r", app::PathRole::Data, false},
        {"u_core/g1", "nand2_1", "Y", "n_data3", 50, 20, 0.800, 0.340, 0.060, -1.0, "f", app::PathRole::Data, false},
        {"u_core/ff_b", "dff_1", "D", "n_data3", 60, 28, 0.980, 0.180, 0.062, 0.010, "f", app::PathRole::Data, false},
    };
    return p;
}

static app::TimingPath makeSecondPath() {
    app::TimingPath p;
    p.id = "p2";
    p.kind = "hold";
    p.group = "io";
    p.startpoint = "u_io/rx_ff/Q";
    p.endpoint = "u_io/sync_ff/D";
    p.launchClock = "clk_io";
    p.captureClock = "clk_sys";
    p.delayType = "min";
    p.slackNs = 0.115;
    p.arrivalNs = 0.315;
    p.requiredNs = 0.200;
    p.crpNs = 0.0;
    // Different root nodes, no shared clock branch -> no CRP.
    p.launchClockSegs = {
        {"clk_io", "u_io/rx_ff/CLK", "clk_io_n", {0, 0}, {5, 5}, 0.050, true, app::PathRole::LaunchClock},
    };
    p.captureClockSegs = {
        {"clk_sys", "u_io/sync_ff/CLK", "clk_sys_n", {100, 0}, {90, 5}, 0.045, true, app::PathRole::CaptureClock},
    };
    p.dataSegs = {
        {"u_io/rx_ff/Q", "u_io/sync_ff/D", "io_sync", {5, 5}, {90, 5}, 0.120, true, app::PathRole::Data},
    };
    return p;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    const app::Theme& dark = app::Theme::current();

    const app::TimingPath p1 = makeRichPath();
    const app::TimingPath p2 = makeSecondPath();
    const QList<app::TimingPath> all{p1, p2};

    // 1. CRP detection
    QPointF crpPos;
    const QString crp = app::detectCrpPoint(p1, &crpPos);
    check(crp == "clk_buf0/Y" && crpPos == QPointF(10, 5), "detectCrpPoint locates deepest shared clock branch node and coordinates");
    check(app::detectCrpPoint(p2).isEmpty(), "detectCrpPoint returns empty when launch and capture clocks share no branch");

    // Trivial single-root match with no shared internal branch should not fabricate CRP.
    app::TimingPath pSingleRoot = p2;
    pSingleRoot.launchClockSegs = {{"clk", "lbuf/Y", "cl", {0, 0}, {5, 0}, 0.05, false, app::PathRole::LaunchClock}};
    pSingleRoot.captureClockSegs = {{"clk", "cbuf/Y", "cc", {0, 0}, {8, 0}, 0.05, false, app::PathRole::CaptureClock}};
    check(app::detectCrpPoint(pSingleRoot).isEmpty(), "detectCrpPoint ignores lone root port when clocks diverge immediately");

    // 2. Anchored wildcard filtering (from / through / to / kind / clock)
    QString err;
    bool ok = false;
    auto res = app::filterPaths(all, "u_core/*", {}, {}, {}, {}, &err, &ok);
    check(ok && err.isEmpty() && res.size() == 1 && res[0].id == "p1", "from wildcard crosses '/' (NonPathWildcardConversion)");

    // Must be anchored (partial prefix without * must NOT match).
    res = app::filterPaths(all, "u_core", {}, {}, {}, {}, &err, &ok);
    check(ok && res.isEmpty(), "from filter is anchored (unstarred prefix does not match)");

    res = app::filterPaths(all, {}, "*g1*", {}, {}, {}, &err, &ok);
    check(ok && res.size() == 1 && res[0].id == "p1", "through wildcard matches intermediate cell/pin");

    res = app::filterPaths(all, {}, "io_sync", {}, {}, {}, &err, &ok);
    check(ok && res.size() == 1 && res[0].id == "p2", "through wildcard matches data segment net");

    res = app::filterPaths(all, {}, "clk_buf0/Y", {}, {}, {}, &err, &ok);
    check(ok && res.size() == 1 && res[0].id == "p1", "through wildcard matches clock segment node");

    res = app::filterPaths(all, {}, {}, "*sync_ff/D", "hold", "clk_sys", &err, &ok);
    check(ok && res.size() == 1 && res[0].id == "p2", "combined to/kind/clock filters select hold path");

    res = app::filterPaths(all, {}, {}, {}, "setup", "clk_io", &err, &ok);
    check(ok && res.isEmpty(), "kind + clock mismatch returns empty list");

    res = app::filterPaths(all, {}, {}, {}, {}, "clk_*", &err, &ok);
    check(ok && res.size() == 2, "clock wildcard matches both paths");

    // 3. Invalid filter refusal (fail closed)
    res = app::filterPaths(all, {}, {}, {}, "recovery", {}, &err, &ok);
    check(!ok && res.isEmpty() && err.contains("setup") && err.contains("hold"), "invalid kind is refused with plain-word message");

    // Calling without ok/error still fails closed (returns empty, never silently widens).
    res = app::filterPaths(all, {}, {}, {}, "bogus", {});
    check(res.isEmpty(), "invalid kind without out-params still returns empty list");

    res = app::filterPaths(all, QString("bad") + QChar('\0') + "glob", {}, {}, {}, {}, &err, &ok);
    check(!ok && res.isEmpty() && !err.isEmpty(), "null byte in from wildcard is refused");

    for (const char* badGlob : {"[abc", "[z-a]", "[]"}) {
        res = app::filterPaths(all, QString::fromLatin1(badGlob), {}, {}, {}, {}, &err, &ok);
        check(!ok && res.isEmpty() && !err.isEmpty(), std::string("malformed wildcard '") + badGlob + "' is refused fail-closed");
    }

    // Also test JSON malformed refusal & round trip
    const QJsonObject j1 = p1.toJson();
    app::TimingPath roundTrip;
    check(app::TimingPath::fromJson(j1, &roundTrip, &err) &&
              roundTrip.id == p1.id && roundTrip.launchClock == p1.launchClock &&
              roundTrip.captureClock == p1.captureClock && roundTrip.crpPoint == "clk_buf0/Y" &&
              std::fabs(roundTrip.slackNs - p1.slackNs) < 1e-12 &&
              roundTrip.launchClockSegs.size() == 3 && roundTrip.captureClockSegs.size() == 3 &&
              roundTrip.dataSegs.size() == 3 && roundTrip.points.size() == 4,
          "TimingPath JSON round-trips cleanly with auto-detected CRP");

    // flow_slacks shownPath()-style JSON import
    const QJsonObject shown{
        {"startpoint", "ff0/Q"},
        {"endpoint", "ff1/D"},
        {"group", "reg2reg"},
        {"clock", "clk"},
        {"slack_ns", -0.05},
        {"arrival_ns", 1.25},
        {"required_ns", 1.20},
        {"steps", QJsonArray{
                      QJsonObject{{"instance", "ff0"}, {"cell", "dff"}, {"pin", "Q"}, {"net", "n1"}, {"x_um", 1.0}, {"y_um", 2.0}, {"arrival_ns", 0.2}, {"slew_ns", 0.03}},
                      QJsonObject{{"instance", "ff1"}, {"cell", "dff"}, {"pin", "D"}, {"net", "n1"}, {"x_um", 5.0}, {"y_um", 6.0}, {"arrival_ns", 1.25}, {"slew_ns", 0.05}},
                  }},
    };
    app::TimingPath imported;
    check(app::TimingPath::fromJson(shown, &imported, &err) &&
              imported.launchClock == "clk" && imported.captureClock == "clk" &&
              imported.dataSegs.size() == 1 && imported.delayType == "max" &&
              imported.points.size() == 2 && std::fabs(imported.points[1].incrNs - 1.05) < 1e-9,
          "TimingPath::fromJson accepts flow_slacks shownPath() format and derives incr_ns");

    const std::vector<QJsonObject> badJson = {
        QJsonObject{{"endpoint", "a/D"}, {"slack_ns", 0.1}, {"kind", "invalid"}},
        QJsonObject{{"endpoint", ""}, {"slack_ns", 0.1}},
        QJsonObject{{"endpoint", "a/D"}, {"slack_ns", "not-a-number"}},
        QJsonObject{{"endpoint", "a/D"}, {"slack_ns", 0.1}, {"launch_clock_segs", QJsonArray{QJsonObject{{"from_um", QJsonArray{1.0}}}}}},
        QJsonObject{{"endpoint", "a/D"}, {"slack_ns", 0.1}, {"points", QJsonArray{QJsonObject{{"pin", "D"}, {"role", 42}}}}},
        QJsonObject{{"endpoint", "a/D"}, {"slack_ns", 0.1}, {"data_segs", QJsonArray{QJsonObject{{"from", "a"}, {"to", "b"}, {"role", 7}}}}},
    };
    bool allBadRefused = true;
    for (const QJsonObject& bad : badJson) {
        err.clear();
        app::TimingPath tmp;
        if (app::TimingPath::fromJson(bad, &tmp, &err) || err.isEmpty()) allBadRefused = false;
    }
    check(allBadRefused, "malformed TimingPath JSON entries are refused fail-closed");

    // 4. Widget tests: tabs, summary/clock/data population, CRP row, layout highlight emission, follow selection
    app::PathInspector inspector;
    inspector.resize(760, 620);

    bool apiOk = true;
    for (QPushButton* b : inspector.findChildren<QPushButton*>()) {
        if (b->property("api").toString().isEmpty()) apiOk = false;
    }
    check(apiOk && !inspector.followCheck()->property("api").toString().isEmpty(),
          "all buttons and Follow Selection toggle carry property('api')");

    QList<app::PathOverlaySeg> lastOverlay;
    int overlayCount = 0;
    QObject::connect(&inspector, &app::PathInspector::layoutHighlightRequested, [&](const QList<app::PathOverlaySeg>& segs) {
        lastOverlay = segs;
        ++overlayCount;
    });

    inspector.setPaths(all);
    check(inspector.tabs()->count() == 3 &&
              inspector.tabs()->tabText(0) == "Summary" &&
              inspector.tabs()->tabText(1) == "Clock Path" &&
              inspector.tabs()->tabText(2) == "Data Path",
          "Summary / Clock Path / Data Path tabs exist");
    check(inspector.filteredPaths().size() == 2 && inspector.currentPath() && inspector.currentPath()->id == "p1",
          "setPaths populates table and selects first path");
    check(overlayCount >= 1, "selecting a path emits layoutHighlightRequested");

    bool hasLaunchOv = false, hasCaptureOv = false, hasDataOv = false, hasCrpOv = false;
    for (const app::PathOverlaySeg& s : lastOverlay) {
        if (s.role == app::PathRole::LaunchClock) hasLaunchOv = true;
        if (s.role == app::PathRole::CaptureClock) hasCaptureOv = true;
        if (s.role == app::PathRole::Data) hasDataOv = true;
        if (s.role == app::PathRole::Crp && s.isCrpMarker && s.fromUm == QPointF(10, 5)) hasCrpOv = true;
    }
    check(hasLaunchOv && hasCaptureOv && hasDataOv && hasCrpOv,
          "layoutHighlightRequested includes launch clock, capture clock, data, and CRP marker segments");

    // Verify Summary tab contains launch/capture clock, delay type, slack, CRP
    const auto treeHasText = [](QTreeWidget* t, const QString& needle) {
        for (int i = 0; i < t->topLevelItemCount(); ++i) {
            for (int c = 0; c < t->columnCount(); ++c) {
                if (t->topLevelItem(i)->text(c).contains(needle)) return true;
            }
        }
        return false;
    };
    check(treeHasText(inspector.summaryTree(), "clk_main") &&
              treeHasText(inspector.summaryTree(), "max") &&
              treeHasText(inspector.summaryTree(), "-0.245") &&
              treeHasText(inspector.summaryTree(), "VIOLATED") &&
              treeHasText(inspector.summaryTree(), "clk_buf0/Y") &&
              treeHasText(inspector.summaryTree(), "0.045 ns"),
          "Summary tab displays launch/capture clock, delay type, slack, and CRP details");
    check(inspector.clockTree()->topLevelItemCount() == 7 &&
              treeHasText(inspector.clockTree(), "Launch clock") &&
              treeHasText(inspector.clockTree(), "CRP") &&
              treeHasText(inspector.clockTree(), "Capture clock"),
          "Clock Path tab lists launch segments, CRP marker row, and capture segments");
    check(inspector.dataTree()->topLevelItemCount() == 4 &&
              treeHasText(inspector.dataTree(), "nand2_1") &&
              treeHasText(inspector.dataTree(), "0.340"),
          "Data Path tab lists all data points with cell and delay");

    // Follow Selection toggle
    inspector.setFollowSelection(false);
    inspector.onSelectionChanged({"r", "instance", "u_io/sync_ff", "u_io/sync_ff", {}});
    check(inspector.currentPath()->id == "p1", "Follow Selection off ignores incoming selection updates");
    inspector.setFollowSelection(true);
    inspector.onSelectionChanged({"r", "instance", "u_io/sync_ff", "u_io/sync_ff", {}});
    check(inspector.currentPath()->id == "p2", "Follow Selection on jumps to matching path");
    // Fallback to item.label must work even when a path is already selected (currentIndex_ >= 0).
    inspector.onSelectionChanged({"r", "instance", "opaque_id_no_match", "u_core/ff_a/Q", {}});
    check(inspector.currentPath()->id == "p1", "Follow Selection falls back to item.label when item.id does not match");

    // setFilters with invalid kind must clear stale rows and emit filterError.
    QString emittedFilterErr;
    QObject::connect(&inspector, &app::PathInspector::filterError, [&](const QString& m) { emittedFilterErr = m; });
    inspector.setFilters({}, {}, {}, "recovery", {});
    check(!emittedFilterErr.isEmpty() && !inspector.errorLabel()->isHidden() && inspector.filteredPaths().isEmpty() && !inspector.currentPath(),
          "setFilters with invalid kind fails closed, clears stale table, and emits filterError");

    // UI filter refusal clears selection and displays error banner
    inspector.clearFilters();
    inspector.setFilters("a", {}, {}, "hold", {});
    inspector.kindCombo()->setCurrentIndex(0);
    inspector.fromEdit()->setText(QString("x") + QChar('\0') + "y");
    const bool filterOk = inspector.applyFilter(&err);
    check(!filterOk && !err.isEmpty() && !inspector.errorLabel()->isHidden() && inspector.filteredPaths().isEmpty(),
          "invalid UI filter refuses cleanly and shows error label");
    inspector.clearFilters();
    check(inspector.errorLabel()->isHidden() && inspector.filteredPaths().size() == 2,
          "clearFilters recovers and restores all paths");

    // 5. Offscreen QImage render check: confirm all 4 distinct colours appear in PathDiagramWidget
    inspector.selectPathById("p1");
    app::PathDiagramWidget* diag = inspector.diagram();
    diag->resize(640, 260);
    QImage img(diag->size(), QImage::Format_ARGB32);
    img.fill(Qt::black);
    diag->render(&img);

    const QColor dataCol = app::pathRoleColor(app::PathRole::Data, dark);
    const QColor launchCol = app::pathRoleColor(app::PathRole::LaunchClock, dark);
    const QColor captureCol = app::pathRoleColor(app::PathRole::CaptureClock, dark);
    const QColor crpCol = app::pathRoleColor(app::PathRole::Crp, dark);

    check(dataCol != launchCol && dataCol != captureCol && dataCol != crpCol &&
              launchCol != captureCol && launchCol != crpCol && captureCol != crpCol,
          "all 4 role colours are distinct in dark theme");
    const int nData = countColorNear(img, dataCol);
    const int nLaunch = countColorNear(img, launchCol);
    const int nCapture = countColorNear(img, captureCol);
    const int nCrp = countColorNear(img, crpCol);
    check(nData > 80 && nLaunch > 60 && nCapture > 60 && nCrp > 40,
          "rendered dark diagram contains distinct Data/Launch/Capture/CRP pixels (" +
              std::to_string(nData) + "/" + std::to_string(nLaunch) + "/" +
              std::to_string(nCapture) + "/" + std::to_string(nCrp) + ")");
    check(diag->hasCrpMarker() && diag->tooltipAt(diag->crpMarkerPos()).contains("clk_buf0/Y"),
          "CRP marker position exposes hover tooltip with node name");

    QString clickedName;
    app::PathRole clickedRole = app::PathRole::Data;
    QObject::connect(diag, &app::PathDiagramWidget::nodeClicked, [&](const QString& name, app::PathRole role) {
        clickedName = name;
        clickedRole = role;
    });
    const QPointF crpPt = diag->crpMarkerPos();
    QMouseEvent crpPress(QEvent::MouseButtonPress, crpPt, crpPt, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(diag, &crpPress);
    check(clickedName == "clk_buf0/Y" && clickedRole == app::PathRole::Crp,
          "clicking CRP marker emits nodeClicked with CRP name and role");

    // Light theme render check as well
    app::Theme::apply(qapp, app::Theme::Mode::Light);
    const app::Theme& light = app::Theme::current();
    const QColor lData = app::pathRoleColor(app::PathRole::Data, light);
    const QColor lLaunch = app::pathRoleColor(app::PathRole::LaunchClock, light);
    const QColor lCapture = app::pathRoleColor(app::PathRole::CaptureClock, light);
    const QColor lCrp = app::pathRoleColor(app::PathRole::Crp, light);
    check(lData != lLaunch && lData != lCapture && lData != lCrp &&
              lLaunch != lCapture && lLaunch != lCrp && lCapture != lCrp,
          "all 4 role colours are distinct in light theme");
    QImage lightImg(diag->size(), QImage::Format_ARGB32);
    lightImg.fill(Qt::white);
    diag->render(&lightImg);
    check(hasColorNear(lightImg, lData) &&
              hasColorNear(lightImg, lLaunch) &&
              hasColorNear(lightImg, lCapture) &&
              hasColorNear(lightImg, lCrp),
          "rendered light diagram contains all 4 theme-aware role colours");

    diag->clear();
    check(!diag->hasPath() && !diag->hasCrpMarker(), "PathDiagramWidget::clear resets path and CRP marker state");

    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
