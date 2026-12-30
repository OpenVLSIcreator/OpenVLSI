#include "app/rule_deck_panel.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryFile>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    QStringList errs;
    const auto a = app::parseRuleDeck("# comment\nM1.W min_width M1 0.16\nM1.S min_space M1 0.18\n", &errs);
    check(a.size() == 2 && errs.isEmpty(), "parsed 2 clean rules");
    const auto b = app::parseRuleDeck("M1.W min_width M1 0.20\nM1.S min_space M1 0.18\n", &errs);
    check(app::diffRuleDecks(a, b).size() == 1, "diff detects value mismatch");
    const auto bad = app::parseRuleDeck("BAD unknown_op M1 -1\n", &errs);
    check(bad.isEmpty() && errs.size() == 1, "rejects invalid rule syntax");
    app::RuleDeckPanel p;
    p.loadDeck("M1.W min_width M1 0.16\nM1.S min_space M1 0.18\n");
    QTemporaryFile drc("deck_XXXXXX.drc");
    if (drc.open()) {
        check(p.exportKLayoutDrc(drc.fileName(), QJsonObject{{"M1", "68/20"}}), "exports KLayout DRC script");
        QFile rf(drc.fileName());
        if (rf.open(QIODevice::ReadOnly)) {
            const QString txt = QString::fromUtf8(rf.readAll());
            check(txt.contains("input(68, 20)") && txt.contains("width(0.16.um)") && txt.contains("space(0.18.um)"),
                  "KLayout DRC contains expected layer/width/space statements");
        } else check(false, "cannot read exported DRC");
    } else check(false, "cannot create temp DRC");
    if (fails == 0) std::puts("PASS: test_rule_deck_panel");
    return fails ? 1 : 0;
}
