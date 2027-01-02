// test_timing_diagram: tests T8 TimingDiagramSpec + TimingDiagramWidget + SVG/PNG exporters:
// all 5 constraint-driven preset builders validate and round-trip JSON, clock shorthand generator
// checks & refusals, strict fail-closed validation on malformed lane/time/role/version/unknown keys,
// dark vs light QImage pixel checks (distinct pixels for setup vs hold vs fail slack), well-formed
// standalone SVG XML and valid PNG atomic writes (plus bad-path refusal), and hover tooltip hit-testing.
#include "app/theme.h"
#include "app/timing_diagram.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QHelpEvent>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QXmlStreamReader>

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static bool roundTripMatches(const app::TimingDiagramSpec& spec, const std::string& label) {
    QString err;
    if (!spec.validate(&err)) {
        std::printf("    validate failed (%s): %s\n", label.c_str(), err.toUtf8().constData());
        return false;
    }
    const QJsonObject j1 = spec.toJson();
    app::TimingDiagramSpec parsed;
    if (!app::TimingDiagramSpec::fromJson(j1, &parsed, &err)) {
        std::printf("    fromJson failed (%s): %s\n", label.c_str(), err.toUtf8().constData());
        return false;
    }
    const QJsonObject j2 = parsed.toJson();
    if (j1 != j2) {
        std::printf("    JSON mismatch after round-trip (%s)\n", label.c_str());
        return false;
    }
    return true;
}

