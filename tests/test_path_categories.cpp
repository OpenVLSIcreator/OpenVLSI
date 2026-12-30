// test_path_categories: tests T3 PathCategoryRule, PathCategoryStore, default presets,
// priority/multi-tag classification, cross-domain & logic-depth filters, exact WNS/TNS math,
// strict fail-closed validation, atomic JSON preset round-trip, and PathCategoriesPanel interactions.
#include "app/path_categories.h"
#include "app/theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static app::TimingPath makePath(const QString& id,
                                const QString& kind,
                                const QString& start,
                                const QString& end,
                                const QString& launchClk,
                                const QString& captureClk,
                                double slackNs,
                                int combLevels = 1,
                                const QString& midNet = "n_mid",
                                const QString& crpNode = {}) {
    app::TimingPath p;
    p.id = id;
    p.kind = kind;
    p.startpoint = start;
    p.endpoint = end;
    p.launchClock = launchClk;
    p.captureClock = captureClk;
    p.slackNs = slackNs;
    p.crpPoint = crpNode;
    if (combLevels <= 0) {
        p.dataSegs.append({start, end, midNet, {0, 0}, {10, 0}, 0.1, true, app::PathRole::Data});
    } else {
        QString prev = start;
        for (int i = 0; i < combLevels; ++i) {
            const QString inPin = QString("u_logic/g%1/A").arg(i);
            const QString outPin = QString("u_logic/g%1/Y").arg(i);
            const QString wire = (i == 0) ? midNet : QString("n_s%1").arg(i);
            p.dataSegs.append({prev, inPin, wire, {double(i * 10), 0}, {double(i * 10 + 3), 0}, 0.05, true, app::PathRole::Data});
            p.dataSegs.append({inPin, outPin, QString("n_c%1").arg(i), {double(i * 10 + 3), 0}, {double(i * 10 + 6), 0}, 0.12, false, app::PathRole::Data});
            prev = outPin;
        }
        p.dataSegs.append({prev, end, "n_end", {double(combLevels * 10), 0}, {double(combLevels * 10 + 4), 0}, 0.05, true, app::PathRole::Data});
    }
    return p;
}

static const app::PathCategorySummary* findSummary(const app::PathCategorizationResult& res, const QString& name) {
    for (const app::PathCategorySummary& s : res.summaries) {
        if (s.name == name) return &s;
    }
    return nullptr;
}

