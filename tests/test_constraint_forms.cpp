// test_constraint_forms: verifies all 10 SDC constraint kinds (validation, fail-closed refusals,
// SDC emission + Tcl quoting checked in tclsh when available, strict schema v1 JSON round-trip),
// ConstraintFormDialog live keystroke updates and OK gating, and offscreen QImage waveform rendering
// proving every constraint kind paints distinct non-blank geometry that responds to edits.
#include "app/constraint_forms.h"
#include "app/theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

static int g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static int diffPixels(const QImage& a, const QImage& b) {
    if (a.size() != b.size()) return -1;
    int diff = 0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            if (a.pixel(x, y) != b.pixel(x, y)) ++diff;
        }
    }
    return diff;
}

static int nonBackgroundPixels(const QImage& img, QRgb bg) {
    int count = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            if (img.pixel(x, y) != bg) ++count;
        }
    }
    return count;
}

static QImage renderWaveform(const app::TimingConstraint& c, const QSize& sz = {580, 224}) {
    app::ConstraintWaveformWidget w;
    w.resize(sz);
    w.setConstraint(c);
    QImage img(sz, QImage::Format_ARGB32);
    img.fill(app::Theme::current().canvas);
    w.render(&img);
    return img;
}

static bool runTclParseCheck(const std::vector<std::pair<std::string, QString>>& scripts, QString* details) {
    const QString tclsh = QStandardPaths::findExecutable("tclsh");
    if (tclsh.isEmpty()) {
        if (details) *details = "tclsh unavailable; skipped";
        return true;
    }
    QString program =
        "set ::parsed_log {}\n"
        "proc get_ports {args} { return [list PORTS $args] }\n"
        "proc get_pins {args} { return [list PINS $args] }\n"
        "proc get_clocks {args} { return [list CLOCKS $args] }\n"
        "proc get_cells {args} { return [list CELLS $args] }\n"
        "proc get_nets {args} { return [list NETS $args] }\n"
        "proc create_clock {args} { lappend ::parsed_log [list create_clock $args] }\n"
        "proc create_generated_clock {args} { lappend ::parsed_log [list create_generated_clock $args] }\n"
        "proc set_input_delay {args} { lappend ::parsed_log [list set_input_delay $args] }\n"
        "proc set_output_delay {args} { lappend ::parsed_log [list set_output_delay $args] }\n"
        "proc set_false_path {args} { lappend ::parsed_log [list set_false_path $args] }\n"
        "proc set_multicycle_path {args} { lappend ::parsed_log [list set_multicycle_path $args] }\n"
        "proc set_max_delay {args} { lappend ::parsed_log [list set_max_delay $args] }\n"
        "proc set_min_delay {args} { lappend ::parsed_log [list set_min_delay $args] }\n"
        "proc set_clock_groups {args} { lappend ::parsed_log [list set_clock_groups $args] }\n"
        "proc set_clock_uncertainty {args} { lappend ::parsed_log [list set_clock_uncertainty $args] }\n";
    for (const auto& [label, sdc] : scripts) {
        Q_UNUSED(label);
        program += sdc + "\n";
    }
    program += "puts [llength $::parsed_log]\n";
    program += "set last [lindex $::parsed_log end]\n";
    program += "set last_args [lindex $last 1]\n";
    program += "puts \"NAME=[lindex $last_args 1]\"\n";
    program += "set port_col [lindex $last_args end]\n";
    program += "foreach p [lindex $port_col 1 0] { puts \"PORT=$p\" }\n";

    QProcess proc;
    proc.start(tclsh, {});
    if (!proc.waitForStarted(5000)) {
        if (details) *details = "failed to start tclsh";
        return false;
    }
    proc.write(program.toUtf8());
    proc.closeWriteChannel();
    if (!proc.waitForFinished(10000)) {
        if (details) *details = "tclsh timed out";
        return false;
    }
    const QString out = QString::fromUtf8(proc.readAllStandardOutput()).remove('\r');
    const QString err = QString::fromUtf8(proc.readAllStandardError());
    if (details) *details = out + err;
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

static bool verifyRoundTrip(const app::TimingConstraint& orig, const std::string& label) {
    QString err;
    const bool valid = orig.validate(&err);
    check(valid, label + " validate()");
    if (!valid) {
        std::printf("    error: %s\n", err.toUtf8().constData());
        return false;
    }
    const QJsonObject json = orig.toJson(&err);
    check(!json.isEmpty() && json.value("version").toInt() == app::kConstraintSchemaVersion,
          label + " toJson() schema version 1");
    const QByteArray bytes = QJsonDocument(json).toJson(QJsonDocument::Compact);
    const QJsonObject reparsedObj = QJsonDocument::fromJson(bytes).object();
    app::TimingConstraint restored;
    const bool parsed = app::TimingConstraint::fromJson(reparsedObj, &restored, &err);
    check(parsed && restored == orig, label + " fromJson() exact round-trip");
    if (!parsed) std::printf("    error: %s\n", err.toUtf8().constData());
    check(restored.toSdc(&err) == orig.toSdc(&err), label + " SDC identical after JSON round-trip");

    // Unknown key must be refused without overwriting `restored`
    QJsonObject bad = json;
    bad.insert("unexpected_key", 123);
    app::TimingConstraint untouched = orig;
    const bool rejected = !app::TimingConstraint::fromJson(bad, &untouched, &err);
    check(rejected && !err.isEmpty() && untouched == orig, label + " rejects unknown JSON key");
    return valid && parsed && rejected;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);

    const double qnan = std::numeric_limits<double>::quiet_NaN();
    const double pinf = std::numeric_limits<double>::infinity();
    const double ninf = -std::numeric_limits<double>::infinity();

    std::printf("1. Enum parsing & all 10 default constraints\n");
    {
        app::ConstraintKind parsedKind = app::ConstraintKind::CreateClock;
        check(!app::parseConstraintKind("bogus", &parsedKind), "parseConstraintKind refuses unknown name");
        check(app::allConstraintKinds().size() == 10, "allConstraintKinds returns 10 kinds");
        for (app::ConstraintKind k : app::allConstraintKinds()) {
            const QString name = app::constraintKindName(k);
            check(app::parseConstraintKind(name, &parsedKind) && parsedKind == k,
                  "parseConstraintKind round-trips " + name.toStdString());
            const app::TimingConstraint def = app::TimingConstraint::makeDefault(k);
            verifyRoundTrip(def, "default " + name.toStdString());
        }
    }

    std::printf("2. Exact SDC emission for all 10 kinds\n");
    std::vector<std::pair<std::string, QString>> tclBatch;
    {
        QString err;

        // 1. CreateClock
        app::TimingConstraint cc;
        cc.kind = app::ConstraintKind::CreateClock;
        cc.name = "core_clk";
        cc.ports = {"clk_in"};
        cc.period = 8.0;
        cc.useWaveform = true;
        cc.riseEdge = 1.0;
        cc.fallEdge = 4.0;
        const QString ccSdc = cc.toSdc(&err);
        check(ccSdc == "create_clock -name core_clk -period 8 -waveform {1 4} [get_ports {clk_in}]",
              "CreateClock SDC exact");
        tclBatch.push_back({"cc", ccSdc});

        // 2. GeneratedClock
        app::TimingConstraint gc;
        gc.kind = app::ConstraintKind::GeneratedClock;
        gc.name = "clk_3x2";
        gc.sourceKind = app::PathObjectKind::Ports;
        gc.sourcePin = "clk_in";
        gc.targetKind = app::PathObjectKind::Pins;
        gc.ports = {"u_pll/out[0]"};
        gc.masterClock = "core_clk";
        gc.hasDivideBy = true;
        gc.divideBy = 2;
        gc.hasMultiplyBy = true;
        gc.multiplyBy = 3;
        gc.invert = true;
        const QString gcSdc = gc.toSdc(&err);
        check(gcSdc == "create_generated_clock -name clk_3x2 -source [get_ports {clk_in}] -master_clock core_clk -divide_by 2 -multiply_by 3 -invert [get_pins {u_pll/out[0]}]",
              "GeneratedClock SDC exact");
        tclBatch.push_back({"gc", gcSdc});
        verifyRoundTrip(gc, "custom generated_clock");

        // 3. InputDelay (including negative delay!)
        app::TimingConstraint id;
        id.kind = app::ConstraintKind::InputDelay;
        id.clock = "core_clk";
        id.ports = {"din[0]", "din[1]"};
        id.delay = -0.25;
        id.delayBound = app::DelayBound::Min;
        id.clockEdge = app::ClockEdge::Fall;
        id.addDelay = true;
        const QString idSdc = id.toSdc(&err);
        check(idSdc == "set_input_delay -clock core_clk -clock_fall -min -add_delay -0.25 [get_ports {din[0] din[1]}]",
              "InputDelay SDC exact (fall, min, negative, add_delay)");
        tclBatch.push_back({"id", idSdc});
        verifyRoundTrip(id, "custom input_delay");

        // 4. OutputDelay
        app::TimingConstraint od;
        od.kind = app::ConstraintKind::OutputDelay;
        od.clock = "core_clk";
        od.ports = {"dout[3:0]"};
        od.delay = 1.75;
        od.delayBound = app::DelayBound::Max;
        const QString odSdc = od.toSdc(&err);
        check(odSdc == "set_output_delay -clock core_clk -max 1.75 [get_ports {dout[3:0]}]",
              "OutputDelay SDC exact");
        tclBatch.push_back({"od", odSdc});
        verifyRoundTrip(od, "custom output_delay");

        // 5. FalsePath
        app::TimingConstraint fp;
        fp.kind = app::ConstraintKind::FalsePath;
        fp.fromKind = app::PathObjectKind::Clocks;
        fp.from = {"clk_a"};
        fp.throughKind = app::PathObjectKind::Pins;
        fp.through = {"u_mux/Y"};
        fp.toKind = app::PathObjectKind::Ports;
        fp.to = {"test_out"};
        const QString fpSdc = fp.toSdc(&err);
        check(fpSdc == "set_false_path -from [get_clocks {clk_a}] -through [get_pins {u_mux/Y}] -to [get_ports {test_out}]",
              "FalsePath SDC exact");
        tclBatch.push_back({"fp", fpSdc});
        verifyRoundTrip(fp, "custom false_path");

        // 6. MulticyclePath (setup + hold emits 2 lines)
        app::TimingConstraint mc;
        mc.kind = app::ConstraintKind::MulticyclePath;
        mc.fromKind = app::PathObjectKind::Clocks;
        mc.from = {"clk_a"};
        mc.toKind = app::PathObjectKind::Clocks;
        mc.to = {"clk_b"};
        mc.hasSetupCycles = true;
        mc.setupCycles = 3;
        mc.hasHoldCycles = true;
        mc.holdCycles = 2;
        mc.referenceEdge = app::MulticycleEdge::End;
        const QString mcSdc = mc.toSdc(&err);
        check(mcSdc ==
                  "set_multicycle_path -setup -end -from [get_clocks {clk_a}] -to [get_clocks {clk_b}] 3\n"
                  "set_multicycle_path -hold -end -from [get_clocks {clk_a}] -to [get_clocks {clk_b}] 2",
              "MulticyclePath SDC exact (setup + hold)");
        tclBatch.push_back({"mc", mcSdc});
        verifyRoundTrip(mc, "custom multicycle_path");

        // 7. MaxDelay
        app::TimingConstraint mx;
        mx.kind = app::ConstraintKind::MaxDelay;
        mx.ignoreClockLatency = true;
        mx.fromKind = app::PathObjectKind::Ports;
        mx.from = {"async_in"};
        mx.toKind = app::PathObjectKind::Pins;
        mx.to = {"u_sync/D"};
        mx.delay = 4.25;
        const QString mxSdc = mx.toSdc(&err);
        check(mxSdc == "set_max_delay -ignore_clock_latency -from [get_ports {async_in}] -to [get_pins {u_sync/D}] 4.25",
              "MaxDelay SDC exact");
        tclBatch.push_back({"mx", mxSdc});
        verifyRoundTrip(mx, "custom max_delay");

        // 8. MinDelay
        app::TimingConstraint mn;
        mn.kind = app::ConstraintKind::MinDelay;
        mn.fromKind = app::PathObjectKind::Ports;
        mn.from = {"a"};
        mn.toKind = app::PathObjectKind::Ports;
        mn.to = {"b"};
        mn.delay = 0.0;
        const QString mnSdc = mn.toSdc(&err);
        check(mnSdc == "set_min_delay -from [get_ports {a}] -to [get_ports {b}] 0",
              "MinDelay SDC exact (zero delay allowed)");
        tclBatch.push_back({"mn", mnSdc});
        verifyRoundTrip(mn, "custom min_delay");

        // 9. ClockGroups
        app::TimingConstraint cg;
        cg.kind = app::ConstraintKind::ClockGroups;
        cg.name = "async_domains";
        cg.groupRelation = app::ClockGroupRelation::LogicallyExclusive;
        cg.allowPaths = true;
        cg.clockGroups = {{"clk_a", "clk_a2"}, {"clk_b"}, {"clk_c"}};
        const QString cgSdc = cg.toSdc(&err);
        check(cgSdc ==
                  "set_clock_groups -name async_domains -logically_exclusive -allow_paths "
                  "-group [get_clocks {clk_a clk_a2}] -group [get_clocks {clk_b}] -group [get_clocks {clk_c}]",
              "ClockGroups SDC exact");
        tclBatch.push_back({"cg", cgSdc});
        verifyRoundTrip(cg, "custom clock_groups");

        // 10. ClockUncertainty (both intra-clock and inter-clock)
        app::TimingConstraint cu;
        cu.kind = app::ConstraintKind::ClockUncertainty;
        cu.interClock = true;
        cu.from = {"clk_a"};
        cu.to = {"clk_b"};
        cu.hasSetupUncertainty = true;
        cu.setupUncertainty = 0.2;
        cu.hasHoldUncertainty = true;
        cu.holdUncertainty = 0.08;
        const QString cuSdc = cu.toSdc(&err);
        check(cuSdc ==
                  "set_clock_uncertainty -setup 0.2 -from [get_clocks {clk_a}] -to [get_clocks {clk_b}]\n"
                  "set_clock_uncertainty -hold 0.08 -from [get_clocks {clk_a}] -to [get_clocks {clk_b}]",
              "ClockUncertainty inter-clock SDC exact");
        tclBatch.push_back({"cu", cuSdc});
        verifyRoundTrip(cu, "custom inter-clock uncertainty");

        // Special Tcl quoting test (spaces, $, [exit 1], quotes, braces, semicolon, backslash)
        app::TimingConstraint nasty;
        nasty.kind = app::ConstraintKind::CreateClock;
        nasty.name = "my clk $x [exit 1];\"a{b";
        nasty.ports = {"port space", "bad$var", "unbal{brace", "cmd[exit 1];z", "slash\\end"};
        nasty.period = 12.5;
        const QString nastySdc = nasty.toSdc(&err);
        check(!nastySdc.isEmpty() && nastySdc.contains("\\$x") && nastySdc.contains("\\[exit 1\\]"),
              "Special Tcl characters are escaped safely");
        tclBatch.push_back({"nasty", nastySdc});
        verifyRoundTrip(nasty, "special-char quoted clock");
    }

    std::printf("3. Tcl syntax & injection safety via tclsh\n");
    {
        QString details;
        const bool tclOk = runTclParseCheck(tclBatch, &details);
        check(tclOk, "tclsh parses every emitted SDC line (including nasty quoting without executing [exit 1])");
        if (!tclOk) {
            std::printf("    tclsh output:\n%s\n", details.toUtf8().constData());
        } else {
            // Confirm expected command count (10 kinds + 2 multi-line extras + 1 nasty = 13 commands)
            const QString firstLine = details.section('\n', 0, 0).trimmed();
            const bool skipped = details.contains("skipped");
            const QStringList lines = details.split('\n');
            check(skipped || firstLine == "13", "tclsh parsed all 13 SDC commands cleanly");
            check(skipped || (lines.contains(QString("NAME=my clk $x [exit 1];\"a{b")) &&
                              lines.contains(QString("PORT=port space")) &&
                              lines.contains(QString("PORT=bad$var")) &&
                              lines.contains(QString("PORT=unbal{brace")) &&
                              lines.contains(QString("PORT=cmd[exit 1];z")) &&
                              lines.contains(QString("PORT=slash\\end"))),
                  "tclsh decoded special-char clock name and all 5 nasty ports verbatim");
        }
    }

    std::printf("4. Strict fail-closed validation & JSON refusal checks\n");
    {
        QString err;
        auto expectInvalid = [&](const app::TimingConstraint& c, const std::string& what) {
            err.clear();
            const bool ok = c.validate(&err);
            const QString sdc = c.toSdc(&err);
            check(!ok && sdc.isEmpty() && !err.isEmpty(), "refuses " + what);
        };

        auto cc = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        cc.name = "   "; expectInvalid(cc, "CreateClock blank name");
        cc = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        cc.ports = {}; expectInvalid(cc, "CreateClock empty ports");
        cc = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        cc.ports = {"clk", " "}; expectInvalid(cc, "CreateClock blank port entry");
        cc = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        cc.period = 0.0; expectInvalid(cc, "CreateClock period == 0");
        cc.period = -5.0; expectInvalid(cc, "CreateClock period < 0");
        cc.period = qnan; expectInvalid(cc, "CreateClock period NaN");
        cc.period = pinf; expectInvalid(cc, "CreateClock period +Inf");
        cc = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        cc.useWaveform = true; cc.riseEdge = -1.0; cc.fallEdge = 4.0;
        expectInvalid(cc, "CreateClock negative riseEdge");
        cc.riseEdge = 6.0; cc.fallEdge = 4.0; expectInvalid(cc, "CreateClock reversed waveform edges");
        cc.riseEdge = 5.0; cc.fallEdge = 5.0; expectInvalid(cc, "CreateClock equal waveform edges");
        cc.riseEdge = 0.0; cc.fallEdge = 10.0; expectInvalid(cc, "CreateClock full-period high edge");
        cc.riseEdge = 2.0; cc.fallEdge = 11.0; expectInvalid(cc, "CreateClock fallEdge > period");
        cc.riseEdge = qnan; cc.fallEdge = 5.0; expectInvalid(cc, "CreateClock NaN riseEdge");
        cc.riseEdge = 0.0; cc.fallEdge = ninf; expectInvalid(cc, "CreateClock -Inf fallEdge");
        cc = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        cc.useWaveform = true; cc.riseEdge = 5.0; cc.fallEdge = 10.0;
        check(cc.validate(&err), "allows shifted 50% waveform {5 10} for period 10");

        auto gc = app::TimingConstraint::makeDefault(app::ConstraintKind::GeneratedClock);
        gc.name = ""; expectInvalid(gc, "GeneratedClock blank name");
        gc = app::TimingConstraint::makeDefault(app::ConstraintKind::GeneratedClock);
        gc.sourcePin = ""; expectInvalid(gc, "GeneratedClock blank source");
        gc = app::TimingConstraint::makeDefault(app::ConstraintKind::GeneratedClock);
        gc.ports = {}; expectInvalid(gc, "GeneratedClock empty targets");
        gc = app::TimingConstraint::makeDefault(app::ConstraintKind::GeneratedClock);
        gc.hasDivideBy = false; gc.hasMultiplyBy = false; expectInvalid(gc, "GeneratedClock no divide/multiply");
        gc = app::TimingConstraint::makeDefault(app::ConstraintKind::GeneratedClock);
        gc.hasDivideBy = true; gc.divideBy = 0; expectInvalid(gc, "GeneratedClock divideBy == 0");
        gc.divideBy = -2; expectInvalid(gc, "GeneratedClock divideBy < 0");
        gc = app::TimingConstraint::makeDefault(app::ConstraintKind::GeneratedClock);
        gc.hasDivideBy = false; gc.hasMultiplyBy = true; gc.multiplyBy = 0;
        expectInvalid(gc, "GeneratedClock multiplyBy == 0");
        gc.multiplyBy = -3; expectInvalid(gc, "GeneratedClock multiplyBy < 0");

        auto id = app::TimingConstraint::makeDefault(app::ConstraintKind::InputDelay);
        id.clock = ""; expectInvalid(id, "InputDelay blank clock");
        id = app::TimingConstraint::makeDefault(app::ConstraintKind::InputDelay);
        id.ports = {}; expectInvalid(id, "InputDelay empty ports");
        id = app::TimingConstraint::makeDefault(app::ConstraintKind::InputDelay);
        id.delay = qnan; expectInvalid(id, "InputDelay NaN delay");
        id.delay = pinf; expectInvalid(id, "InputDelay +Inf delay");

        auto od = app::TimingConstraint::makeDefault(app::ConstraintKind::OutputDelay);
        od.delay = ninf; expectInvalid(od, "OutputDelay -Inf delay");

        auto fp = app::TimingConstraint::makeDefault(app::ConstraintKind::FalsePath);
        fp.from = {}; fp.through = {}; fp.to = {}; expectInvalid(fp, "FalsePath no targets");
        fp.through = {"clk_a"}; fp.throughKind = app::PathObjectKind::Clocks;
        expectInvalid(fp, "FalsePath clocks in -through");

        auto mc = app::TimingConstraint::makeDefault(app::ConstraintKind::MulticyclePath);
        mc.hasSetupCycles = false; mc.hasHoldCycles = false; expectInvalid(mc, "MulticyclePath neither setup nor hold");
        mc = app::TimingConstraint::makeDefault(app::ConstraintKind::MulticyclePath);
        mc.setupCycles = 0; expectInvalid(mc, "MulticyclePath setup <= 0");
        mc = app::TimingConstraint::makeDefault(app::ConstraintKind::MulticyclePath);
        mc.holdCycles = 0; expectInvalid(mc, "MulticyclePath hold <= 0");
        mc = app::TimingConstraint::makeDefault(app::ConstraintKind::MulticyclePath);
        mc.holdCycles = -1; expectInvalid(mc, "MulticyclePath negative hold");

        auto mx = app::TimingConstraint::makeDefault(app::ConstraintKind::MaxDelay);
        mx.delay = -0.1; expectInvalid(mx, "MaxDelay negative delay");
        mx.delay = qnan; expectInvalid(mx, "MaxDelay NaN delay");
        mx = app::TimingConstraint::makeDefault(app::ConstraintKind::MaxDelay);
        mx.from = {}; mx.through = {}; mx.to = {}; expectInvalid(mx, "MaxDelay no targets");

        auto mn = app::TimingConstraint::makeDefault(app::ConstraintKind::MinDelay);
        mn.delay = -0.1; expectInvalid(mn, "MinDelay negative delay");
        mn.delay = pinf; expectInvalid(mn, "MinDelay +Inf delay");

        auto cg = app::TimingConstraint::makeDefault(app::ConstraintKind::ClockGroups);
        cg.clockGroups = {{"clk_a"}}; expectInvalid(cg, "ClockGroups fewer than 2 groups");
        cg.clockGroups = {{"clk_a"}, {}}; expectInvalid(cg, "ClockGroups empty group");
        cg.clockGroups = {{"clk_a", "clk_b"}, {"clk_b"}}; expectInvalid(cg, "ClockGroups duplicate clock across groups");

        auto cu = app::TimingConstraint::makeDefault(app::ConstraintKind::ClockUncertainty);
        cu.hasSetupUncertainty = false; cu.hasHoldUncertainty = false; expectInvalid(cu, "ClockUncertainty neither setup nor hold");
        cu = app::TimingConstraint::makeDefault(app::ConstraintKind::ClockUncertainty);
        cu.setupUncertainty = 0.0; expectInvalid(cu, "ClockUncertainty setup == 0");
        cu.setupUncertainty = -0.1; expectInvalid(cu, "ClockUncertainty setup < 0");
        cu.setupUncertainty = qnan; expectInvalid(cu, "ClockUncertainty setup NaN");
        cu = app::TimingConstraint::makeDefault(app::ConstraintKind::ClockUncertainty);
        cu.holdUncertainty = 0.0; expectInvalid(cu, "ClockUncertainty hold == 0");
        cu.holdUncertainty = pinf; expectInvalid(cu, "ClockUncertainty hold +Inf");
        cu = app::TimingConstraint::makeDefault(app::ConstraintKind::ClockUncertainty);
        cu.clocks = {}; expectInvalid(cu, "ClockUncertainty empty clocks");
        cu.interClock = true; cu.from = {"clk_a"}; cu.to = {}; expectInvalid(cu, "ClockUncertainty inter-clock missing to");

        // Schema version / wrong type / cross-kind field rejection
        app::TimingConstraint out;
        check(!app::TimingConstraint::fromJson(QJsonObject{{"version", 2}, {"kind", "false_path"}}, &out, &err),
              "fromJson refuses schema version 2");
        check(!app::TimingConstraint::fromJson(QJsonObject{{"version", true}, {"kind", "false_path"}}, &out, &err),
              "fromJson refuses bool version");
        check(!app::TimingConstraint::fromJson(QJsonObject{{"version", 1.5}, {"kind", "false_path"}}, &out, &err),
              "fromJson refuses fractional version");
        QJsonObject wrongKey = app::TimingConstraint::makeDefault(app::ConstraintKind::FalsePath).toJson();
        wrongKey.insert("period", 10.0);
        check(!app::TimingConstraint::fromJson(wrongKey, &out, &err),
              "fromJson refuses cross-kind key 'period' on false_path");
        QJsonObject badDiv = app::TimingConstraint::makeDefault(app::ConstraintKind::GeneratedClock).toJson();
        badDiv.insert("divide_by", 2.5);
        check(!app::TimingConstraint::fromJson(badDiv, &out, &err),
              "fromJson refuses fractional divide_by");
        QJsonObject badType = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock).toJson();
        badType.insert("period", "10");
        check(!app::TimingConstraint::fromJson(badType, &out, &err),
              "fromJson refuses string period");
        QJsonObject badUnc = app::TimingConstraint::makeDefault(app::ConstraintKind::ClockUncertainty).toJson();
        badUnc.insert("from", QJsonArray{"clk_a"});
        check(!app::TimingConstraint::fromJson(badUnc, &out, &err),
              "fromJson refuses 'from' on single-clock uncertainty");
    }

    std::printf("5. ConstraintFormDialog live updates, validation banner, OK gating, copy\n");
    {
        app::ConstraintFormDialog dlg;
        int changeCount = 0;
        bool lastValid = false;
        QObject::connect(&dlg, &app::ConstraintFormDialog::constraintChanged,
                         [&](const app::TimingConstraint&, bool valid) {
                             ++changeCount;
                             lastValid = valid;
                         });

        check(dlg.isValid() && dlg.okButton()->isEnabled(), "dialog starts valid with OK enabled");
        check(dlg.sdcPreview().contains("create_clock"), "dialog starts with create_clock SDC preview");

        // Trigger invalid period on keystroke
        QLineEdit* ccPeriod = nullptr;
        for (QLineEdit* e : dlg.findChildren<QLineEdit*>()) {
            if (e->accessibleName() == "Clock period") { ccPeriod = e; break; }
        }
        check(ccPeriod != nullptr, "found Clock period edit by accessibleName");
        if (ccPeriod) {
            ccPeriod->setText("-3");
            check(!dlg.isValid() && !lastValid, "negative period marks dialog invalid live");
            check(!dlg.okButton()->isEnabled(), "OK button disabled when invalid");
            check(!dlg.validationBanner()->isHidden() && !dlg.validationError().isEmpty(), "validation banner visible with message");
            check(dlg.sdcPreview().isEmpty(), "SDC preview cleared when invalid");
            check(!dlg.copySdcButton()->isEnabled(), "Copy SDC disabled when invalid");

            ccPeriod->setText("nan");
            check(!dlg.isValid(), "nan period rejected live");

            ccPeriod->setText("20");
            check(dlg.isValid() && lastValid && dlg.okButton()->isEnabled(), "valid period restores OK live");
            check(dlg.sdcPreview().contains("-period 20"), "SDC preview updated live to -period 20");
            check(dlg.validationBanner()->isHidden(), "validation banner hidden when valid again");
            check(dlg.copySdc() && QGuiApplication::clipboard()->text() == dlg.sdcPreview(),
                  "copySdc copies live preview to clipboard");
        }
        check(changeCount >= 3, "constraintChanged emitted on edits");

        // Switch kind to MulticyclePath via selector combo and confirm two-line preview
        dlg.setKind(app::ConstraintKind::MulticyclePath);
        check(dlg.isValid() && dlg.sdcPreview().contains("set_multicycle_path -setup") &&
                  dlg.sdcPreview().contains("set_multicycle_path -hold"),
              "switching to MulticyclePath updates live two-line SDC preview");

        // Test setConstraint round-trip into dialog
        auto cg = app::TimingConstraint::makeDefault(app::ConstraintKind::ClockGroups);
        cg.name = "grp1";
        cg.clockGroups = {{"sys_clk"}, {"usb_clk", "phy_clk"}};
        dlg.setConstraint(cg);
        check(dlg.isValid() && dlg.constraint() == cg, "setConstraint loads ClockGroups accurately");
        check(dlg.sdcPreview().contains("set_clock_groups -name grp1 -asynchronous"),
              "ClockGroups preview matches loaded constraint");

        // Invalid setConstraint keeps OK disabled and accept() does not close with invalid data
        auto bad = app::TimingConstraint::makeDefault(app::ConstraintKind::GeneratedClock);
        bad.divideBy = 0;
        dlg.setConstraint(bad);
        check(!dlg.isValid() && !dlg.okButton()->isEnabled(), "invalid setConstraint disables OK");
        dlg.accept();
        check(!dlg.result(), "accept() fails closed when invalid");
    }

    std::printf("6. Offscreen QImage waveform rendering (all 10 kinds distinct + edit responsiveness + light/dark themes)\n");
    {
        const QRgb darkBg = app::Theme::current().canvas.rgb();
        std::vector<std::pair<QString, QImage>> renders;
        for (app::ConstraintKind k : app::allConstraintKinds()) {
            const QImage img = renderWaveform(app::TimingConstraint::makeDefault(k));
            const int painted = nonBackgroundPixels(img, darkBg);
            check(painted > 1500,
                  "non-blank waveform for " + app::constraintKindName(k).toStdString() +
                      " (" + std::to_string(painted) + " painted px)");
            renders.push_back({app::constraintKindName(k), img});
        }

        // Every pair of the 10 kinds must paint unmistakably distinct pixels
        bool allDistinct = true;
        int minPairDiff = std::numeric_limits<int>::max();
        for (size_t i = 0; i < renders.size(); ++i) {
            for (size_t j = i + 1; j < renders.size(); ++j) {
                const int d = diffPixels(renders[i].second, renders[j].second);
                if (d < minPairDiff) minPairDiff = d;
                if (d < 500) {
                    std::printf("    pair too similar: %s vs %s (%d diff px)\n",
                                renders[i].first.toUtf8().constData(),
                                renders[j].first.toUtf8().constData(), d);
                    allDistinct = false;
                }
            }
        }
        check(allDistinct, "all 45 pairs of constraint waveforms are distinct (min diff = " +
                               std::to_string(minPairDiff) + " px)");

        // Editing parameters must redraw different geometry
        auto cc1 = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        auto cc2 = cc1;
        cc2.period = 20.0; cc2.riseEdge = 2.0; cc2.fallEdge = 16.0;
        check(diffPixels(renderWaveform(cc1), renderWaveform(cc2)) > 500,
              "CreateClock waveform changes when period/duty edited");

        auto gc1 = app::TimingConstraint::makeDefault(app::ConstraintKind::GeneratedClock);
        auto gc2 = gc1;
        gc2.hasDivideBy = false; gc2.hasMultiplyBy = true; gc2.multiplyBy = 3; gc2.invert = true;
        check(diffPixels(renderWaveform(gc1), renderWaveform(gc2)) > 500,
              "GeneratedClock waveform changes when ratio/invert edited");

        auto mc1 = app::TimingConstraint::makeDefault(app::ConstraintKind::MulticyclePath);
        auto mc2 = mc1;
        mc2.setupCycles = 4; mc2.holdCycles = 2;
        check(diffPixels(renderWaveform(mc1), renderWaveform(mc2)) > 500,
              "MulticyclePath waveform changes when setup/hold edited");

        auto cu1 = app::TimingConstraint::makeDefault(app::ConstraintKind::ClockUncertainty);
        auto cu2 = cu1;
        cu2.setupUncertainty = 1.2; cu2.holdUncertainty = 0.8;
        check(diffPixels(renderWaveform(cu1), renderWaveform(cu2)) > 500,
              "ClockUncertainty waveform changes when uncertainty widens");

        // Invalid constraint must render error overlay cleanly without crashing
        auto bad = app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock);
        bad.period = std::numeric_limits<double>::quiet_NaN();
        const QImage badImg = renderWaveform(bad);
        check(nonBackgroundPixels(badImg, darkBg) > 300 && diffPixels(badImg, renders[0].second) > 500,
              "invalid constraint renders distinct error overlay cleanly");

        // Light theme repaint differs cleanly from Dark theme
        const QImage darkClock = renderWaveform(app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock));
        app::Theme::apply(qapp, app::Theme::Mode::Light);
        const QImage lightClock = renderWaveform(app::TimingConstraint::makeDefault(app::ConstraintKind::CreateClock));
        check(diffPixels(darkClock, lightClock) > 10000,
              "waveform preview adapts to Light theme via Theme::current()");
    }

    std::printf("\nResult: %d failure(s)\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