static int countColorNear(const QImage& img, const QColor& target, int tol = 20) {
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

static bool isValidSvgXml(const QByteArray& bytes, QString* outErr) {
    QXmlStreamReader xr(bytes);
    bool sawSvgRoot = false;
    int elementCount = 0;
    while (!xr.atEnd()) {
        xr.readNext();
        if (xr.isStartElement()) {
            ++elementCount;
            if (elementCount == 1 && xr.name() == QLatin1String("svg")) sawSvgRoot = true;
        }
    }
    if (xr.hasError()) {
        if (outErr) *outErr = xr.errorString();
        return false;
    }
    if (!sawSvgRoot || elementCount < 5) {
        if (outErr) *outErr = "Missing <svg> root or insufficient elements.";
        return false;
    }
    return true;
}

static QJsonObject minimalValidJson() {
    app::TimingDiagramSpec spec;
    spec.title = "Minimal";
    spec.lanes.append({"clk", app::SignalKind::Clock, {{0.0, "0"}, {5.0, "1"}, {10.0, "0"}}});
    spec.lanes.append({"sig", app::SignalKind::Bit, {{0.0, "0"}, {3.0, "x"}, {6.0, "z"}, {8.0, "1"}}});
    spec.regions.append({"sig", 3.0, 6.0, "unc", app::TimingRole::Uncertainty});
    spec.arrows.append({"clk", 5.0, "sig", 8.0, "d", app::TimingRole::Delay, std::nullopt});
    return spec.toJson();
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    const app::Theme& dark = app::Theme::current();

    // 1. All 5 preset builders validate & round-trip JSON cleanly + check real constraint equations
    QString err;
    const auto setupPass = app::makeSetupDiagram({}, &err);
    check(setupPass.has_value() && roundTripMatches(*setupPass, "setup_pass") &&
              setupPass->equation.contains("PASS") && setupPass->equation.contains("= 9.4 ns") &&
              setupPass->equation.contains("arr = 6.7 ns") && setupPass->equation.contains("+2.7 ns"),
          "makeSetupDiagram default passing case computes req=9.4, arr=6.7, slack=+2.7 ns and round-trips JSON");

    app::SetupDiagramParams failSetupParams;
    failSetupParams.dataDelayNs = 9.5;  // arr = 10.0 > req = 9.4 -> slack = -0.6 ns
    const auto setupFail = app::makeSetupDiagram(failSetupParams, &err);
    check(setupFail.has_value() && roundTripMatches(*setupFail, "setup_fail") &&
              setupFail->equation.contains("FAIL") && setupFail->equation.contains("-0.6"),
          "makeSetupDiagram failing case computes slack=-0.6 ns and marks FAIL");

    const auto holdSpec = app::makeHoldDiagram({}, &err);
    check(holdSpec.has_value() && roundTripMatches(*holdSpec, "hold_pass") &&
              holdSpec->equation.contains("PASS") && holdSpec->equation.contains("+0.3"),
          "makeHoldDiagram default computes arr=1.3, req=1.0, slack=+0.3 ns and round-trips JSON");

    app::HoldDiagramParams failHoldParams;
    failHoldParams.dataDelayNs = 0.2;  // arr = 0.6 < req = 1.0 -> slack = -0.4 ns
    const auto holdFail = app::makeHoldDiagram(failHoldParams, &err);
    check(holdFail.has_value() && roundTripMatches(*holdFail, "hold_fail") &&
              holdFail->equation.contains("FAIL") && holdFail->equation.contains("-0.4"),
          "makeHoldDiagram failing case computes slack=-0.4 ns and marks FAIL");

    const auto mcpSpec = app::makeMulticycleDiagram({}, &err);
    check(mcpSpec.has_value() && roundTripMatches(*mcpSpec, "multicycle") &&
              mcpSpec->equation.contains("setup_cap = 2T (10 ns)") && mcpSpec->equation.contains("hold_cap = 0T (0 ns)"),
          "makeMulticycleDiagram (setup=2, hold=1) places setup at 2T and hold at 0T and round-trips JSON");

    const auto fpSpec = app::makeFalsePathDiagram({}, &err);
    check(fpSpec.has_value() && roundTripMatches(*fpSpec, "false_path") &&
              fpSpec->equation.contains("set_false_path"),
          "makeFalsePathDiagram validates and round-trips JSON");

    const auto ioSpec = app::makeInputOutputDelayDiagram({}, &err);
    check(ioSpec.has_value() && roundTripMatches(*ioSpec, "io_delay") &&
              ioSpec->equation.contains("= +3.5 ns (PASS)") && ioSpec->equation.contains("= +3 ns (PASS)"),
          "makeInputOutputDelayDiagram validates equations and round-trips JSON");

    // 2. Clock shorthand generator checks + refusals
    {
        bool ok = false;
        const auto clk = app::makeClockTransitions(10.0, 25.0, 0.4, 2.0, false, &err, &ok);
        // Rising at 2, 12, 22; falling at 6, 16; initial at t=0 is "0".
        check(ok && clk.size() == 6 && clk[0].timeNs == 0.0 && clk[0].value == "0" &&
                  std::fabs(clk[1].timeNs - 2.0) < 1e-9 && clk[1].value == "1" &&
                  std::fabs(clk[2].timeNs - 6.0) < 1e-9 && clk[2].value == "0" &&
                  std::fabs(clk[3].timeNs - 12.0) < 1e-9 && clk[3].value == "1",
              "makeClockTransitions honors period, duty cycle, and phase accurately");

        app::makeClockTransitions(0.0, 10.0, 0.5, 0.0, false, &err, &ok);
        check(!ok && !err.isEmpty(), "makeClockTransitions refuses zero period");
        app::makeClockTransitions(10.0, 10.0, 1.0, 0.0, false, &err, &ok);
        check(!ok && !err.isEmpty(), "makeClockTransitions refuses dutyCycle >= 1");
        app::makeClockTransitions(10.0, 10.0, 0.5, -1.0, false, &err, &ok);
        check(!ok && !err.isEmpty(), "makeClockTransitions refuses negative phase");
        app::makeClockTransitions(1.0, 1000.0, 0.5, 0.0, false, &err, &ok);
        check(!ok && !err.isEmpty(), "makeClockTransitions refuses > 500 cycles");
    }

    // Preset builder refusals
    {
        app::SetupDiagramParams badSetup;
        badSetup.setupTimeNs = 20.0;
        check(!app::makeSetupDiagram(badSetup, &err).has_value() && !err.isEmpty(),
              "makeSetupDiagram refuses setup time producing negative required time");
        app::MulticycleDiagramParams badMcp;
        badMcp.setupCycles = 2;
        badMcp.holdCycles = 3;
        check(!app::makeMulticycleDiagram(badMcp, &err).has_value() && !err.isEmpty(),
              "makeMulticycleDiagram refuses holdCycles > setupCycles");
        app::InputOutputDelayDiagramParams badIo;
        badIo.outputDelayMaxNs = 12.0;
        check(!app::makeInputOutputDelayDiagram(badIo, &err).has_value() && !err.isEmpty(),
              "makeInputOutputDelayDiagram refuses outputDelayMaxNs > periodNs");
    }

    // 3. Strict fail-closed validation & JSON refusal checks
    {
        app::TimingDiagramSpec out;
        auto expectRefused = [&](const QJsonObject& bad, const std::string& what) {
            QString e;
            const bool ok = app::TimingDiagramSpec::fromJson(bad, &out, &e);
            check(!ok && !e.isEmpty(), what);
        };

        QJsonObject badVer = minimalValidJson();
        badVer.insert("version", 2);
        expectRefused(badVer, "refuses unsupported schema version 2");

        QJsonObject fracVer = minimalValidJson();
        fracVer.insert("version", 1.5);
        expectRefused(fracVer, "refuses fractional schema version 1.5");

        QJsonObject unknownTop = minimalValidJson();
        unknownTop.insert("extra", 123);
        expectRefused(unknownTop, "refuses unknown top-level key");

        QJsonObject unknownLaneKey = minimalValidJson();
        QJsonArray lanes = unknownLaneKey.value("lanes").toArray();
        QJsonObject l0 = lanes[0].toObject();
        l0.insert("bogus", true);
        lanes[0] = l0;
        unknownLaneKey.insert("lanes", lanes);
        expectRefused(unknownLaneKey, "refuses unknown key inside lane object");

        QJsonObject unknownArrowLane = minimalValidJson();
        QJsonArray arrows = unknownArrowLane.value("arrows").toArray();
        QJsonObject a0 = arrows[0].toObject();
        a0.insert("to_lane", "no_such_lane");
        arrows[0] = a0;
        unknownArrowLane.insert("arrows", arrows);
        expectRefused(unknownArrowLane, "refuses arrow referencing unknown lane");

        QJsonObject unknownRegionLane = minimalValidJson();
        QJsonArray regs = unknownRegionLane.value("regions").toArray();
        QJsonObject r0 = regs[0].toObject();
        r0.insert("lane", "ghost");
        regs[0] = r0;
        unknownRegionLane.insert("regions", regs);
        expectRefused(unknownRegionLane, "refuses region referencing unknown lane");

        QJsonObject negTime = minimalValidJson();
        QJsonArray aNeg = negTime.value("arrows").toArray();
        QJsonObject aNeg0 = aNeg[0].toObject();
        aNeg0.insert("from_time_ns", -0.5);
        aNeg[0] = aNeg0;
        negTime.insert("arrows", aNeg);
        expectRefused(negTime, "refuses negative arrow time");

        QJsonObject endBeforeStart = minimalValidJson();
        QJsonArray rRev = endBeforeStart.value("regions").toArray();
        QJsonObject rRev0 = rRev[0].toObject();
        rRev0.insert("start_ns", 7.0);
        rRev0.insert("end_ns", 4.0);
        rRev[0] = rRev0;
        endBeforeStart.insert("regions", rRev);
        expectRefused(endBeforeStart, "refuses region with end_ns < start_ns");

        QJsonObject badRole = minimalValidJson();
        QJsonArray aRole = badRole.value("arrows").toArray();
        QJsonObject aRole0 = aRole[0].toObject();
        aRole0.insert("role", "skew");
        aRole[0] = aRole0;
        badRole.insert("arrows", aRole);
        expectRefused(badRole, "refuses unknown timing role");

        QJsonObject badKind = minimalValidJson();
        QJsonArray lKind = badKind.value("lanes").toArray();
        QJsonObject lKind0 = lKind[0].toObject();
        lKind0.insert("kind", "analog");
        lKind[0] = lKind0;
        badKind.insert("lanes", lKind);
        expectRefused(badKind, "refuses unknown signal kind");

        QJsonObject badBitVal = minimalValidJson();
        QJsonArray lBit = badBitVal.value("lanes").toArray();
        QJsonObject lBit1 = lBit[1].toObject();
        lBit1.insert("transitions", QJsonArray{QJsonObject{{"time_ns", 0.0}, {"value", "maybe"}}});
        lBit[1] = lBit1;
        badBitVal.insert("lanes", lBit);
        expectRefused(badBitVal, "refuses non-logic value on bit lane");

        QJsonObject dupLane = minimalValidJson();
        QJsonArray lDup = dupLane.value("lanes").toArray();
        lDup.append(lDup[0]);
        dupLane.insert("lanes", lDup);
        expectRefused(dupLane, "refuses duplicate lane names");

        QJsonObject shortDur = minimalValidJson();
        shortDur.insert("duration_ns", 4.0);
        expectRefused(shortDur, "refuses duration_ns shorter than latest event");

        // Direct validate() check for NaN / Inf (not representable in JSON)
        app::TimingDiagramSpec nanSpec = *setupPass;
        nanSpec.arrows[0].toTimeNs = std::numeric_limits<double>::quiet_NaN();
        check(!nanSpec.validate(&err) && !err.isEmpty(), "validate() refuses NaN arrow time");

        app::TimingDiagramSpec infSpec = *setupPass;
        infSpec.regions[0].endNs = std::numeric_limits<double>::infinity();
        check(!infSpec.validate(&err) && !err.isEmpty(), "validate() refuses Inf region time");

        app::TimingDiagramSpec emptyLanes;
        check(!emptyLanes.validate(&err) && !err.isEmpty(), "validate() refuses spec with no lanes");
    }

    // 4. Dark vs Light QImage pixel checks (distinct pixels for setup vs hold vs fail slack)
    {
        app::TimingDiagramWidget widget;
        widget.resize(760, 320);

        const QColor darkSetupCol = app::timingRoleColor(app::TimingRole::Setup, std::nullopt, dark);
        const QColor darkHoldCol = app::timingRoleColor(app::TimingRole::Hold, std::nullopt, dark);
        const QColor darkFailCol = app::timingRoleColor(app::TimingRole::Slack, false, dark);
        check(darkSetupCol != darkHoldCol && darkSetupCol != darkFailCol && darkHoldCol != darkFailCol,
              "role colors for setup, hold, and fail slack are distinct in dark theme");

        check(widget.setSpec(*setupFail, &err), "widget loads failing setup diagram");
        const QImage darkSetupImg = widget.renderToImage({760, 320});
        const int darkSetupPx = countColorNear(darkSetupImg, darkSetupCol);
        const int darkFailPx = countColorNear(darkSetupImg, darkFailCol);
        const int darkHoldOnSetup = countColorNear(darkSetupImg, darkHoldCol);
        check(darkSetupPx > 80 && darkFailPx > 80 && darkSetupPx > darkHoldOnSetup,
              "dark failing setup diagram renders distinct setup cyan and fail-slack red pixels (setup=" +
                  std::to_string(darkSetupPx) + ", fail=" + std::to_string(darkFailPx) +
                  ", hold=" + std::to_string(darkHoldOnSetup) + ")");

        check(widget.setSpec(*holdSpec, &err), "widget loads hold diagram");
        const QImage darkHoldImg = widget.renderToImage({760, 320});
        const int darkHoldPx = countColorNear(darkHoldImg, darkHoldCol);
        check(darkHoldPx > 80,
              "dark hold diagram renders distinct amber hold pixels (hold=" + std::to_string(darkHoldPx) + ")");

        // Switch to Light theme and confirm background flips and setup/hold/fail pixels remain distinct
        app::Theme::apply(qapp, app::Theme::Mode::Light);
        const app::Theme& light = app::Theme::current();
        check(widget.setSpec(*setupFail, &err), "widget reloads failing setup diagram in light theme");
        const QImage lightSetupImg = widget.renderToImage({760, 320});
        check(darkSetupImg.pixelColor(2, 2) != lightSetupImg.pixelColor(2, 2),
              "light and dark themes render distinct canvas backgrounds");
        const int lightSetupPx = countColorNear(lightSetupImg, app::timingRoleColor(app::TimingRole::Setup, std::nullopt, light));
        const int lightFailPx = countColorNear(lightSetupImg, app::timingRoleColor(app::TimingRole::Slack, false, light));
        check(lightSetupPx > 50 && lightFailPx > 50,  // (how many is the font's too)
             
              "light failing setup diagram renders distinct setup and fail-slack pixels (setup=" +
                  std::to_string(lightSetupPx) + ", fail=" + std::to_string(lightFailPx) + ")");

        check(widget.setSpec(*holdSpec, &err), "widget loads hold diagram in light theme");
        const QImage lightHoldImg = widget.renderToImage({760, 320});
        const int lightHoldPx = countColorNear(lightHoldImg, app::timingRoleColor(app::TimingRole::Hold, std::nullopt, light));
        check(lightHoldPx > 80,
              "light hold diagram renders distinct hold pixels (hold=" + std::to_string(lightHoldPx) + ")");
    }

    // 5. SVG XML export + PNG export + bad-path refusal (atomic writes)
    {
        QTemporaryDir tmp;
        check(tmp.isValid(), "created temporary export directory");
        app::TimingDiagramWidget widget;
        widget.resize(800, 340);
        // Empty widget export refused
        check(!widget.exportSvg(tmp.filePath("empty.svg"), {}, &err) && !err.isEmpty(),
              "exportSvg refuses when no spec is loaded");
        check(!widget.exportPng(tmp.filePath("empty.png"), {}, &err) && !err.isEmpty(),
              "exportPng refuses when no spec is loaded");

        check(widget.setSpec(*mcpSpec, &err), "widget loads multicycle diagram for export");
        const QString svgPath = tmp.filePath("mcp.svg");
        const QString pngPath = tmp.filePath("mcp.png");
        check(widget.exportSvg(svgPath, {800, 340}, &err), "exportSvg writes valid multicycle SVG file");
        QFile sf(svgPath);
        sf.open(QIODevice::ReadOnly);
        const QByteArray svgBytes = sf.readAll();
        QString xmlErr;
        check(svgBytes.size() > 500 && isValidSvgXml(svgBytes, &xmlErr) && svgBytes.contains("Multicycle Path"),
              "exported SVG is well-formed non-empty XML containing diagram content");

        check(widget.exportPng(pngPath, {800, 340}, &err), "exportPng writes PNG file");
        QImage reloaded(pngPath);
        check(!reloaded.isNull() && reloaded.size() == QSize(800, 340),
              "exported PNG reloads cleanly at exact requested dimensions");

        // Export x/z hatching SVG check
        app::TimingDiagramSpec xzSpec;
        check(app::TimingDiagramSpec::fromJson(minimalValidJson(), &xzSpec, &err), "loaded x/z hatching spec");
        const QString xzSvg = app::timingDiagramToSvg(xzSpec, {640, 260}, app::Theme::current(), &err);
        check(isValidSvgXml(xzSvg.toUtf8(), &xmlErr) && xzSvg.contains("hatchX") && xzSvg.contains("hatchZ"),
              "SVG export emits valid XML with x/z hatch patterns");

        // Bad paths and invalid explicit sizes refused
        const QString badPath = tmp.filePath("no_such_dir/out.svg");
        check(!widget.exportSvg(badPath, {800, 340}, &err) && !err.isEmpty(),
              "exportSvg fails closed on non-existent parent directory");
        check(!widget.exportPng(tmp.filePath("no_such_dir/out.png"), {800, 340}, &err) && !err.isEmpty(),
              "exportPng fails closed on non-existent parent directory");
        check(!widget.exportSvg(tmp.filePath("bad_size.svg"), {0, 200}, &err) && !err.isEmpty(),
              "exportSvg fails closed on zero width");
        check(!widget.exportPng(tmp.filePath("bad_size.png"), {200, -10}, &err) && !err.isEmpty(),
              "exportPng fails closed on negative height");
    }

    // 6. Hover tooltip hit-testing over arrows and regions (including MouseMove + QHelpEvent::ToolTip)
    {
        app::TimingDiagramWidget widget;
        widget.resize(760, 320);
        check(widget.setSpec(*setupPass, &err), "widget loads setup diagram for hit-testing");

        int arrowHits = 0;
        int regionHits = 0;
        QPointF sampleArrowPt;
        QPointF sampleRegionPt;
        for (int y = 0; y < widget.height(); y += 4) {
            for (int x = 0; x < widget.width(); x += 4) {
                const app::TimingHit h = widget.hitTest({double(x), double(y)});
                if (h.kind == app::TimingHit::Kind::Arrow && !h.tooltip.isEmpty()) {
                    ++arrowHits;
                    if (sampleArrowPt.isNull()) sampleArrowPt = {double(x), double(y)};
                } else if (h.kind == app::TimingHit::Kind::Region && !h.tooltip.isEmpty()) {
                    ++regionHits;
                    if (sampleRegionPt.isNull()) sampleRegionPt = {double(x), double(y)};
                }
            }
        }
        check(arrowHits > 0 && regionHits > 0,
              "hitTest finds both arrow and region targets (arrows=" + std::to_string(arrowHits) +
                  ", regions=" + std::to_string(regionHits) + ")");

        QMouseEvent mv(QEvent::MouseMove, sampleArrowPt, sampleArrowPt, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&widget, &mv);
        check(!widget.toolTip().isEmpty() && widget.tooltipAt(sampleArrowPt) == widget.toolTip(),
              "mouseMoveEvent updates widget tooltip for hovered arrow");

        QHelpEvent help(QEvent::ToolTip, sampleRegionPt.toPoint(), sampleRegionPt.toPoint());
        check(QApplication::sendEvent(&widget, &help) && widget.tooltipAt(sampleRegionPt).contains("ns"),
              "QHelpEvent::ToolTip is accepted over hovered region with nanosecond details");

        const app::TimingHit miss = widget.hitTest({2.0, 2.0});
        check(miss.kind == app::TimingHit::Kind::None && miss.tooltip.isEmpty(),
              "hitTest returns None in empty border margin");
    }

    // Also test setSpec refusal preserves existing spec
    {
        app::TimingDiagramWidget widget;
        check(widget.setSpec(*setupPass, &err), "widget accepts valid spec");
        app::TimingDiagramSpec invalid;
        check(!widget.setSpec(invalid, &err) && widget.hasSpec() && widget.spec().title == setupPass->title,
              "setSpec refuses invalid spec without clobbering existing spec");
        widget.clear();
        check(!widget.hasSpec(), "clear() resets widget cleanly");
    }

    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