static bool allPresetColorsDistinct(const QList<app::PathCategoryRule>& rules) {
    QSet<QString> seen;
    for (const app::PathCategoryRule& r : rules) {
        if (!QColor::isValidColorName(r.color)) return false;
        const QString key = QColor(r.color).name().toLower();
        if (seen.contains(key)) return false;
        seen.insert(key);
    }
    return true;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    const app::Theme& dark = app::Theme::current();

    QString err;
    bool ok = false;

    // 1. Logic depth & cross-domain helpers
    const app::TimingPath p0Lvl = makePath("lv0", "setup", "u/a/Q", "u/b/D", "clk", "clk", 0.2, 0);
    const app::TimingPath p3Lvl = makePath("lv3", "setup", "u/a/Q", "u/b/D", "clk", "clk", -0.1, 3);
    app::TimingPath pPtsOnly;
    pPtsOnly.id = "pts";
    pPtsOnly.endpoint = "u/ff1/D";
    pPtsOnly.points = {
        {"u/ff0", "dff", "Q", "n1", 0, 0, 0.1, 0.0, 0.02, -1, "r", app::PathRole::Data, false},
        {"u/g1", "inv", "A", "n1", 1, 0, 0.15, 0.05, 0.02, -1, "r", app::PathRole::Data, false},
        {"u/g1", "inv", "Y", "n2", 2, 0, 0.30, 0.15, 0.02, -1, "f", app::PathRole::Data, false},
        {"u/g2", "buf", "A", "n2", 3, 0, 0.35, 0.05, 0.02, -1, "f", app::PathRole::Data, false},
        {"u/g2", "buf", "Y", "n3", 4, 0, 0.45, 0.10, 0.02, -1, "f", app::PathRole::Data, false},
        {"u/ff1", "dff", "D", "n3", 5, 0, 0.50, 0.05, 0.02, -1, "f", app::PathRole::Data, false},
    };
    app::TimingPath pEmpty;
    pEmpty.id = "empty";
    pEmpty.endpoint = "out_x";

    check(app::pathLogicLevels(p0Lvl) == 0, "pathLogicLevels returns 0 for wire-only dataSegs");
    check(app::pathLogicLevels(p3Lvl) == 3, "pathLogicLevels counts combinational cell arcs in dataSegs");
    check(app::pathLogicLevels(pPtsOnly) == 2, "pathLogicLevels falls back to points using same-net rule");
    check(app::pathLogicLevels(pEmpty) == 0, "pathLogicLevels returns 0 when path has no segments or points");

    check(!app::isCrossDomainPath(makePath("c1", "setup", "a/Q", "b/D", "clk_a", "clk_a", 0.1)), "same clocks are not cross-domain");
    check(!app::isCrossDomainPath(makePath("c2", "setup", "in_a", "b/D", "", "clk_a", 0.1)), "empty launch clock is not cross-domain");
    check(!app::isCrossDomainPath(makePath("c3", "setup", "a/Q", "out_b", "clk_a", "", 0.1)), "empty capture clock is not cross-domain");
    check(!app::isCrossDomainPath(makePath("c4", "setup", "in_a", "out_b", "", "", 0.1)), "both clocks empty is not cross-domain");
    check(app::isCrossDomainPath(makePath("c5", "setup", "a/Q", "b/D", "clk_fast", "clk_slow", 0.1)), "differing non-empty clocks are cross-domain");
    check(app::isCrossDomainPath(makePath("c6", "setup", "a/Q", "b/D", "clkA", "clka", 0.1)), "clock domain comparison is case-sensitive");

    // 2. Built-in starter categories (dark + light theme distinctness & classification)
    const QList<app::PathCategoryRule> defaultsDark = app::defaultPathCategories(dark);
    check(defaultsDark.size() == 8 && app::validatePathCategoryRules(defaultsDark, &err), "defaultPathCategories returns 8 valid starter rules");
    check(allPresetColorsDistinct(defaultsDark), "all 8 default category colours are valid and distinct in dark theme");

    app::Theme::apply(qapp, app::Theme::Mode::Light);
    const QList<app::PathCategoryRule> defaultsLight = app::defaultPathCategories(app::Theme::current());
    check(allPresetColorsDistinct(defaultsLight), "all 8 default category colours are valid and distinct in light theme");
    app::Theme::apply(qapp, app::Theme::Mode::Dark);

    const QList<app::TimingPath> corpus = {
        makePath("vs1", "setup", "u_core/ff0/Q", "u_core/ff1/D", "clk_a", "clk_b", -0.25, 4, "n_xdom", "clk_crp/Y"),
        makePath("vs2", "setup", "u_core/ff2/Q", "u_core/ff3/D", "clk_a", "clk_a", -0.10, 2),
        makePath("vs3", "setup", "in_a", "u_core/ff4/D", "clk_a", "clk_a", -0.05, 1),
        makePath("vh1", "hold", "u_core/ff5/Q", "u_core/ff6/D", "clk_a", "clk_a", -0.03, 0),
        makePath("xd1", "setup", "u_cdc/tx/Q", "u_cdc/rx/D", "clk_a", "clk_b", 0.12, 1),
        makePath("rr_zero", "setup", "u_core/ff7/Q", "u_core/ff8/D", "clk_a", "clk_a", 0.0, 2),
        makePath("rr_pos", "setup", "u_core/ff9/Q", "u_core/ff10/D", "clk_a", "clk_a", 0.50, 3),
        makePath("in2reg", "setup", "data_in[0]", "u_io/ff_in/D", "clk_a", "clk_a", 0.18, 1),
        makePath("reg2out", "setup", "u_io/ff_out/Q", "data_out[0]", "clk_a", "clk_a", 0.22, 2),
        makePath("feed", "setup", "bypass_in", "bypass_out", "clk_a", "clk_a", 0.30, 0),
        makePath("nostart", "setup", "", "u_core/ff11/D", "clk_a", "clk_a", 0.15, 1),
    };

    const app::PathCategorizationResult defRes = app::categorizePaths(corpus, defaultsDark, false, 5, &err, &ok);
    check(ok && err.isEmpty() && defRes.totalPaths == corpus.size() && defRes.uncategorizedCount == 0,
          "default preset categorizes all corpus paths with no errors");

    const auto* sVS = findSummary(defRes, "Violating Setup");
    const auto* sVH = findSummary(defRes, "Violating Hold");
    const auto* sXD = findSummary(defRes, "Cross-Domain");
    const auto* sRR = findSummary(defRes, "Reg-to-Reg");
    const auto* sIR = findSummary(defRes, "Input-to-Reg");
    const auto* sRO = findSummary(defRes, "Reg-to-Output");
    const auto* sFT = findSummary(defRes, "Feedthrough");
    const auto* sUN = findSummary(defRes, "Uncategorized");

    const double expectedTns = (-0.25) + (-0.10) + (-0.05);
    check(sVS && sVS->count == 3 && sVS->failingCount == 3 && sVS->hasSlack &&
              sVS->worstSlackNs == -0.25 && sVS->tnsNs == expectedTns,
          "Violating Setup has exact count=3, WNS=-0.25, and exact negative-only TNS");
    check(sVS && sVS->topEndpoints == QStringList({"u_core/ff1/D", "u_core/ff3/D", "u_core/ff4/D"}),
          "Violating Setup topEndpoints are ordered worst-slack-first");
    check(sVH && sVH->count == 1 && sVH->failingCount == 1 && sVH->worstSlackNs == -0.03 && sVH->tnsNs == -0.03,
          "Violating Hold catches negative hold path");
    check(sXD && sXD->count == 1 && sXD->failingCount == 0 && sXD->worstSlackNs == 0.12 && sXD->tnsNs == 0.0,
          "Cross-Domain catches passing CDC path with zero TNS (failing CDC already caught by higher-priority Violating Setup)");
    check(sRR && sRR->count == 2 && sRR->failingCount == 0 && sRR->worstSlackNs == 0.0 && sRR->tnsNs == 0.0,
          "Reg-to-Reg catches 0.0 slack (not violating) and +0.50 slack paths");
    check(sIR && sIR->count == 1 && sRO && sRO->count == 1 && sFT && sFT->count == 1,
          "Input-to-Reg, Reg-to-Output, and Feedthrough each catch their respective port/pin paths");
    check(sUN && sUN->count == 1 && sUN->pathIndices == QList<int>({10}),
          "blank startpoint falls through to Uncategorized instead of matching Input-to-Reg");

    // 3. Multi-tag mode (catch-all Uncategorized only applies when zero non-catch-all rules match)
    const app::PathCategorizationResult mtRes = app::categorizePaths(corpus, defaultsDark, true, 2, &err, &ok);
    check(ok && mtRes.pathCategories[0] == QStringList({"Violating Setup", "Cross-Domain", "Reg-to-Reg"}),
          "multi-tag mode assigns violating CDC reg-to-reg path to all 3 specific rules and excludes catch-all");
    check(mtRes.pathCategories[10] == QStringList({"Uncategorized"}),
          "multi-tag mode falls back to Uncategorized when no specific rule matches");
    const auto* mtVS = findSummary(mtRes, "Violating Setup");
    check(mtVS && mtVS->topEndpoints.size() == 2, "maxTopEndpoints caps topEndpoints list");

    // 4. Exact WNS/TNS math (positive slacks, +0.0, and -0.0 excluded from TNS)
    app::TimingPath negZero = makePath("nz", "setup", "a/Q", "b/D", "clk", "clk", -0.0, 1);
    const QList<app::TimingPath> mathPaths = {
        makePath("m1", "setup", "a/Q", "ep_dup", "clk", "clk", -0.25, 1),
        makePath("m2", "setup", "a/Q", "ep_dup", "clk", "clk", -0.05, 1),
        makePath("m3", "setup", "a/Q", "ep_pass", "clk", "clk", 0.50, 1),
        makePath("m4", "setup", "a/Q", "ep_zero", "clk", "clk", 0.0, 1),
        negZero,
        makePath("m5", "setup", "a/Q", "ep_worst", "clk", "clk", -0.10, 1),
    };
    app::PathCategoryRule allRule;
    allRule.name = "All";
    allRule.priority = 1;
    const auto mathRes = app::categorizePaths(mathPaths, {allRule}, false, 5, &err, &ok);
    const auto* mAll = findSummary(mathRes, "All");
    const double exactMathTns = (-0.25) + (-0.05) + (-0.10);
    check(ok && mAll && mAll->count == 6 && mAll->failingCount == 3 &&
              mAll->worstSlackNs == -0.25 && mAll->tnsNs == exactMathTns,
          "WNS/TNS math excludes positive slack, 0.0, and -0.0 exactly");
    check(mAll && mAll->topEndpoints == QStringList({"ep_dup", "ep_worst", "ep_zero", "b/D", "ep_pass"}),
          "topEndpoints deduplicates repeated endpoints while keeping worst-slack order");

    // Empty category summary check
    app::PathCategoryRule emptyRule;
    emptyRule.name = "None";
    emptyRule.fromGlob = "no_such_*";
    const auto emptyRes = app::categorizePaths(mathPaths, {emptyRule}, false, 5, &err, &ok);
    const auto* sEmpty = findSummary(emptyRes, "None");
    const auto* sSynth = findSummary(emptyRes, "Uncategorized");
    check(ok && sEmpty && sEmpty->count == 0 && !sEmpty->hasSlack && sEmpty->worstSlackNs == 0.0 &&
              sEmpty->tnsNs == 0.0 && sEmpty->topEndpoints.isEmpty(),
          "empty category reports count=0, hasSlack=false, tnsNs=0.0");
    check(sSynth && sSynth->isFallback && sSynth->count == 6 && emptyRes.uncategorizedCount == 6,
          "unmatched paths produce a synthetic Uncategorized fallback row");

    // Disabled rule named "Uncategorized" -> synthetic fallback gets unique non-colliding name
    app::PathCategoryRule disUncat;
    disUncat.name = "Uncategorized";
    disUncat.enabled = false;
    const auto disRes = app::categorizePaths({mathPaths[0]}, {disUncat}, false, 5, &err, &ok);
    check(ok && disRes.summaries.size() == 2 && disRes.summaries[0].name != disRes.summaries[1].name &&
              disRes.summaries[1].isFallback && disRes.summaries[1].count == 1,
          "disabled rule named Uncategorized does not collide with synthetic fallback summary");

    // 5. Priority ordering (unsorted input order, equal priority tie-break, disabled rule skipped)
    app::PathCategoryRule rLow, rHigh, rTie, rDisabled;
    rLow.name = "Low";
    rLow.priority = 50;
    rLow.kind = "setup";
    rHigh.name = "High";
    rHigh.priority = 10;
    rHigh.kind = "setup";
    rTie.name = "TieFirst";
    rTie.priority = 10;
    rTie.kind = "setup";
    rDisabled.name = "DisabledTop";
    rDisabled.priority = 1;
    rDisabled.enabled = false;
    rDisabled.kind = "setup";
    const auto prioRes = app::categorizePaths({mathPaths[0]}, {rLow, rTie, rHigh, rDisabled}, false, 5, &err, &ok);
    check(ok && prioRes.pathCategories[0] == QStringList({"TieFirst"}) &&
              prioRes.summaries[0].name == "DisabledTop" &&
              prioRes.summaries[1].name == "TieFirst" &&
              prioRes.summaries[2].name == "High",
          "priority ordering respects ascending priority, preserves input order on ties, and skips disabled rules");

    // 6. Slack bounds, depth bounds, throughGlob, clock globs, anchored & negated wildcards
    app::PathCategoryRule boundRule;
    boundRule.name = "DeepWindow";
    boundRule.priority = 1;
    boundRule.minSlackNs = -0.25;
    boundRule.maxSlackNs = -0.10;
    boundRule.minLevels = 2;
    boundRule.maxLevels = 4;
    boundRule.throughGlob = "*g1*";
    boundRule.launchClockGlob = "clk_a";
    boundRule.captureClockGlob = "clk_*";
    const auto bRes = app::categorizePaths(corpus, {boundRule}, false, 5, &err, &ok);
    const auto* sBound = findSummary(bRes, "DeepWindow");
    check(ok && sBound && sBound->count == 2 && sBound->pathIndices == QList<int>({0, 1}),
          "slack bounds, logic-level bounds, throughGlob, and launch/capture clock globs match exact inclusive subset");

    // Exact equality bounds (min == max)
    app::PathCategoryRule exactRule;
    exactRule.name = "ExactZero";
    exactRule.minSlackNs = 0.0;
    exactRule.maxSlackNs = 0.0;
    exactRule.minLevels = 2;
    exactRule.maxLevels = 2;
    const auto eqRes = app::categorizePaths(corpus, {exactRule}, false, 5, &err, &ok);
    const auto* sEq = findSummary(eqRes, "ExactZero");
    check(ok && sEq && sEq->count == 1 && sEq->pathIndices == QList<int>({5}),
          "equal min/max slack and level bounds match exact path");

    // Negated throughGlob & anchored fromGlob
    app::PathCategoryRule negThrough;
    negThrough.name = "NoCrp";
    negThrough.throughGlob = "!clk_crp/Y";
    negThrough.fromGlob = "u_core";  // anchored: must NOT match "u_core/ff0/Q"
    const auto anchRes = app::categorizePaths(corpus, {negThrough}, false, 5, &err, &ok);
    check(ok && findSummary(anchRes, "NoCrp")->count == 0, "fromGlob is anchored (unstarred prefix does not match)");

    negThrough.fromGlob = "u_core/*";
    const auto negRes = app::categorizePaths({corpus[0], corpus[1]}, {negThrough}, false, 5, &err, &ok);
    check(ok && findSummary(negRes, "NoCrp")->count == 1 && findSummary(negRes, "NoCrp")->pathIndices == QList<int>({1}),
          "negated throughGlob excludes path containing CRP node");

    // 7. Strict fail-closed validation refusals
    const auto expectInvalidRule = [](const app::PathCategoryRule& r, const std::string& label) {
        QString e;
        const bool valid = r.validate(&e);
        check(!valid && !e.isEmpty(), label);
    };
    {
        app::PathCategoryRule bad;
        bad.name = "   ";
        expectInvalidRule(bad, "blank rule name is refused");

        bad.name = QString("bad\nname");
        expectInvalidRule(bad, "control char in rule name is refused");

        bad.name = "BadColor";
        bad.color = "not-a-color";
        expectInvalidRule(bad, "invalid colour name is refused");

        bad.color = "#12345";
        expectInvalidRule(bad, "malformed hex colour is refused");

        bad.color = {};
        bad.kind = "recovery";
        expectInvalidRule(bad, "invalid kind is refused");

        bad.kind = {};
        bad.minSlackNs = 0.2;
        bad.maxSlackNs = -0.1;
        expectInvalidRule(bad, "reversed min/max slack bounds are refused");

        bad.minSlackNs = std::numeric_limits<double>::quiet_NaN();
        bad.maxSlackNs.reset();
        expectInvalidRule(bad, "NaN slack bound is refused");

        bad.minSlackNs = std::numeric_limits<double>::infinity();
        expectInvalidRule(bad, "Inf slack bound is refused");

        bad.minSlackNs.reset();
        bad.minLevels = -1;
        expectInvalidRule(bad, "negative min logic levels is refused");

        bad.minLevels = 4;
        bad.maxLevels = 2;
        expectInvalidRule(bad, "reversed min/max logic levels are refused");

        bad.minLevels.reset();
        bad.maxLevels.reset();
        for (const char* glob : {"[abc", "[z-a]", "[]", "!", "![abc"}) {
            bad.fromGlob = QString::fromLatin1(glob);
            expectInvalidRule(bad, std::string("malformed wildcard '") + glob + "' is refused");
        }
        bad.fromGlob = QString("a") + QChar('\0') + "b";
        expectInvalidRule(bad, "null byte in wildcard is refused");
    }

    // Duplicate names (case-insensitive)
    app::PathCategoryRule d1, d2;
    d1.name = "Setup";
    d2.name = " setup ";
    check(!app::validatePathCategoryRules({d1, d2}, &err) && !err.isEmpty(),
          "duplicate category rule names (case-insensitive) are refused");

    // Non-finite path slack & negative maxTopEndpoints refused
    app::TimingPath nanPath = makePath("nan", "setup", "a/Q", "b/D", "clk", "clk", std::numeric_limits<double>::quiet_NaN());
    (void)app::categorizePaths({nanPath}, {allRule}, false, 5, &err, &ok);
    check(!ok && !err.isEmpty(), "non-finite TimingPath slack is refused fail-closed");
    (void)app::categorizePaths(mathPaths, {allRule}, false, -1, &err, &ok);
    check(!ok && !err.isEmpty(), "negative maxTopEndpoints is refused fail-closed");

    // Malformed JSON envelope & rule objects
    const QList<QJsonObject> badJsons = {
        QJsonObject{{"rules", QJsonArray{}}},  // missing version
        QJsonObject{{"version", 2}, {"rules", QJsonArray{}}},  // wrong version
        QJsonObject{{"version", "1"}, {"rules", QJsonArray{}}},  // string version
        QJsonObject{{"version", 1}, {"rules", QJsonArray{}}, {"extra", true}},  // unknown top key
        QJsonObject{{"version", 1}, {"rules", QJsonObject{}}},  // non-array rules
        QJsonObject{{"version", 1}, {"rules", QJsonArray{"not-obj"}}},  // non-object rule
        QJsonObject{{"version", 1}, {"rules", QJsonArray{QJsonObject{{"name", "A"}, {"bogus", 1}}}}},  // unknown rule key
        QJsonObject{{"version", 1}, {"rules", QJsonArray{QJsonObject{{"name", "A"}, {"priority", 1.5}}}}},  // float priority
        QJsonObject{{"version", 1}, {"rules", QJsonArray{QJsonObject{{"name", "A"}, {"min_levels", 1.2}}}}},  // float level
        QJsonObject{{"version", 1}, {"rules", QJsonArray{QJsonObject{{"name", "A"}, {"enabled", "yes"}}}}},  // string bool
        QJsonObject{{"version", 1}, {"rules", QJsonArray{QJsonObject{{"name", "A"}, {"min_slack_ns", QJsonValue::Null}}}}},  // null bound
        QJsonObject{{"version", 1}, {"rules", QJsonArray{QJsonObject{{"name", "Dup"}}, QJsonObject{{"name", "dup"}}}}},  // dup names
    };
    app::PathCategoryStore guardStore(defaultsDark, true);
    bool allJsonBadRefused = true;
    for (const QJsonObject& bad : badJsons) {
        err.clear();
        if (guardStore.fromJson(bad, &err) || err.isEmpty()) allJsonBadRefused = false;
    }
    check(allJsonBadRefused && guardStore.count() == 8 && guardStore.multiTag(),
          "all malformed JSON presets are refused fail-closed without mutating store");

    // 8. Atomic QSaveFile preset save/load round-trip
    QTemporaryDir tmpDir;
    check(tmpDir.isValid(), "temporary directory created for JSON preset tests");
    const QString presetPath = tmpDir.filePath("categories.json");

    app::PathCategoryRule fullRule;
    fullRule.name = "FullRule";
    fullRule.priority = 15;
    fullRule.enabled = false;
    fullRule.color = "#4fb6c8";
    fullRule.kind = "setup";
    fullRule.fromGlob = "u_core/*";
    fullRule.throughGlob = "*g1*";
    fullRule.toGlob = "*ff*/D";
    fullRule.launchClockGlob = "clk_a";
    fullRule.captureClockGlob = "clk_b";
    fullRule.crossDomainOnly = true;
    fullRule.failingOnly = true;
    fullRule.minSlackNs = -0.5;
    fullRule.maxSlackNs = -0.05;
    fullRule.minLevels = 1;
    fullRule.maxLevels = 8;

    app::PathCategoryStore saveStore({fullRule, defaultsDark.last()}, true);
    check(saveStore.saveToFile(presetPath, &err), "saveToFile writes preset atomically");

    app::PathCategoryStore loaded;
    check(loaded.loadFromFile(presetPath, &err) && loaded.multiTag() && loaded.count() == 2 &&
              loaded.rules()[0] == fullRule && loaded.rules()[1] == defaultsDark.last(),
          "loadFromFile round-trips every rule field and multi_tag flag identically");

    // Bad paths (empty, missing, directory, corrupt file) fail closed without mutating loaded
    check(!loaded.saveToFile("   ", &err) && !err.isEmpty(), "saveToFile refuses blank path");
    check(!loaded.loadFromFile(tmpDir.filePath("missing.json"), &err) && loaded.count() == 2,
          "loadFromFile refuses missing file without mutating store");
    check(!loaded.loadFromFile(tmpDir.path(), &err) && loaded.count() == 2,
          "loadFromFile refuses directory path without mutating store");
    const QString badFile = tmpDir.filePath("corrupt.json");
    {
        QFile f(badFile);
        if (f.open(QIODevice::WriteOnly)) {
            f.write("{not valid json");
            f.close();
        }
    }
    check(!loaded.loadFromFile(badFile, &err) && loaded.count() == 2,
          "loadFromFile refuses corrupt JSON without mutating store");

    // 9. PathCategoriesPanel interactions (offscreen)
    app::PathCategoriesPanel panel;
    panel.resize(780, 420);

    bool apiOk = true;
    for (QPushButton* b : panel.findChildren<QPushButton*>()) {
        if (!b->property("api").toString().startsWith("timing_category_")) apiOk = false;
    }
    check(apiOk && panel.multiTagCheck()->property("api").toString().startsWith("timing_category_"),
          "all panel buttons and multi-tag toggle carry property('api', 'timing_category_*')");

    QStringList headers;
    for (int c = 0; c < panel.table()->columnCount(); ++c) {
        headers.append(panel.table()->horizontalHeaderItem(c)->text());
    }
    check(headers == QStringList({"Category", "Count", "Failing", "WNS", "TNS", "Rule"}),
          "table has expected 6 columns (Category, Count, Failing, WNS, TNS, Rule)");

    QString lastCat;
    QList<app::TimingPath> lastPaths;
    int selectedEvents = 0;
    QObject::connect(&panel, &app::PathCategoriesPanel::categorySelected, [&](const QString& name, const QList<app::TimingPath>& paths) {
        lastCat = name;
        lastPaths = paths;
        ++selectedEvents;
    });

    panel.setPaths(corpus);
    check(panel.table()->rowCount() == 8 && !panel.table()->item(0, 0)->icon().isNull(),
          "setPaths populates 8 default rows with colour swatch icons");
    check(panel.table()->item(0, 1)->text() == "3" &&
              panel.table()->item(0, 2)->text() == "3" &&
              panel.table()->item(0, 3)->text() == "-0.250" &&
              panel.table()->item(0, 4)->text() == "-0.400",
          "Violating Setup row displays exact Count/Failing/WNS/TNS text");

    // Select category & verify emitted paths are sorted worst-slack-first
    check(panel.selectCategory("Violating Setup") && selectedEvents >= 1 && lastCat == "Violating Setup" &&
              lastPaths.size() == 3 && lastPaths[0].id == "vs1" && lastPaths[1].id == "vs2" && lastPaths[2].id == "vs3",
          "selectCategory emits categorySelected with matching paths worst-slack-first");

    // Inline Add: first test refusal on malformed wildcard, then valid save
    panel.addButton()->click();
    check(!panel.editorWidget()->isHidden(), "Add button opens inline rule editor");
    panel.nameEdit()->setText("DeepLogic");
    panel.prioritySpin()->setValue(5);
    panel.colorEdit()->setText("#aa66cc");
    panel.fromEdit()->setText("[bad");
    panel.saveRuleButton()->click();
    check(!panel.errorLabel()->isHidden() && !panel.editorWidget()->isHidden() && panel.store().count() == 8,
          "invalid inline wildcard refuses save, displays error banner, and keeps editor open");

    panel.fromEdit()->setText("u_core/*");
    panel.minLevelsEdit()->setText("3");
    panel.saveRuleButton()->click();
    check(panel.errorLabel()->isHidden() && panel.editorWidget()->isHidden() && panel.store().count() == 9 &&
              panel.table()->item(0, 0)->text() == "DeepLogic" && panel.table()->item(0, 1)->text() == "2",
          "valid inline Add inserts rule at priority 5 and matches vs1 (4 lv) and rr_pos (3 lv)");

    // Inline Edit: tighten maxLevels to 3 so only rr_pos (3 lv) matches
    panel.selectCategory("DeepLogic");
    panel.editButton()->click();
    panel.maxLevelsEdit()->setText("3");
    panel.saveRuleButton()->click();
    check(panel.errorLabel()->isHidden() && panel.table()->item(0, 1)->text() == "1",
          "inline Edit updates rule and refreshes counts");

    // Inline Toggle: disable DeepLogic -> text flips to Enable, rule skipped
    panel.toggleButton()->click();
    check(panel.toggleButton()->text() == "Enable" &&
              panel.table()->item(0, 5)->text().contains("[off]") &&
              panel.table()->item(0, 1)->text() == "0",
          "Toggle disables selected rule and updates button label and table");
    panel.toggleButton()->click();
    check(panel.toggleButton()->text() == "Disable" && panel.table()->item(0, 1)->text() == "1",
          "Toggle re-enables selected rule");

    // Move Down / Move Up
    panel.selectCategory("DeepLogic");
    panel.moveDownButton()->click();
    check(panel.table()->item(1, 0)->text() == "DeepLogic" &&
              panel.table()->item(0, 0)->text() == "Violating Setup",
          "Move Down swaps rule below Violating Setup and normalizes priorities");
    panel.moveUpButton()->click();
    check(panel.table()->item(0, 0)->text() == "DeepLogic",
          "Move Up restores rule to top priority");

    // Multi-tag checkbox toggle
    panel.multiTagCheck()->setChecked(true);
    check(panel.multiTag() && panel.selectCategory("Cross-Domain") && lastPaths.size() == 2,
          "Multi-tag checkbox switches panel classification so Cross-Domain includes vs1 and xd1");

    // Delete
    panel.selectCategory("DeepLogic");
    panel.deleteButton()->click();
    check(panel.store().count() == 8 && !panel.store().find("DeepLogic"),
          "Delete removes selected rule cleanly");

    // Save/load preset through panel
    const QString panelPreset = tmpDir.filePath("panel_preset.json");
    check(panel.savePreset(panelPreset, &err) && panel.loadPreset(panelPreset, &err) && panel.multiTag(),
          "panel savePreset/loadPreset round-trips cleanly");

    // Defaults button resets rules to 8 starter categories
    check(panel.setRules({allRule}, &err) && panel.store().count() == 1, "setRules replaces store");
    panel.defaultsButton()->click();
    check(panel.store().count() == 8, "Defaults button restores built-in starter categories");

    // Offscreen render + theme toggle + state JSON check
    QImage darkImg(panel.size(), QImage::Format_ARGB32);
    darkImg.fill(Qt::black);
    panel.render(&darkImg);
    app::Theme::apply(qapp, app::Theme::Mode::Light);
    QImage lightImg(panel.size(), QImage::Format_ARGB32);
    lightImg.fill(Qt::white);
    panel.render(&lightImg);
    const QJsonObject st = panel.state();
    check(st.value("total_paths").toInt() == corpus.size() &&
              st.value("rule_count").toInt() == 8 &&
              st.value("error").toString().isEmpty(),
          "panel renders in dark & light themes and reports accurate state() JSON");

    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
