#include "app/issue_browser.h"
#include "app/theme.h"

#include <QApplication>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    QList<app::IssueEntry> a = {
        {"d1", "drc", "M1.S", "error", "spacing too small", "top (1,2)", false, "", ""},
        {"c1", "cdc", "unsynchronized", "error", "missing 2FF", "rx_bus", false, "", ""},
    };
    QList<app::IssueEntry> b = {
        {"d1", "drc", "M1.S", "error", "duplicate", "top (1,2)", false, "", ""},
        {"s1", "sta", "setup", "warning", "near zero", "reg_q", false, "", ""},
    };
    auto merged = app::mergeIssueLists(a, b);
    check(merged.size() == 3, "merge deduplicates by id");

    const QList<app::WaiverRule> waivers = {
        {"drc", "M1.S", "top*", "legacy pad cell", "2027-12-31"},
        {"cdc", "unsynchronized", "", "expired waiver", "2020-01-01"},
    };
    const int w = app::applyWaivers(merged, waivers, QDate(2026, 12, 29));
    check(w == 1, "active waiver applied, expired waiver skipped");

    app::IssueBrowserWidget browser;
    browser.setIssues(merged);
    check(browser.unwaivedErrorCount() == 1, "1 unwaived error remains");
    browser.setFilters("drc", "", true);
    check(browser.visibleCount() == 0, "hideWaived hides waived DRC");
    browser.setFilters("", "", false);
    check(browser.visibleCount() == 3, "clearing filters restores all 3");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
