// test_wave_markers: tests all 8 marker kinds (incl. circular geometry and ab_delta between 2 traces),
// all 6 position modes (incl. missing crossing/cursor refusal), every label token + %% + unknown tokens,
// computeIntercepts exact linear interpolation, bindkey tooltips, versioned JSON round-trip + malformed
// refusal, MarkerStore lifecycle, and MarkerCreateDialog live preview (offscreen, no Qt6::Test).
#include "app/wave_markers.h"

#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <string>
#include <vector>

static int g_pass = 0;
static int g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (ok) ++g_pass;
    else ++g_fail;
}

static bool near(double a, double b, double tol = 1e-9) {
    return std::abs(a - b) <= tol * std::max(1.0, std::abs(b));
}

static QString throwsWhy(const std::function<void()>& fn) {
    try {
        fn();
        return {};
    } catch (const std::exception& e) {
        return QString::fromUtf8(e.what());
    }
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    constexpr double kPi = 3.14159265358979323846;

    // Synthetic traces:
    // Trace 0 ("V(out)", strip 0, unit "V"): triangle 0 -> 2 -> 0 -> 2 over x = [0, 1, 2, 3]
    app::PlotTrace t0;
    t0.name = "V(out)";
    t0.strip = 0;
    t0.unit = "V";
    t0.x = {0.0, 1.0, 2.0, 3.0};
    t0.y = {0.0, 2.0, 0.0, 2.0};

    // Trace 1 ("V(ref)", strip 0, unit "V"): linear ramp 1 -> 4 over x = [0, 3]
    app::PlotTrace t1;
    t1.name = "V(ref)";
    t1.strip = 0;
    t1.unit = "V";
    t1.x = {0.0, 3.0};
    t1.y = {1.0, 4.0};

    // Trace 2 ("S11", strip 1, unit ""): complex points on unit circle centered at (0, 0)
    app::PlotTrace t2;
    t2.name = "S11";
    t2.strip = 1;
    t2.unit = "";
    t2.x = {1e6, 2e6, 3e6};
    t2.y = {1.0, 1.0, 1.0};
    t2.z = {{1.0, 0.0}, {0.0, 1.0}, {-1.0, 0.0}};

    // Trace 3 ("I(R0)", strip 0, unit "A"): right axis on strip 0
    app::PlotTrace t3;
    t3.name = "I(R0)";
    t3.strip = 0;
    t3.unit = "A";
    t3.x = {0.0, 3.0};
    t3.y = {0.0, 6.0};

    const std::vector<app::PlotTrace> traces{t0, t1, t2, t3};
    app::MarkerContext ctx;
    ctx.cursorA = 0.5;
    ctx.cursorB = 2.5;
    ctx.maxStrip = 1;

    // ── 1. All 8 marker kinds ──
    {
        // Point
        app::WaveMarker m;
        m.name = "P1";
        m.kind = app::MarkerKind::Point;
        m.trace = 0;
        m.x = 0.25;
        const auto r = app::evaluateMarker(m, traces, ctx);
        check(r.x && near(*r.x, 0.25) && r.y && near(*r.y, 0.5) && r.traceName == "V(out)",
              "point marker interpolates trace 0 at x=0.25 -> y=0.5");
    }
    {
        // Vertical
        app::WaveMarker m;
        m.name = "V1";
        m.kind = app::MarkerKind::Vertical;
        m.x = 1.5;
        const auto r = app::evaluateMarker(m, traces, ctx);
        check(r.x && near(*r.x, 1.5) && r.note.contains("V(out) = 1") && r.note.contains("V(ref) = 2.5"),
              "vertical marker reports x and trace values in note");
    }
    {
        // Horizontal
        app::WaveMarker m;
        m.name = "H1";
        m.kind = app::MarkerKind::Horizontal;
        m.y = 1.5;
        m.strip = 0;
        const auto r = app::evaluateMarker(m, traces, ctx);
        check(r.y && near(*r.y, 1.5), "horizontal marker stores y=1.5");
    }
    {
        // Delta on one trace
        app::WaveMarker m;
        m.name = "D1";
        m.kind = app::MarkerKind::Delta;
        m.trace = 0;
        m.x = 0.5;   // y = 1.0
        m.x2 = 1.0;  // y = 2.0
        const auto r = app::evaluateMarker(m, traces, ctx);
        check(r.dx && near(*r.dx, 0.5) && r.dy && near(*r.dy, 1.0) &&
                  r.slope && near(*r.slope, 2.0) &&
                  r.ratioDb && near(*r.ratioDb, 20.0 * std::log10(2.0), 1e-6),
              "delta marker computes exact dx=0.5, dy=1.0, slope=2.0, ratioDb=+6.02dB");
    }
    {
        // Edge (rising, falling, 2nd rising)
        app::WaveMarker m;
        m.name = "E1";
        m.kind = app::MarkerKind::Edge;
        m.trace = 0;
        m.y = 1.0;
        m.n = 1;
        m.edge = "falling";
        const auto rf = app::evaluateMarker(m, traces, ctx);
        m.n = 2;
        m.edge = "rising";
        const auto rr2 = app::evaluateMarker(m, traces, ctx);
        check(rf.x && near(*rf.x, 1.5) && rf.crossingEdge == "falling" &&
                  rr2.x && near(*rr2.x, 2.5) && rr2.crossingEdge == "rising",
              "edge marker finds falling crossing (x=1.5) and 2nd rising crossing (x=2.5)");
    }
    {
        // Spec (pass and fail with exact crossing)
        app::WaveMarker m;
        m.name = "S1";
        m.kind = app::MarkerKind::Spec;
        m.trace = 0;
        m.y = 1.5;
        m.sense = "max";
        const auto rFail = app::evaluateMarker(m, traces, ctx);
        m.y = 2.5;
        const auto rPass = app::evaluateMarker(m, traces, ctx);
        check(rFail.pass && !*rFail.pass && rFail.x && near(*rFail.x, 0.75) &&
                  rFail.note.contains("fail from 750m") &&
                  rPass.pass && *rPass.pass && !rPass.x && rPass.note.contains("pass"),
              "spec marker detects exact fail point (x=0.75) and pass verdict");
    }
    {
        // Circular on standalone circle (center (1, -1), r = 2, angles 0 -> 90 deg)
        app::WaveMarker mc;
        mc.name = "C1";
        mc.kind = app::MarkerKind::Circular;
        mc.trace = -1;
        mc.centerX = 1.0;
        mc.centerY = -1.0;
        mc.radius = 2.0;
        mc.angleDeg = 0.0;
        mc.angle2Deg = 90.0;
        mc.hasSecondPoint = true;
        const auto r = app::evaluateMarker(mc, traces, ctx);
        check(r.radius && near(*r.radius, 2.0) && r.angleDeg && near(*r.angleDeg, 0.0) &&
                  r.dAngleDeg && near(*r.dAngleDeg, 90.0) &&
                  r.arc && near(*r.arc, kPi) &&
                  r.chord && near(*r.chord, 2.0 * std::sqrt(2.0)) &&
                  r.x && near(*r.x, 3.0) && r.y && near(*r.y, -1.0),
              "circular standalone geometry: center=(1,-1), r=2, arc=pi, chord=2*sqrt(2)");

        // Circular on complex Smith trace (S11 at 1 MHz = (1,0), 2 MHz = (0,1))
        app::WaveMarker ms;
        ms.name = "C2";
        ms.kind = app::MarkerKind::Circular;
        ms.trace = 2;
        ms.x = 1e6;
        ms.x2 = 2e6;
        ms.hasSecondPoint = true;
        const auto rs = app::evaluateMarker(ms, traces, ctx);
        check(rs.radius && near(*rs.radius, 1.0) && rs.angleDeg && near(*rs.angleDeg, 0.0) &&
                  rs.angle2Deg && near(*rs.angle2Deg, 90.0) &&
                  rs.arc && near(*rs.arc, kPi / 2.0) &&
                  rs.chord && near(*rs.chord, std::sqrt(2.0)) &&
                  rs.real && near(*rs.real, 1.0) && rs.imag && near(*rs.imag, 0.0),
              "circular complex Smith trace: r=1, 0->90 deg, arc=pi/2, chord=sqrt(2)");

        // Circular on XY/real trace with zero radius standalone refused
        app::WaveMarker badC;
        badC.name = "CBad";
        badC.kind = app::MarkerKind::Circular;
        badC.trace = -1;
        badC.radius = 0.0;
        check(!throwsWhy([&] { app::evaluateMarker(badC, traces, ctx); }).isEmpty(),
              "circular standalone marker with radius=0 is refused");
    }
    {
        // AB Delta between two distinct traces at different x
        app::WaveMarker ab;
        ab.name = "AB1";
        ab.kind = app::MarkerKind::AbDelta;
        ab.trace = 0;   // V(out) at x=0.5 -> y=1.0
        ab.traceB = 1;  // V(ref) at x=2.0 -> y=3.0
        ab.x = 0.5;
        ab.x2 = 2.0;
        const auto r = app::evaluateMarker(ab, traces, ctx);
        check(r.dx && near(*r.dx, 1.5) && r.dy && near(*r.dy, 2.0) &&
                  r.slope && near(*r.slope, 2.0 / 1.5) &&
                  r.ratioDb && near(*r.ratioDb, 20.0 * std::log10(3.0), 1e-6) &&
                  r.traceName == "V(out) vs V(ref)" && r.traceB == 1,
              "ab_delta between two distinct traces computes dx, dy, slope, ratioDb");

        // AB Delta between two distinct traces at same x -> slope omitted (no inf/NaN)
        ab.x = 1.0;   // V(out)=2.0
        ab.x2 = 1.0;  // V(ref)=2.0
        const auto rSameX = app::evaluateMarker(ab, traces, ctx);
        check(rSameX.dx && near(*rSameX.dx, 0.0) && rSameX.dy && near(*rSameX.dy, 0.0) &&
                  !rSameX.slope.has_value() && rSameX.ratioDb && near(*rSameX.ratioDb, 0.0),
              "ab_delta at same x omits slope cleanly (no inf/NaN) and gives ratioDb=0");

        // AB Delta same trace at two distinct x -> allowed
        ab.traceB = 0;
        ab.x = 0.0;
        ab.x2 = 1.0;
        const auto rSameTr = app::evaluateMarker(ab, traces, ctx);
        check(rSameTr.dx && near(*rSameTr.dx, 1.0) && rSameTr.dy && near(*rSameTr.dy, 2.0) &&
                  !rSameTr.ratioDb.has_value(),  // yA = 0 -> ratioDb omitted cleanly
              "ab_delta same trace distinct x works and omits ratioDb when yA=0");

        // AB Delta same trace AND same x -> refused
        ab.x2 = 0.0;
        check(throwsWhy([&] { app::evaluateMarker(ab, traces, ctx); }).contains("distinct"),
              "ab_delta refuses identical trace and identical x");
    }

    // ── 2. All 6 position modes (incl. missing crossing & missing cursor refusal) ──
    {
        app::WaveMarker m;
        m.name = "PM";
        m.kind = app::MarkerKind::Point;
        m.trace = 0;

        m.mode = app::PositionMode::X;
        m.x = 1.25;
        check(near(*app::evaluateMarker(m, traces, ctx).x, 1.25), "position mode x");

        m.mode = app::PositionMode::YCrossing;
        m.y = 1.0;
        m.n = 3;
        m.edge = "either";
        check(near(*app::evaluateMarker(m, traces, ctx).x, 2.5), "position mode y_crossing (3rd crossing at x=2.5)");

        m.n = 5;
        check(throwsWhy([&] { app::evaluateMarker(m, traces, ctx); }).contains("only 3"),
              "position mode y_crossing refuses missing occurrence");

        m.mode = app::PositionMode::CursorA;
        check(near(*app::evaluateMarker(m, traces, ctx).x, 0.5), "position mode cursor_a");

        m.mode = app::PositionMode::CursorB;
        check(near(*app::evaluateMarker(m, traces, ctx).x, 2.5), "position mode cursor_b");

        app::MarkerContext noCursors;
        check(throwsWhy([&] { app::evaluateMarker(m, traces, noCursors); }).contains("cursor B"),
              "position mode cursor_b refuses when cursor B is unset");

        m.mode = app::PositionMode::Min;
        const auto rMin = app::evaluateMarker(m, traces, ctx);
        check(near(*rMin.x, 0.0) && near(*rMin.y, 0.0), "position mode min finds (0, 0)");

        m.mode = app::PositionMode::Max;
        const auto rMax = app::evaluateMarker(m, traces, ctx);
        check(near(*rMax.x, 1.0) && near(*rMax.y, 2.0), "position mode max finds (1, 2)");
    }

    // ── 3. Label tokens, %% escape, unknown tokens ──
    {
        app::WaveMarker m;
        m.name = "M%x";  // verifies single-pass: %x inside name is NOT re-expanded
        m.kind = app::MarkerKind::Delta;
        app::MarkerReadout r;
        r.traceName = "V(out)";
        r.x = 1.5;
        r.y = 2.0;
        r.dx = 0.5;
        r.dy = 1.0;
        r.slope = 2.0;
        r.radius = 3.0;
        r.angleDeg = 45.0;
        QStringList unk;
        const QString formatted = app::formatMarkerLabel(
            "%% %name|%trace|%x|%y|%dx|%dy|%slope|%radius|%angle|%bogus|50%",
            m, r, 6, &unk);
        const QString expected = QString::fromUtf8("% M%x|V(out)|1.5|2|500m|1|2|3|45\xc2\xb0|%bogus|50%");
        check(formatted == expected && unk == QStringList{"%bogus"},
              "label token formatting handles all 9 tokens, %%, bare %, single-pass %name, and flags %bogus -> got '" +
                  formatted.toStdString() + "'");
    }

    // ── 4. computeIntercepts exact linear interpolation ──
    {
        app::WaveMarker v;
        v.name = "VX";
        v.kind = app::MarkerKind::Vertical;
        v.x = 1.5;

        app::WaveMarker h;
        h.name = "HY";
        h.kind = app::MarkerKind::Horizontal;
        h.y = 1.0;
        h.strip = 0;
        h.axis = 0;

        app::WaveMarker hRight;
        hRight.name = "HR";
        hRight.kind = app::MarkerKind::Horizontal;
        hRight.y = 3.0;
        hRight.strip = 0;
        hRight.axis = 1;

        QStringList warnings;
        const auto hits = app::computeIntercepts({v, h, hRight}, traces, ctx, &warnings);
        // VX at x=1.5 hits t0 (1.0), t1 (2.5), t3 (3.0) [t2 spans 1e6..3e6 so skipped]
        // HY at y=1.0 on (strip 0, axis 0) hits t0 at 0.5 (rising), 1.5 (falling), 2.5 (rising)
        //   (t1 starts at y=1.0 with no prior crossing so 0 crossings)
        // HR at y=3.0 on (strip 0, axis 1) hits t3 at 1.5 (rising)
        bool foundT0 = false, foundT1 = false, foundT3 = false;
        std::vector<double> hCrossT0;
        bool foundHR = false;
        for (const auto& it : hits) {
            if (it.markerName == "VX" && it.trace == 0 && near(it.y, 1.0)) foundT0 = true;
            if (it.markerName == "VX" && it.trace == 1 && near(it.y, 2.5)) foundT1 = true;
            if (it.markerName == "VX" && it.trace == 3 && near(it.y, 3.0)) foundT3 = true;
            if (it.markerName == "HY" && it.trace == 0) hCrossT0.push_back(it.x);
            if (it.markerName == "HR" && it.trace == 3 && near(it.x, 1.5) && it.edge == "rising") foundHR = true;
        }
        check(warnings.isEmpty() && hits.size() == 7 && foundT0 && foundT1 && foundT3 &&
                  hCrossT0.size() == 3 && near(hCrossT0[0], 0.5) && near(hCrossT0[1], 1.5) && near(hCrossT0[2], 2.5) &&
                  foundHR,
              "computeIntercepts computes exact linear values for vertical and crossings for horizontal (both axes)");
    }

    // ── 5. Bindkey tooltips ──
    {
        check(app::markerBindkey(app::MarkerKind::Point) == "M" &&
                  app::markerBindkey(app::MarkerKind::Vertical) == "V" &&
                  app::markerBindkey(app::MarkerKind::Horizontal) == "H" &&
                  app::markerBindkey(app::MarkerKind::Delta) == "D" &&
                  app::markerBindkey(app::MarkerKind::Circular) == "C" &&
                  app::markerBindkey(app::MarkerKind::AbDelta) == "A" &&
                  app::markerTooltip(app::MarkerKind::Point).contains("(M)") &&
                  app::markerTooltip(app::MarkerKind::Circular).contains("(C)") &&
                  app::markerTooltip(app::MarkerKind::AbDelta).contains("(A)"),
              "markerBindkey and markerTooltip expose M/V/H/D/C/A shortcuts");
    }

    // ── 6. Versioned JSON round-trip, malformed refusal, and MarkerStore lifecycle ──
    {
        app::MarkerStore store;
        app::WaveMarker m1;
        m1.kind = app::MarkerKind::Circular;
        m1.trace = 2;
        m1.centerX = 0.1;
        m1.centerY = -0.2;
        m1.x = 1e6;
        m1.x2 = 2e6;
        m1.hasSecondPoint = true;
        m1.labelTemplate = "%name r=%radius a=%angle";
        const QString n1 = store.add(m1, traces, ctx);

        app::WaveMarker m2;
        m2.kind = app::MarkerKind::AbDelta;
        m2.trace = 0;
        m2.traceB = 1;
        m2.mode = app::PositionMode::CursorA;
        m2.mode2 = app::PositionMode::Max;
        const QString n2 = store.add(m2, traces, ctx);
        check(n1 == "M1" && n2 == "M2" && store.size() == 2, "MarkerStore auto-names and validates markers");

        const QByteArray bytes = QJsonDocument(store.toJson()).toJson(QJsonDocument::Compact);
        const app::MarkerStore loaded = app::MarkerStore::fromJson(QJsonDocument::fromJson(bytes).object());
        const app::WaveMarker* lm1 = loaded.find("M1");
        const app::WaveMarker* lm2 = loaded.find("M2");
        check(loaded.size() == 2 && lm1 && lm1->kind == app::MarkerKind::Circular &&
                  near(lm1->centerX, 0.1) && lm1->hasSecondPoint && lm1->labelTemplate == "%name r=%radius a=%angle" &&
                  lm2 && lm2->kind == app::MarkerKind::AbDelta && lm2->traceB == 1 &&
                  lm2->mode == app::PositionMode::CursorA && lm2->mode2 == app::PositionMode::Max,
              "MarkerStore versioned JSON round-trips cleanly");

        // Malformed refusals (unknown version, unknown kind, unknown mode, NaN, Inf, negative radius, unknown key)
        auto base = m1.toJson();
        auto badVer = base; badVer["version"] = 2;
        auto badKind = base; badKind["kind"] = "bogus";
        auto badMode = base; badMode["mode"] = "nearest";
        auto badNan = base; badNan["x"] = std::numeric_limits<double>::quiet_NaN();
        auto badInf = base; badInf["centerX"] = std::numeric_limits<double>::infinity();
        auto badRad = base; badRad["radius"] = -1.0;
        auto badKey = base; badKey["surprise"] = 42;
        check(!throwsWhy([&] { app::WaveMarker::fromJson(badVer); }).isEmpty() &&
                  !throwsWhy([&] { app::WaveMarker::fromJson(badKind); }).isEmpty() &&
                  !throwsWhy([&] { app::WaveMarker::fromJson(badMode); }).isEmpty() &&
                  !throwsWhy([&] { app::WaveMarker::fromJson(badNan); }).isEmpty() &&
                  !throwsWhy([&] { app::WaveMarker::fromJson(badInf); }).isEmpty() &&
                  !throwsWhy([&] { app::WaveMarker::fromJson(badRad); }).isEmpty() &&
                  !throwsWhy([&] { app::WaveMarker::fromJson(badKey); }).isEmpty(),
              "fromJson strictly refuses wrong version, unknown kind/mode/key, NaN/Inf, and negative radius");

        // Atomic loadJson failure preserves existing store contents
        const QJsonObject badStore{{"version", 1}, {"markers", QJsonArray{m1.toJson(), badKind}}};
        check(!throwsWhy([&] { store.loadJson(badStore); }).isEmpty() && store.size() == 2,
              "MarkerStore::loadJson fails atomically without mutating existing markers");

        // forgetTrace removes markers referencing trace 1 (including traceB!) and shifts trace 2 -> 1
        store.forgetTrace(1);
        check(store.size() == 1 && store.find("M1") && store.find("M1")->trace == 1 && !store.find("M2"),
              "MarkerStore::forgetTrace drops traceB references and shifts later trace indices");

        // Legacy Marker round-trip
        app::Marker leg{"L1", "edge", 0, 0, 0, 1.0, 2, 0, 0, "rising", "max"};
        const app::WaveMarker fromLeg = app::WaveMarker::fromLegacyMarker(leg);
        const app::Marker backLeg = fromLeg.toLegacyMarker();
        check(backLeg.name == "L1" && backLeg.kind == "edge" && backLeg.edge == "rising" && backLeg.n == 2,
              "legacy Marker <-> WaveMarker round-trips");
        check(!throwsWhy([&] { m1.toLegacyMarker(); }).isEmpty(),
              "circular WaveMarker refuses lossy conversion to legacy Marker");
    }

    // ── 7. MarkerCreateDialog live preview ──
    {
        app::MarkerCreateDialog dlg(traces, ctx);
        dlg.setName("P_UI");
        dlg.setKind(app::MarkerKind::Point);
        dlg.setTraceA(0);
        dlg.setPositionMode(app::PositionMode::X);
        dlg.setPositionValue("0.5");
        dlg.setLabelTemplate("%name %trace=%y@%x");
        check(dlg.isValid() && dlg.previewText() == "P_UI V(out)=1@500m",
              "MarkerCreateDialog live preview updates for point marker -> '" + dlg.previewText().toStdString() + "'");

        // Unknown token flagged in preview while keeping marker valid
        dlg.setLabelTemplate("%name %wat");
        check(dlg.isValid() && dlg.previewText().contains("%wat") && dlg.previewText().contains("unknown"),
              "MarkerCreateDialog flags unknown token in live preview");

        // AB Delta live preview between two distinct traces
        dlg.setKind(app::MarkerKind::AbDelta);
        dlg.setTraceA(0);
        dlg.setTraceB(1);
        dlg.setPositionMode(app::PositionMode::X);
        dlg.setPositionValue("0.5");
        dlg.setSecondPositionMode(app::PositionMode::X);
        dlg.setSecondPositionValue("2");
        dlg.setLabelTemplate("%name dx=%dx dy=%dy slope=%slope");
        const auto mAb = dlg.marker();
        check(dlg.isValid() && mAb.kind == app::MarkerKind::AbDelta && dlg.previewText().contains("dx=1.5 dy=2"),
              "MarkerCreateDialog live preview updates for ab_delta -> '" + dlg.previewText().toStdString() + "'");

        // Invalid input fails closed in dialog preview
        dlg.setTraceB(0);
        dlg.setSecondPositionValue("0.5");
        check(!dlg.isValid() && dlg.previewText().contains("distinct"),
              "MarkerCreateDialog refuses identical AB delta traces/x");

        // Circular standalone live preview
        dlg.setKind(app::MarkerKind::Circular);
        dlg.setTraceA(-1);
        dlg.setCenter(0.0, 0.0);
        dlg.setRadius(5.0);
        dlg.setAngles(0.0, 180.0, true);
        dlg.setLabelTemplate("%name r=%radius a=%angle");
        check(dlg.isValid() && dlg.previewText() == QString::fromUtf8("P_UI r=5 a=0\xc2\xb0"),
              "MarkerCreateDialog live preview updates for standalone circular marker");
    }

    std::printf("\nTotal: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
